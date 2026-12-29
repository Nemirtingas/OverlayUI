/*
 * Copyright (C) Nemirtingas
 * This file is part of the overlay ui project
 *
 * The overlay ui project is free software; you can redistribute it
 * and/or modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * The overlay ui project is distributed in the hope that it will be
 * useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with the overlay ui project; if not, see
 * <http://www.gnu.org/licenses/>.
 */

#include <OverlayUi/Log.h>
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/Value.h>
#include <OverlayUi/ViewModel.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace OverlayUi;
using namespace std::string_literals;

namespace
{

int g_Failures = 0;

#define CHECK(condition)                                                                          \
    do                                                                                            \
    {                                                                                             \
        if (!(condition))                                                                         \
        {                                                                                         \
            std::fprintf(stderr, "  CHECK failed: %s (%s:%d)\n", #condition, __FILE__, __LINE__); \
            ++g_Failures;                                                                         \
        }                                                                                         \
    } while (0)

void RecordError(const char *message, void *userData)
{
    static_cast<std::vector<std::string> *>(userData)->push_back(message);
}

void RecordLog(LogLevel_e level, const char *message, void *userData)
{
    if (level == LogLevel_e::Error)
        static_cast<std::vector<std::string> *>(userData)->push_back(message);
}

// ViewModels only run in the UI queue: the fixture holds a frame, and records the errors reported through the queue.
struct Fixture_t
{
    Fixture_t()
    {
        Queue.SetErrorCallback(&RecordError, &Errors);
        Frame = Queue.EnterFrame();
    }

    std::vector<std::string> Errors; // Declared before the queue: it must outlive the callback.
    UiQueue_t Queue;
    FrameScope_t Frame;
};

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

// A list implemented by the test, to check that a Value_t of type List borrows it.
class TestList_t final : public IList_t
{
  public:
    std::vector<int> Items;

    size_t Count() const override { return Items.size(); }
    Value_t At(size_t index) const override { return index < Items.size() ? Value_t(Items[index]) : Value_t(); }
    Value_t KeyAt(size_t index) const override { return index < Items.size() ? Value_t(static_cast<int64_t>(index) * 10) : Value_t(); }
};

// ----- Value_t ---------------------------------------------------------------------------------------------------------------------

void ValueConstruction()
{
    // No implicit conversion of a pointer to bool.
    static_assert(!std::is_constructible_v<Value_t, int *>);
    static_assert(!std::is_constructible_v<Value_t, ViewModel_t *>);
    static_assert(!std::is_convertible_v<ViewModel_t *, Value_t>);
    static_assert(std::is_constructible_v<Value_t, const char *>);

    CHECK(Value_t().Type() == ValueType_e::Null);
    CHECK(Value_t().IsNull());
    CHECK(Value_t(true).Type() == ValueType_e::Bool);
    CHECK(Value_t(5).Type() == ValueType_e::Int);
    CHECK(Value_t(5u).Type() == ValueType_e::Int);
    CHECK(Value_t(int64_t(5)).Type() == ValueType_e::Int);
    CHECK(Value_t(uint8_t(5)).AsInt() == 5);
    CHECK(Value_t(size_t(7)).AsInt() == 7);
    CHECK(Value_t(1.5).Type() == ValueType_e::Double);
    CHECK(Value_t(1.5f).Type() == ValueType_e::Double);
    CHECK(Value_t(1.5f).AsDouble() == 1.5);
    CHECK(Value_t("text").Type() == ValueType_e::String);
    CHECK(Value_t("text"s).Type() == ValueType_e::String);
    CHECK(Value_t(std::string_view("text")).Type() == ValueType_e::String);
    CHECK(Value_t("text").AsString() == "text");

    // A null `const char *` is an empty string, not a crash.
    const char *nullText = nullptr;
    CHECK(Value_t(nullText).Type() == ValueType_e::String && Value_t(nullText).AsString().empty());

    // An unsigned value above the maximum of int64_t saturates.
    CHECK(Value_t((std::numeric_limits<uint64_t>::max)()).AsInt() == (std::numeric_limits<int64_t>::max)());
    CHECK(Value_t((std::numeric_limits<int64_t>::min)()).AsInt() == (std::numeric_limits<int64_t>::min)());

    ImageRef_t image;
    image.Texture = ImTextureID(7);
    image.Width   = 16.0f;
    image.Height  = 32.0f;
    CHECK(Value_t(image).Type() == ValueType_e::Image);
    CHECK(Value_t(image).AsImage() == image);
    CHECK(Value_t(image).AsImage().IsValid());
    CHECK(!ImageRef_t().IsValid());
    CHECK(Value_t(5).AsImage() == ImageRef_t());

    CHECK(std::string(ToString(ValueType_e::Null)) == "Null");
    CHECK(std::string(ToString(ValueType_e::Command)) == "Command");
    CHECK(std::string(ToString(Status_e::TypeMismatch)) == "TypeMismatch");
}

void ValueConversionToBool()
{
    CHECK(Value_t(true).TryAsBool() == true);
    CHECK(Value_t(0).TryAsBool() == false);
    CHECK(Value_t(-3).TryAsBool() == true);
    CHECK(Value_t(0.0).TryAsBool() == false);
    CHECK(Value_t(-0.0).TryAsBool() == false);
    CHECK(Value_t(0.5).TryAsBool() == true);
    CHECK(!Value_t(kNaN).TryAsBool().has_value());
    CHECK(!Value_t(kInf).TryAsBool().has_value());
    CHECK(Value_t("true").TryAsBool() == true);
    CHECK(Value_t("TRUE").TryAsBool() == true);
    CHECK(Value_t("False").TryAsBool() == false);
    CHECK(Value_t("1").TryAsBool() == true);
    CHECK(Value_t("0").TryAsBool() == false);
    CHECK(!Value_t("yes").TryAsBool().has_value());
    CHECK(!Value_t("").TryAsBool().has_value());
    CHECK(!Value_t("2").TryAsBool().has_value());
    CHECK(!Value_t("true ").TryAsBool().has_value());
    CHECK(!Value_t().TryAsBool().has_value());
    CHECK(!Value_t(ImageRef_t()).TryAsBool().has_value());

    CHECK(Value_t("maybe").AsBool(true) == true);
    CHECK(Value_t("maybe").AsBool() == false);
    CHECK(Value_t().AsBool(true) == true);
}

void ValueConversionToInt()
{
    CHECK(Value_t(true).TryAsInt() == 1);
    CHECK(Value_t(false).TryAsInt() == 0);
    CHECK(Value_t(42).TryAsInt() == 42);

    CHECK(Value_t(2.0).TryAsInt() == 2);
    CHECK(Value_t(-0.0).TryAsInt() == 0);
    CHECK(Value_t(-7.0).TryAsInt() == -7);
    CHECK(!Value_t(2.5).TryAsInt().has_value());
    CHECK(!Value_t(-2.5).TryAsInt().has_value());
    CHECK(!Value_t(kNaN).TryAsInt().has_value());
    CHECK(!Value_t(kInf).TryAsInt().has_value());
    CHECK(!Value_t(1e30).TryAsInt().has_value());
    CHECK(!Value_t(9223372036854775808.0).TryAsInt().has_value()); // 2^63.
    CHECK(Value_t(-9223372036854775808.0).TryAsInt() == (std::numeric_limits<int64_t>::min)());

    CHECK(Value_t("42").TryAsInt() == 42);
    CHECK(Value_t("-7").TryAsInt() == -7);
    CHECK(Value_t("+9").TryAsInt() == 9);
    CHECK(Value_t("0042").TryAsInt() == 42);
    CHECK(Value_t("9223372036854775807").TryAsInt() == (std::numeric_limits<int64_t>::max)());
    CHECK(Value_t("-9223372036854775808").TryAsInt() == (std::numeric_limits<int64_t>::min)());
    CHECK(!Value_t("9223372036854775808").TryAsInt().has_value());
    CHECK(!Value_t("-9223372036854775809").TryAsInt().has_value());
    CHECK(!Value_t(" 1").TryAsInt().has_value());
    CHECK(!Value_t("1 ").TryAsInt().has_value());
    CHECK(!Value_t("1.0").TryAsInt().has_value());
    CHECK(!Value_t("1e3").TryAsInt().has_value());
    CHECK(!Value_t("0x10").TryAsInt().has_value());
    CHECK(!Value_t("12abc").TryAsInt().has_value());
    CHECK(!Value_t("abc").TryAsInt().has_value());
    CHECK(!Value_t("").TryAsInt().has_value());
    CHECK(!Value_t("-").TryAsInt().has_value());
    CHECK(!Value_t("+").TryAsInt().has_value());
    CHECK(!Value_t("+-1").TryAsInt().has_value());
    CHECK(!Value_t("--1").TryAsInt().has_value());

    CHECK(!Value_t().TryAsInt().has_value());
    CHECK(!Value_t(ImageRef_t()).TryAsInt().has_value());
    CHECK(Value_t("x").AsInt(9) == 9);
    CHECK(Value_t(2.5).AsInt() == 0);
}

void ValueConversionToDouble()
{
    CHECK(Value_t(2.5).TryAsDouble() == 2.5);
    CHECK(Value_t(3).TryAsDouble() == 3.0);
    CHECK(Value_t(true).TryAsDouble() == 1.0);
    CHECK(Value_t(false).TryAsDouble() == 0.0);
    CHECK(Value_t("2.5").TryAsDouble() == 2.5);
    CHECK(Value_t("-1e3").TryAsDouble() == -1000.0);
    CHECK(Value_t("+0.25").TryAsDouble() == 0.25);
    CHECK(Value_t("7").TryAsDouble() == 7.0);
    CHECK(!Value_t("abc").TryAsDouble().has_value());
    CHECK(!Value_t("nan").TryAsDouble().has_value());
    CHECK(!Value_t("inf").TryAsDouble().has_value());
    CHECK(!Value_t("-infinity").TryAsDouble().has_value());
    CHECK(!Value_t("1.5x").TryAsDouble().has_value());
    CHECK(!Value_t(" 1.5").TryAsDouble().has_value());
    CHECK(!Value_t("1e999").TryAsDouble().has_value());
    CHECK(!Value_t("").TryAsDouble().has_value());
    CHECK(!Value_t().TryAsDouble().has_value());
    CHECK(!Value_t(ImageRef_t()).TryAsDouble().has_value());
    CHECK(Value_t("x").AsDouble(1.5) == 1.5);
}

void ValueConversionToString()
{
    CHECK(Value_t("abc").TryAsString() == "abc");
    CHECK(Value_t(true).TryAsString() == "true");
    CHECK(Value_t(false).TryAsString() == "false");
    CHECK(Value_t(-12).TryAsString() == "-12");
    CHECK(Value_t(int64_t((std::numeric_limits<int64_t>::min)())).TryAsString() == "-9223372036854775808");
    CHECK(Value_t(3.0).TryAsString() == "3");
    CHECK(Value_t(2.5).TryAsString() == "2.5");
    CHECK(Value_t(0.1).TryAsString() == "0.1");
    CHECK(Value_t("").TryAsString() == "");

    // What was written as text reads back as the same number.
    const double value = 0.1 + 0.2;
    CHECK(Value_t(Value_t(value).AsString()).AsDouble() == value);

    CHECK(!Value_t().TryAsString().has_value());
    CHECK(!Value_t(ImageRef_t()).TryAsString().has_value());
    CHECK(!Value_t::FromList(nullptr).TryAsString().has_value());
    CHECK(Value_t().AsString("fallback") == "fallback");
    CHECK(Value_t(5).AsString("fallback") == "5");

    // AsStringView: no conversion, no copy.
    const Value_t text("view");
    CHECK(text.AsStringView() == "view");
    CHECK(text.AsStringView().data() == text.AsStringView().data());
    CHECK(Value_t(5).AsStringView().empty());
    CHECK(Value_t().AsStringView().empty());
}

void ValueEquality()
{
    CHECK(Value_t() == Value_t());
    CHECK(Value_t(1) == Value_t(1));
    CHECK(Value_t(1) != Value_t(2));
    CHECK(Value_t("a") == Value_t("a"s));
    CHECK(Value_t("a") != Value_t("b"));

    // No conversion between types.
    CHECK(Value_t(1) != Value_t(1.0));
    CHECK(Value_t(1) != Value_t(true));
    CHECK(Value_t("1") != Value_t(1));
    CHECK(Value_t() != Value_t(0));
    CHECK(Value_t() != Value_t(false));

    CHECK(Value_t(kNaN) != Value_t(kNaN));
    CHECK(Value_t(1.5) == Value_t(1.5));

    ImageRef_t image;
    image.Texture = ImTextureID(3);
    CHECK(Value_t(image) == Value_t(image));
    CHECK(Value_t(image) != Value_t(ImageRef_t()));
}

void ValueBorrowedTypes()
{
    Fixture_t fixture;
    TestList_t list;
    list.Items = {1, 2, 3};
    ViewModel_t viewModel;
    CHECK(viewModel.Command("Run", []() {}));

    const Value_t listValue = Value_t::FromList(&list);
    CHECK(listValue.Type() == ValueType_e::List);
    CHECK(listValue.AsList() == &list);
    CHECK(listValue.AsList()->Count() == 3);
    CHECK(listValue.AsList()->At(1) == Value_t(2));
    CHECK(listValue.AsList()->KeyAt(2) == Value_t(20));
    CHECK(listValue.AsList()->At(3).IsNull());
    CHECK(listValue.AsViewModel() == nullptr && listValue.AsCommand() == nullptr);

    const Value_t viewModelValue = Value_t::FromViewModel(&viewModel);
    CHECK(viewModelValue.Type() == ValueType_e::ViewModel);
    CHECK(viewModelValue.AsViewModel() == &viewModel);
    CHECK(viewModelValue.AsList() == nullptr);

    const Value_t commandValue = viewModel.Get("Run").Value;
    CHECK(commandValue.Type() == ValueType_e::Command);
    CHECK(commandValue.AsCommand() != nullptr && commandValue.AsCommand()->Name() == "Run");
    CHECK(commandValue.AsViewModel() == nullptr);

    // A null pointer gives a null value; the borrowed values equal when they designate the same object.
    CHECK(Value_t::FromList(nullptr).IsNull());
    CHECK(Value_t::FromViewModel(nullptr).IsNull());
    CHECK(Value_t::FromCommand(nullptr).IsNull());
    CHECK(Value_t::FromViewModel(&viewModel) == viewModelValue);
    ViewModel_t other;
    CHECK(Value_t::FromViewModel(&other) != viewModelValue);

    // They convert to nothing else.
    CHECK(!listValue.TryAsBool().has_value() && !viewModelValue.TryAsInt().has_value() && !commandValue.TryAsString().has_value());
    CHECK(!listValue.TryAsDouble().has_value());
}

// ----- ViewModel_t: properties ------------------------------------------------------------------------------------------------------

void PropertiesOnVariables()
{
    Fixture_t fixture;
    CHECK(IsInAnyUiQueue());

    bool flag           = false;
    int count           = 3;
    int8_t small        = 5;
    uint8_t byte        = 6;
    uint32_t unsigned32 = 7;
    int64_t big         = 8;
    float ratio         = 0.5f;
    double precise      = 0.25;
    std::string text    = "hello";
    ImageRef_t image;
    const std::string constant = "fixed";

    ViewModel_t vm;
    CHECK(vm.Property("Flag", &flag));
    CHECK(vm.Property("Count", &count));
    CHECK(vm.Property("Small", &small));
    CHECK(vm.Property("Byte", &byte));
    CHECK(vm.Property("Unsigned32", &unsigned32));
    CHECK(vm.Property("Big", &big));
    CHECK(vm.Property("Ratio", &ratio));
    CHECK(vm.Property("Precise", &precise));
    CHECK(vm.Property("Text", &text));
    CHECK(vm.Property("Image", &image));
    CHECK(vm.Property("Constant", &constant));

    // Read.
    CHECK(vm.Get("Flag").Ok() && vm.Get("Flag").Value == Value_t(false));
    CHECK(vm.Get("Count").Value == Value_t(3));
    CHECK(vm.Get("Small").Value == Value_t(5));
    CHECK(vm.Get("Byte").Value == Value_t(6));
    CHECK(vm.Get("Unsigned32").Value == Value_t(7));
    CHECK(vm.Get("Big").Value == Value_t(8));
    CHECK(vm.Get("Ratio").Value == Value_t(0.5));
    CHECK(vm.Get("Precise").Value == Value_t(0.25));
    CHECK(vm.Get("Text").Value == Value_t("hello"));
    CHECK(vm.Get("Image").Value.Type() == ValueType_e::Image);
    CHECK(vm.Get("Constant").Value == Value_t("fixed"));

    // Write.
    CHECK(vm.Set("Flag", true) == Status_e::Ok && flag);
    CHECK(vm.Set("Count", 41) == Status_e::Ok && count == 41);
    CHECK(vm.Set("Small", -7) == Status_e::Ok && small == -7);
    CHECK(vm.Set("Byte", 255) == Status_e::Ok && byte == 255);
    CHECK(vm.Set("Unsigned32", 4000000000LL) == Status_e::Ok && unsigned32 == 4000000000u);
    CHECK(vm.Set("Big", int64_t(1) << 40) == Status_e::Ok && big == (int64_t(1) << 40));
    CHECK(vm.Set("Ratio", 2.5) == Status_e::Ok && ratio == 2.5f);
    CHECK(vm.Set("Precise", 1e100) == Status_e::Ok && precise == 1e100);
    CHECK(vm.Set("Text", "changed") == Status_e::Ok && text == "changed");

    ImageRef_t newImage;
    newImage.Texture = ImTextureID(9);
    newImage.Width   = 4.0f;
    newImage.Height  = 8.0f;
    CHECK(vm.Set("Image", newImage) == Status_e::Ok && image == newImage);

    // Conversions applied on write (the rules of Value_t).
    CHECK(vm.Set("Count", "12") == Status_e::Ok && count == 12);
    CHECK(vm.Set("Count", 15.0) == Status_e::Ok && count == 15);
    CHECK(vm.Set("Flag", "false") == Status_e::Ok && !flag);
    CHECK(vm.Set("Flag", 1) == Status_e::Ok && flag);
    CHECK(vm.Set("Precise", "0.5") == Status_e::Ok && precise == 0.5);
    CHECK(vm.Set("Text", 12) == Status_e::Ok && text == "12");
    CHECK(vm.Set("Ratio", 3) == Status_e::Ok && ratio == 3.0f);

    // Incompatible values: TypeMismatch, the variable is unchanged.
    CHECK(vm.Set("Count", "abc") == Status_e::TypeMismatch && count == 15);
    CHECK(vm.Set("Count", 2.5) == Status_e::TypeMismatch && count == 15);
    CHECK(vm.Set("Count", Value_t()) == Status_e::TypeMismatch && count == 15);
    CHECK(vm.Set("Count", newImage) == Status_e::TypeMismatch && count == 15);
    CHECK(vm.Set("Count", int64_t(1) << 40) == Status_e::TypeMismatch && count == 15); // Does not fit in an int.
    CHECK(vm.Set("Small", 200) == Status_e::TypeMismatch && small == -7);
    CHECK(vm.Set("Small", -129) == Status_e::TypeMismatch && small == -7);
    CHECK(vm.Set("Byte", -1) == Status_e::TypeMismatch && byte == 255);
    CHECK(vm.Set("Byte", 256) == Status_e::TypeMismatch && byte == 255);
    CHECK(vm.Set("Unsigned32", 4294967296LL) == Status_e::TypeMismatch && unsigned32 == 4000000000u);
    CHECK(vm.Set("Flag", "maybe") == Status_e::TypeMismatch && flag);
    CHECK(vm.Set("Flag", Value_t()) == Status_e::TypeMismatch && flag);
    CHECK(vm.Set("Ratio", 1e300) == Status_e::TypeMismatch && ratio == 3.0f); // Too large for a float.
    CHECK(vm.Set("Precise", "x") == Status_e::TypeMismatch && precise == 0.5);
    CHECK(vm.Set("Text", Value_t()) == Status_e::TypeMismatch && text == "12");
    CHECK(vm.Set("Image", 5) == Status_e::TypeMismatch && image == newImage);
    CHECK(vm.Set("Image", "x") == Status_e::TypeMismatch && image == newImage);

    // Read-only and unknown.
    CHECK(vm.Set("Constant", "other") == Status_e::ReadOnly && constant == "fixed");
    CHECK(vm.Set("Nope", 1) == Status_e::Unknown);
    CHECK(vm.Get("Nope").Status == Status_e::Unknown && vm.Get("Nope").Value.IsNull());
    CHECK(vm.Get("count").Status == Status_e::Unknown); // Case sensitive.

    // The variables are read directly: a change that does not go through the ViewModel is seen.
    count = 99;
    CHECK(vm.Get("Count").Value == Value_t(99));
    text = "direct";
    CHECK(vm.Get("Text").Value.AsStringView() == "direct");

    CHECK(fixture.Errors.empty());
}

void ComputedProperties()
{
    Fixture_t fixture;
    int volume       = 10;
    std::string name = "initial";
    ViewModel_t vm;

    // Read-only, for each kind of result.
    CHECK(vm.Property("Summary", [&]() { return "volume "s + std::to_string(volume); }));
    CHECK(vm.Property("View", [&]() { return std::string_view(name); }));
    CHECK(vm.Property("Literal", []() { return "literal"; }));
    CHECK(vm.Property("Number", []() { return 3u; }));
    CHECK(vm.Property("Real", []() { return 1.5f; }));
    CHECK(vm.Property("Truth", []() { return true; }));
    CHECK(vm.Property("Dynamic", [&]() { return volume > 5 ? Value_t("big") : Value_t(volume); }));
    CHECK(vm.Property("Picture", []() { return ImageRef_t(); }));

    CHECK(vm.Get("Summary").Value == Value_t("volume 10"));
    CHECK(vm.Get("View").Value == Value_t("initial"));
    CHECK(vm.Get("Literal").Value == Value_t("literal"));
    CHECK(vm.Get("Number").Value == Value_t(3));
    CHECK(vm.Get("Real").Value == Value_t(1.5));
    CHECK(vm.Get("Truth").Value == Value_t(true));
    CHECK(vm.Get("Dynamic").Value == Value_t("big"));
    CHECK(vm.Get("Picture").Value.Type() == ValueType_e::Image);

    // The value follows what the getter reads.
    volume = 2;
    name   = "renamed";
    CHECK(vm.Get("Summary").Value == Value_t("volume 2"));
    CHECK(vm.Get("View").Value == Value_t("renamed"));
    CHECK(vm.Get("Dynamic").Value == Value_t(2));

    // A computed property has no setter: refused, nothing changes.
    CHECK(vm.Set("Summary", "x") == Status_e::ReadOnly);
    CHECK(vm.Set("Number", 1) == Status_e::ReadOnly);
    CHECK(vm.Set("Dynamic", 1) == Status_e::ReadOnly);
    CHECK(vm.Get("Summary").Value == Value_t("volume 2"));

    // With a setter, converted to the type of the getter.
    int received = -1;
    CHECK(vm.Property(
        "Volume",
        [&]() { return volume; },
        [&](int value)
        {
            received = value;
            volume   = value;
        }));
    CHECK(vm.Set("Volume", 33) == Status_e::Ok && volume == 33 && received == 33);
    CHECK(vm.Set("Volume", "44") == Status_e::Ok && volume == 44);
    CHECK(vm.Set("Volume", "forty") == Status_e::TypeMismatch && volume == 44 && received == 44);
    CHECK(vm.Set("Volume", int64_t(1) << 40) == Status_e::TypeMismatch && volume == 44);
    CHECK(vm.Get("Volume").Value == Value_t(44));

    std::string stored;
    CHECK(vm.Property("Label", [&]() { return stored; }, [&](const std::string &value) { stored = value; }));
    CHECK(vm.Set("Label", "abc") == Status_e::Ok && stored == "abc");
    CHECK(vm.Set("Label", 5) == Status_e::Ok && stored == "5");

    std::string viewStored;
    CHECK(vm.Property("ViewLabel", [&]() { return std::string_view(viewStored); }, [&](std::string_view value) { viewStored = std::string(value); }));
    CHECK(vm.Set("ViewLabel", "xyz") == Status_e::Ok && viewStored == "xyz");

    // A dynamic property receives the value as it is.
    Value_t anything;
    CHECK(vm.Property("Anything", [&]() { return anything; }, [&](const Value_t &value) { anything = value; }));
    CHECK(vm.Set("Anything", Value_t("str")) == Status_e::Ok && anything == Value_t("str"));
    CHECK(vm.Set("Anything", Value_t(1.5)) == Status_e::Ok && anything == Value_t(1.5));
    CHECK(vm.Set("Anything", Value_t()) == Status_e::Ok && anything.IsNull());
    CHECK(vm.Get("Anything").Value.IsNull());

    // The declared types.
    std::vector<MemberInfo_t> members = vm.Members();
    auto typeOf                       = [&](const char *memberName)
    {
        for (const MemberInfo_t &member : members)
        {
            if (member.Name == memberName)
                return member.Type;
        }
        return ValueType_e::Command;
    };
    CHECK(typeOf("Summary") == ValueType_e::String);
    CHECK(typeOf("View") == ValueType_e::String);
    CHECK(typeOf("Literal") == ValueType_e::String);
    CHECK(typeOf("Number") == ValueType_e::Int);
    CHECK(typeOf("Real") == ValueType_e::Double);
    CHECK(typeOf("Truth") == ValueType_e::Bool);
    CHECK(typeOf("Dynamic") == ValueType_e::Null);
    CHECK(typeOf("Picture") == ValueType_e::Image);
    CHECK(typeOf("Volume") == ValueType_e::Int);

    CHECK(fixture.Errors.empty());
}

// ----- ViewModel_t: commands --------------------------------------------------------------------------------------------------------

void CommandsWithAndWithoutPredicate()
{
    Fixture_t fixture;
    ViewModel_t vm;

    std::vector<Value_t> received;
    int plainRuns = 0;
    bool allowed  = true;

    CHECK(vm.Command("Plain", [&](const Value_t &parameter) { received.push_back(parameter); }));
    CHECK(vm.Command("NoParameter", [&]() { ++plainRuns; }));
    CHECK(vm.Command("Guarded", [&](const Value_t &parameter) { received.push_back(parameter); }, [&](const Value_t &parameter) { return allowed && parameter.AsInt() >= 0; }));
    CHECK(vm.Command("GuardedNoParameter", [&]() { ++plainRuns; }, [&]() { return allowed; }));

    // Without predicate: always runs, with the parameter.
    CHECK(vm.Invoke("Plain", 5) == Status_e::Ok);
    CHECK(vm.Invoke("Plain", "text") == Status_e::Ok);
    CHECK(vm.Invoke("Plain") == Status_e::Ok);
    CHECK(received.size() == 3 && received[0] == Value_t(5) && received[1] == Value_t("text") && received[2].IsNull());

    CHECK(vm.Invoke("NoParameter", 99) == Status_e::Ok && plainRuns == 1);

    // With predicate: the parameter is given to both.
    received.clear();
    CHECK(vm.Invoke("Guarded", 4) == Status_e::Ok);
    CHECK(vm.Invoke("Guarded", -1) == Status_e::NotExecutable);
    CHECK(received.size() == 1 && received[0] == Value_t(4)); // The refused call did not run.
    allowed = false;
    CHECK(vm.Invoke("Guarded", 4) == Status_e::NotExecutable);
    CHECK(received.size() == 1);

    CHECK(vm.Invoke("GuardedNoParameter") == Status_e::NotExecutable && plainRuns == 1);
    allowed = true;
    CHECK(vm.Invoke("GuardedNoParameter") == Status_e::Ok && plainRuns == 2);
    CHECK(vm.Invoke("GuardedNoParameter", 5) == Status_e::Ok && plainRuns == 3);
    allowed = false;
    CHECK(vm.Invoke("GuardedNoParameter") == Status_e::NotExecutable && plainRuns == 3);

    // The command as a value: it can be asked whether it can run, and run.
    allowed                    = true;
    const Value_t commandValue = vm.Get("Guarded").Value;
    const Command_t *command   = commandValue.AsCommand();
    CHECK(command != nullptr && command->HasCanExecute());
    CHECK(command->CanExecute(1) && !command->CanExecute(-1));
    CHECK(command->Execute(7) == Status_e::Ok && received.back() == Value_t(7));
    CHECK(command->Execute(-7) == Status_e::NotExecutable);
    CHECK(!vm.Get("Plain").Value.AsCommand()->HasCanExecute());
    CHECK(vm.Get("Plain").Value.AsCommand()->CanExecute(Value_t()));

    // A command is not a property, and the reverse.
    CHECK(vm.Set("Plain", 1) == Status_e::ReadOnly);
    int number = 0;
    CHECK(vm.Property("Number", &number));
    CHECK(vm.Invoke("Number") == Status_e::Unknown);
    CHECK(vm.Invoke("Missing") == Status_e::Unknown);

    CHECK(fixture.Errors.empty());
}

// ----- ViewModel_t: exceptions of the host ------------------------------------------------------------------------------------------

void ExceptionsAreReportedNotPropagated()
{
    Fixture_t fixture;
    ViewModel_t vm;

    int commandRuns = 0;
    CHECK(vm.Property("BadGetter", []() -> int { throw std::runtime_error("getter failed"); }));
    CHECK(vm.Property("BadSetter", []() { return 1; }, [](int) { throw std::runtime_error("setter failed"); }));
    CHECK(vm.Property("NotAnException", []() -> int { throw 42; }));
    CHECK(vm.Command(
        "BadCommand",
        [&]()
        {
            ++commandRuns;
            throw std::runtime_error("command failed");
        }));
    CHECK(vm.Command("BadPredicate", [&]() { ++commandRuns; }, []() -> bool { throw std::runtime_error("predicate failed"); }));
    CHECK(vm.Property("Fine", []() { return 1; }));

    const GetResult_t getter = vm.Get("BadGetter");
    CHECK(getter.Status == Status_e::Failed && getter.Value.IsNull() && !getter.Ok());
    CHECK(fixture.Errors.size() == 1 && fixture.Errors[0] == "getter \"BadGetter\": getter failed");

    CHECK(vm.Set("BadSetter", 5) == Status_e::Failed);
    CHECK(fixture.Errors.size() == 2 && fixture.Errors[1] == "setter failed");

    // A value that does not convert is a TypeMismatch before the setter is reached: nothing thrown, nothing reported.
    CHECK(vm.Set("BadSetter", "text") == Status_e::TypeMismatch);
    CHECK(fixture.Errors.size() == 2);

    CHECK(vm.Get("NotAnException").Status == Status_e::Failed);
    CHECK(fixture.Errors.size() == 3 && fixture.Errors[2] == "getter \"NotAnException\": unknown exception");

    CHECK(vm.Invoke("BadCommand") == Status_e::Failed && commandRuns == 1);
    CHECK(fixture.Errors.size() == 4 && fixture.Errors[3] == "command failed");

    CHECK(vm.Invoke("BadPredicate") == Status_e::Failed && commandRuns == 1); // The action did not run.
    CHECK(fixture.Errors.size() == 5 && fixture.Errors[4] == "predicate failed");

    const Command_t *predicateCommand = vm.Get("BadPredicate").Value.AsCommand();
    CHECK(predicateCommand != nullptr && !predicateCommand->CanExecute(Value_t()));
    CHECK(fixture.Errors.size() == 6);

    // The ViewModel is still usable.
    CHECK(vm.Get("Fine").Value == Value_t(1));
    CHECK(vm.Invoke("BadCommand") == Status_e::Failed && commandRuns == 2);
    CHECK(fixture.Errors.size() == 7);
}

// A getter that keeps throwing (a bound property read on every frame) is reported once, then again only after it succeeded once.
void AThrowingGetterIsReportedOncePerFailure()
{
    Fixture_t fixture;
    ViewModel_t vm;

    bool fail = true;
    CHECK(vm.Property(
        "Flaky",
        [&]() -> int
        {
            if (fail)
                throw std::runtime_error("not ready");
            return 7;
        }));
    CHECK(vm.Property("Other", []() -> int { throw std::runtime_error("other failed"); }));

    for (int frame = 0; frame < 60; ++frame)
        CHECK(vm.Get("Flaky").Status == Status_e::Failed);
    CHECK(fixture.Errors.size() == 1 && fixture.Errors[0] == "getter \"Flaky\": not ready");

    // Another member has its own state.
    CHECK(vm.Get("Other").Status == Status_e::Failed);
    CHECK(vm.Get("Other").Status == Status_e::Failed);
    CHECK(fixture.Errors.size() == 2 && fixture.Errors[1] == "getter \"Other\": other failed");

    // Recovered, then failing again: reported again, once.
    fail = false;
    CHECK(vm.Get("Flaky").Value == Value_t(7));
    fail = true;
    CHECK(vm.Get("Flaky").Status == Status_e::Failed);
    CHECK(vm.Get("Flaky").Status == Status_e::Failed);
    CHECK(fixture.Errors.size() == 3 && fixture.Errors[2] == "getter \"Flaky\": not ready");
}

// A predicate that keeps throwing (a button asks on every frame) is reported once, then again only after it answered once, and each command has its
// own state. Execute is a user action: it reports every time.
void AThrowingPredicateIsReportedOncePerFailure()
{
    Fixture_t fixture;
    ViewModel_t vm;

    bool fail = true;
    int runs  = 0;
    CHECK(vm.Command(
        "Flaky",
        [&]() { ++runs; },
        [&]() -> bool
        {
            if (fail)
                throw std::runtime_error("not ready");
            return true;
        }));
    CHECK(vm.Command("Other", []() {}, []() -> bool { throw std::runtime_error("other failed"); }));

    const Command_t *flaky = vm.Get("Flaky").Value.AsCommand();
    const Command_t *other = vm.Get("Other").Value.AsCommand();
    CHECK(flaky != nullptr && other != nullptr);

    for (int frame = 0; frame < 100; ++frame)
        CHECK(!flaky->CanExecute(Value_t()));
    CHECK(fixture.Errors.size() == 1 && fixture.Errors[0] == "not ready");

    // Another command has its own state; the parameter does not matter.
    for (int frame = 0; frame < 100; ++frame)
        CHECK(!other->CanExecute(Value_t(frame)));
    CHECK(fixture.Errors.size() == 2 && fixture.Errors[1] == "other failed");

    // Recovered, then failing again: reported again, once.
    fail = false;
    CHECK(flaky->CanExecute(Value_t()));
    CHECK(vm.Invoke("Flaky") == Status_e::Ok && runs == 1);
    fail = true;
    for (int frame = 0; frame < 100; ++frame)
        CHECK(!flaky->CanExecute(Value_t()));
    CHECK(fixture.Errors.size() == 3 && fixture.Errors[2] == "not ready");

    // Invoke is not a frame: it reports each time it finds the predicate throwing.
    CHECK(vm.Invoke("Flaky") == Status_e::Failed && runs == 1);
    CHECK(vm.Invoke("Flaky") == Status_e::Failed);
    CHECK(fixture.Errors.size() == 5);
}

// ----- ViewModel_t: declaration, introspection --------------------------------------------------------------------------------------

void MemberNames()
{
    Fixture_t fixture;
    std::vector<std::string> logged;
    SetLogCallback(&RecordLog, &logged);

    ViewModel_t vm;
    int value = 0;

    CHECK(vm.Property("Valid_Name1", &value));
    CHECK(vm.Property("_underscore", &value));
    CHECK(vm.Property("\xC3\x89l\xC3\xA9ment", &value)); // UTF-8 letters.
    CHECK(vm.Command("Run", []() {}));
    CHECK(logged.empty());

    // Not identifiers: they would be ambiguous in a binding path.
    CHECK(!vm.Property("", &value));
    CHECK(!vm.Property("1abc", &value));
    CHECK(!vm.Property("a.b", &value));
    CHECK(!vm.Property("a b", &value));
    CHECK(!vm.Property("a[0]", &value));
    CHECK(!vm.Property("{a}", &value));
    CHECK(!vm.Property("a,b", &value));
    CHECK(!vm.Property("a=b", &value));
    CHECK(!vm.Command("bad name", []() {}));
    CHECK(logged.size() == 9);

    // Duplicates, across kinds too.
    CHECK(!vm.Property("Valid_Name1", &value));
    CHECK(!vm.Command("Valid_Name1", []() {}));
    CHECK(!vm.Property("Run", &value));
    CHECK(!vm.Command("Run", []() {}));
    CHECK(logged.size() == 13);

    // An empty getter or function is refused too.
    CHECK(!vm.AddProperty("NoGetter", ValueType_e::Int, ViewModel_t::Getter_t(), ViewModel_t::Setter_t()));
    CHECK(!vm.AddCommand("NoFunction", Command_t::Execute_t()));
    CHECK(logged.size() == 15);
    SetLogCallback(nullptr, nullptr);

    // Nothing refused was declared, and the first declaration still stands.
    CHECK(vm.Members().size() == 4);
    CHECK(vm.Get("Run").Value.Type() == ValueType_e::Command);
    CHECK(vm.Get("a.b").Status == Status_e::Unknown);

    CHECK(fixture.Errors.empty());
}

void DescribeIsStable()
{
    Fixture_t fixture;
    bool visible = true;
    int count    = 0;
    ViewModel_t vm;

    CHECK(vm.Property("IsVisible", &visible));
    CHECK(vm.Property("Count", &count));
    CHECK(vm.Property("Title", []() { return "title"s; }));
    CHECK(vm.Property("Volume", []() { return 1.5; }, [](double) {}));
    CHECK(vm.Property("Anything", []() { return Value_t(); }));
    CHECK(vm.Command("Equip", [](const Value_t &) {}, [](const Value_t &) { return true; }));
    CHECK(vm.Command("Close", []() {}));

    const std::string expected = R"({"Properties":[{"Name":"IsVisible","Type":"Bool","ReadOnly":false},{"Name":"Count","Type":"Int","ReadOnly":false},)"
                                 R"({"Name":"Title","Type":"String","ReadOnly":true},{"Name":"Volume","Type":"Double","ReadOnly":false},)"
                                 R"({"Name":"Anything","Type":"Any","ReadOnly":true}],)"
                                 R"("Commands":[{"Name":"Equip","HasCanExecute":true},{"Name":"Close","HasCanExecute":false}]})";

    CHECK(vm.Describe() == expected);

    // Stable: unchanged by reading, writing, running, or calling it again.
    CHECK(vm.Describe() == expected);
    vm.Set("Count", 5);
    vm.Get("Title");
    vm.Invoke("Close");
    CHECK(vm.Describe() == expected);

    // Members(): the same information, in declaration order.
    const std::vector<MemberInfo_t> members = vm.Members();
    CHECK(members.size() == 7);
    CHECK(members[0].Name == "IsVisible" && members[0].Kind == MemberKind_e::Property && members[0].Type == ValueType_e::Bool && !members[0].ReadOnly);
    CHECK(members[2].ReadOnly);
    CHECK(members[5].Name == "Equip" && members[5].Kind == MemberKind_e::Command && members[5].Type == ValueType_e::Command && members[5].HasCanExecute && members[5].ReadOnly);
    CHECK(!members[6].HasCanExecute);

    // Empty.
    ViewModel_t empty;
    CHECK(empty.Describe() == R"({"Properties":[],"Commands":[]})");

    // A name that is not valid UTF-8 does not make Describe throw: the byte is replaced.
    ViewModel_t binary;
    CHECK(binary.Property(
        "bad\xFF"
        "name",
        &count));
    const std::string described = binary.Describe();
    CHECK(described.find("\xEF\xBF\xBD") != std::string::npos);

    CHECK(fixture.Errors.empty());
}

// ----- ViewModel_t: derived, composed, nested values ---------------------------------------------------------------------------------

class InventoryViewModel_t : public ViewModel_t
{
  public:
    InventoryViewModel_t()
    {
        Property("IsVisible", &_IsVisible);
        Property("Summary", [this]() { return std::to_string(_Equipped) + " equipped"; });
        Command(
            "Equip",
            [this](const Value_t &id)
            {
                ++_Equipped;
                _LastId = id.AsString();
            },
            [this](const Value_t &id) { return !id.AsStringView().empty(); });
    }

    bool _IsVisible = false;
    int _Equipped   = 0;
    std::string _LastId;
};

class Composed_t
{
  public:
    Composed_t()
    {
        _ViewModel.Property("Value", &_Value);
        _ViewModel.Command("Reset", [this]() { _Value = 0; });
    }

    ViewModel_t &ViewModel() { return _ViewModel; }

    int _Value = 4;

  private:
    ViewModel_t _ViewModel;
};

void DerivedAndComposedViewModels()
{
    Fixture_t fixture;

    InventoryViewModel_t derived;
    CHECK(derived.Set("IsVisible", true) == Status_e::Ok && derived._IsVisible);
    CHECK(derived.Get("Summary").Value == Value_t("0 equipped"));
    CHECK(derived.Invoke("Equip", "SWORD") == Status_e::Ok);
    CHECK(derived.Invoke("Equip", "") == Status_e::NotExecutable);
    CHECK(derived.Invoke("Equip") == Status_e::NotExecutable);
    CHECK(derived.Get("Summary").Value == Value_t("1 equipped") && derived._LastId == "SWORD");

    Composed_t composed;
    CHECK(composed.ViewModel().Get("Value").Value == Value_t(4));
    CHECK(composed.ViewModel().Set("Value", 9) == Status_e::Ok && composed._Value == 9);
    CHECK(composed.ViewModel().Invoke("Reset") == Status_e::Ok && composed._Value == 0);

    // A ViewModel can be used through a pointer to its base, and as a borrowed value.
    ViewModel_t *base = &derived;
    CHECK(Value_t::FromViewModel(base).AsViewModel()->Get("Summary").Ok());
}

void ListAndViewModelPropertiesAreBorrowed()
{
    Fixture_t fixture;

    TestList_t list;
    list.Items = {5, 6};
    ViewModel_t child;
    int childValue = 1;
    CHECK(child.Property("Value", &childValue));

    ViewModel_t vm;
    CHECK(vm.AddProperty("Items", ValueType_e::List, [&list]() { return Value_t::FromList(&list); }, ViewModel_t::Setter_t()));
    CHECK(vm.AddProperty("Child", ValueType_e::ViewModel, [&child]() { return Value_t::FromViewModel(&child); }, ViewModel_t::Setter_t()));

    const GetResult_t items = vm.Get("Items");
    CHECK(items.Ok() && items.Value.AsList() == &list && items.Value.AsList()->Count() == 2);
    const GetResult_t childResult = vm.Get("Child");
    CHECK(childResult.Ok() && childResult.Value.AsViewModel() == &child);
    CHECK(childResult.Value.AsViewModel()->Get("Value").Value == Value_t(1));

    // Read-only; the list reflects its container at the time of the read (the value does not copy it).
    CHECK(vm.Set("Items", 1) == Status_e::ReadOnly);
    CHECK(vm.Set("Child", 1) == Status_e::ReadOnly);
    list.Items.push_back(7);
    CHECK(items.Value.AsList()->Count() == 3);

    // The declared types appear in the description.
    CHECK(vm.Describe().find(R"("Name":"Items","Type":"List")") != std::string::npos);
    CHECK(vm.Describe().find(R"("Name":"Child","Type":"ViewModel")") != std::string::npos);
}

// ----- ViewModelRegistry_t ----------------------------------------------------------------------------------------------------------

void RegistryRegisterFindUnregister()
{
    Fixture_t fixture;
    std::vector<std::string> logged;

    ViewModelRegistry_t registry;
    auto first  = std::make_shared<ViewModel_t>();
    auto second = std::make_shared<ViewModel_t>();
    int number  = 5;
    first->Property("Number", &number);

    CHECK(registry.Find("First") == nullptr);
    CHECK(registry.Register("First", first));
    CHECK(registry.Register("Second", second));
    CHECK(registry.Find("First") == first);
    CHECK(registry.Find("Second") == second);
    CHECK(registry.Find("Third") == nullptr);
    CHECK(registry.Find("first") == nullptr); // Case sensitive.
    CHECK((registry.Names() == std::vector<std::string>{"First", "Second"}));
    CHECK(registry.Find("First")->Get("Number").Value == Value_t(5));

    // Refused: invalid name, null ViewModel, name already used by a live ViewModel.
    SetLogCallback(&RecordLog, &logged);
    CHECK(!registry.Register("", first));
    CHECK(!registry.Register("bad name", first));
    CHECK(!registry.Register("Null", nullptr));
    CHECK(!registry.Register("First", second));
    SetLogCallback(nullptr, nullptr);
    CHECK(logged.size() == 4);
    CHECK(registry.Find("First") == first);

    CHECK(registry.Unregister("First"));
    CHECK(!registry.Unregister("First"));
    CHECK(registry.Find("First") == nullptr);
    CHECK(registry.Register("First", second)); // The name is free again.
    CHECK(registry.Find("First") == second);
    CHECK((registry.Names() == std::vector<std::string>{"Second", "First"}));

    // Registering the same ViewModel under two names is allowed.
    CHECK(registry.Register("Alias", second));
    CHECK(registry.Find("Alias") == registry.Find("Second"));

    CHECK(fixture.Errors.empty());
}

void RegistryDoesNotKeepViewModelsAlive()
{
    Fixture_t fixture;
    ViewModelRegistry_t registry;

    auto viewModel                     = std::make_shared<ViewModel_t>();
    std::weak_ptr<ViewModel_t> watcher = viewModel;
    CHECK(registry.Register("Main", viewModel));
    CHECK(viewModel.use_count() == 1); // The registry holds a weak reference.

    {
        // Found, and kept alive only by the pointer that Find returned.
        std::shared_ptr<ViewModel_t> found = registry.Find("Main");
        CHECK(found == viewModel && viewModel.use_count() == 2);
    }
    CHECK(viewModel.use_count() == 1);

    // Destroyed: seen as absent, listed nowhere.
    viewModel.reset();
    CHECK(watcher.expired());
    CHECK(registry.Find("Main") == nullptr);
    CHECK(registry.Names().empty());
    CHECK(registry.Describe() == R"({"ViewModels":[]})");

    // The name of a destroyed ViewModel can be reused, without Unregister.
    auto replacement = std::make_shared<ViewModel_t>();
    CHECK(registry.Register("Main", replacement));
    CHECK(registry.Find("Main") == replacement);
    CHECK((registry.Names() == std::vector<std::string>{"Main"}));

    // A ViewModel destroyed while another one stays.
    auto other = std::make_shared<ViewModel_t>();
    CHECK(registry.Register("Other", other));
    replacement.reset();
    CHECK(registry.Find("Main") == nullptr);
    CHECK(registry.Find("Other") == other);
    CHECK((registry.Names() == std::vector<std::string>{"Other"}));

    // Unregister reports a name that is registered even when its ViewModel is gone.
    CHECK(registry.Unregister("Main"));
    CHECK(!registry.Unregister("Main"));

    // The registry may be destroyed before or after its ViewModels.
    auto late = std::make_shared<ViewModel_t>();
    {
        ViewModelRegistry_t shortLived;
        CHECK(shortLived.Register("Late", late));
    }
    CHECK(late.use_count() == 1);
}

void RegistryDescribe()
{
    Fixture_t fixture;
    ViewModelRegistry_t registry;

    CHECK(registry.Describe() == R"({"ViewModels":[]})");

    auto inventory = std::make_shared<ViewModel_t>();
    bool visible   = false;
    inventory->Property("IsVisible", &visible);
    inventory->Command("Equip", [](const Value_t &) {}, [](const Value_t &) { return true; });

    auto overlay = std::make_shared<ViewModel_t>();
    overlay->Property("Title", []() { return "x"s; });

    CHECK(registry.Register("Inventory", inventory));
    CHECK(registry.Register("Overlay", overlay));

    const std::string expected =
        R"({"ViewModels":[{"Name":"Inventory","Properties":[{"Name":"IsVisible","Type":"Bool","ReadOnly":false}],"Commands":[{"Name":"Equip","HasCanExecute":true}]},)"
        R"({"Name":"Overlay","Properties":[{"Name":"Title","Type":"String","ReadOnly":true}],"Commands":[]}]})";
    CHECK(registry.Describe() == expected);
    CHECK(registry.Describe() == expected);

    // A ViewModel destroyed disappears from the description.
    overlay.reset();
    CHECK(
        registry.Describe() ==
        R"({"ViewModels":[{"Name":"Inventory","Properties":[{"Name":"IsVisible","Type":"Bool","ReadOnly":false}],"Commands":[{"Name":"Equip","HasCanExecute":true}]}]})");
}

struct TestCase_t
{
    const char *Name;
    void (*Function)();
};

#define TEST_CASE(name) {#name, &name}

const TestCase_t g_Tests[] = {
    TEST_CASE(ValueConstruction),
    TEST_CASE(ValueConversionToBool),
    TEST_CASE(ValueConversionToInt),
    TEST_CASE(ValueConversionToDouble),
    TEST_CASE(ValueConversionToString),
    TEST_CASE(ValueEquality),
    TEST_CASE(ValueBorrowedTypes),
    TEST_CASE(PropertiesOnVariables),
    TEST_CASE(ComputedProperties),
    TEST_CASE(CommandsWithAndWithoutPredicate),
    TEST_CASE(ExceptionsAreReportedNotPropagated),
    TEST_CASE(AThrowingGetterIsReportedOncePerFailure),
    TEST_CASE(AThrowingPredicateIsReportedOncePerFailure),
    TEST_CASE(MemberNames),
    TEST_CASE(DescribeIsStable),
    TEST_CASE(DerivedAndComposedViewModels),
    TEST_CASE(ListAndViewModelPropertiesAreBorrowed),
    TEST_CASE(RegistryRegisterFindUnregister),
    TEST_CASE(RegistryDoesNotKeepViewModelsAlive),
    TEST_CASE(RegistryDescribe),
};

} // namespace

int main()
{
    for (const TestCase_t &test : g_Tests)
    {
        const int before = g_Failures;
        try
        {
            test.Function();
        }
        catch (const std::exception &e)
        {
            std::fprintf(stderr, "  unexpected exception: %s\n", e.what());
            ++g_Failures;
        }
        catch (...)
        {
            std::fprintf(stderr, "  unexpected exception\n");
            ++g_Failures;
        }

        std::printf("[%s] %s\n", g_Failures == before ? " ok " : "FAIL", test.Name);
        std::fflush(stdout);
    }

    std::printf("viewmodel_test: %d failed check(s)\n", g_Failures);
    return g_Failures == 0 ? 0 : 1;
}
