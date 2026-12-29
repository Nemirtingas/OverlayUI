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

#include <OverlayUi/Binding.h>

#include <OverlayUi/Converter.h>
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/Value.h>
#include <OverlayUi/ViewModel.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace OverlayUi;
using namespace std::string_literals;

// ----- Allocation counter ----------------------------------------------------------------------------------------------------------
// Replaces the global operator new of this executable only. It counts the allocations of the calling thread while it is armed, to check that reading
// a binding allocates nothing in the common case.

namespace
{

thread_local bool t_CountAllocations = false;
thread_local size_t t_Allocations    = 0;

void *Allocate(size_t size)
{
    if (t_CountAllocations)
        ++t_Allocations;

    if (void *memory = std::malloc(size == 0 ? 1 : size))
        return memory;
    throw std::bad_alloc();
}

// Runs `function` and returns how many times this thread allocated meanwhile.
template <typename F>
size_t CountAllocations(F &&function)
{
    t_Allocations      = 0;
    t_CountAllocations = true;
    function();
    t_CountAllocations = false;
    return t_Allocations;
}

} // namespace

void *operator new(size_t size)
{
    return Allocate(size);
}

void *operator new[](size_t size)
{
    return Allocate(size);
}

void operator delete(void *memory) noexcept
{
    std::free(memory);
}

void operator delete[](void *memory) noexcept
{
    std::free(memory);
}

void operator delete(void *memory, size_t) noexcept
{
    std::free(memory);
}

void operator delete[](void *memory, size_t) noexcept
{
    std::free(memory);
}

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

// Bindings only run in the UI queue: the fixture holds a frame, and records the errors reported through the queue.
struct Fixture_t
{
    Fixture_t()
    {
        Queue.SetErrorCallback(&RecordError, &Errors);
        Frame = Queue.EnterFrame();
    }

    // How many reported messages contain `text`.
    size_t Count(std::string_view text) const
    {
        size_t count = 0;
        for (const std::string &error : Errors)
        {
            if (error.find(text) != std::string::npos)
                ++count;
        }
        return count;
    }

    std::vector<std::string> Errors; // Declared before the queue: it must outlive the callback.
    UiQueue_t Queue;
    FrameScope_t Frame;
};

// ----- The model of the tests ----------------------------------------------------------------------------------------------------------

struct Profile_t : ViewModel_t
{
    Profile_t()
    {
        Property("Name", &Name);
        Property("Level", &Level);
        Property("Online", &Online);
    }

    std::string Name = "Bob";
    int Level        = 3;
    bool Online      = true;
};

struct Item_t
{
    int Id = 0;
    std::string Title;
    int Score = 0;
};

struct ItemViewModel_t : ViewModel_t
{
    explicit ItemViewModel_t(Item_t &item)
    {
        Property("Title", &item.Title);
        Property("Score", &item.Score);
    }
};

class TestList_t final : public IList_t
{
  public:
    size_t Count() const override { return 0; }
    Value_t At(size_t) const override { return Value_t(); }
    Value_t KeyAt(size_t) const override { return Value_t(); }
};

struct Model_t : ViewModel_t
{
    Model_t()
    {
        Property("Title", &Title);
        Property("Count", &Count);
        Property("Ratio", &Ratio);
        Property("Enabled", &Enabled);
        Property("Fixed", static_cast<const int *>(&FixedValue)); // read only
        Property("Computed", [this]() { return Count * 2; });     // read only
        Property("Throws", []() -> int { throw std::runtime_error("getter failure"); });
        Property("Dynamic", [this]() { return Dynamic; });
        Property("Icon", &Icon);
        Child("Profile", &Profile);
        Child("Selected", [this]() -> ViewModel_t * { return Selected; });
        List("Items", &Items, [](Item_t &item) { return std::make_unique<ItemViewModel_t>(item); }, [](const Item_t &item) { return item.Id; });
        List("Names", &Names);
        Command(
            "Run",
            [this](const Value_t &parameter)
            {
                ++Runs;
                LastParameter = parameter;
            });
    }

    std::string Title = "hello";
    int Count         = 5;
    double Ratio      = 2.5;
    bool Enabled      = true;
    int FixedValue    = 42;
    Value_t Dynamic   = Value_t(3);
    ImageRef_t Icon;
    Profile_t Profile;
    ViewModel_t *Selected = nullptr;
    std::vector<Item_t> Items;
    std::vector<std::string> Names;
    int Runs = 0;
    Value_t LastParameter;
};

// A context for a view of `model`.
BindingContext_t ContextOf(Model_t &model, const ViewModelRegistry_t *registry = nullptr)
{
    return BindingContext_t(Value_t::FromViewModel(&model), registry);
}

template <typename T>
Bound_t<T> Make(std::string_view text, const ConverterRegistry_t *converters = nullptr)
{
    BoundResult_t<T> result = Bound_t<T>::FromString(text, converters);
    if (!result.Ok)
    {
        std::fprintf(stderr, "  cannot build \"%.*s\": %s (at %zu)\n", static_cast<int>(text.size()), text.data(), result.Error.Message.c_str(), result.Error.Position);
        ++g_Failures;
    }
    return result.Bound;
}

BindingSpec_t FromObject(std::initializer_list<std::pair<const char *, Value_t>> members)
{
    BindingSpec_t spec;
    for (const auto &member : members)
    {
        BindingError_t error;
        if (!ApplyBindingKey(spec, member.first, member.second, error))
        {
            std::fprintf(stderr, "  ApplyBindingKey(%s) failed: %s\n", member.first, error.Message.c_str());
            ++g_Failures;
        }
    }
    return spec;
}

BindingSpec_t FromShort(std::string_view text)
{
    BindingTextResult_t parsed = ParseBindingString(text);
    if (!parsed.IsBinding())
    {
        std::fprintf(stderr, "  \"%.*s\" is not a binding: %s\n", static_cast<int>(text.size()), text.data(), parsed.Error.Message.c_str());
        ++g_Failures;
    }
    return parsed.Spec;
}

// ===== Short form ==================================================================================================================

void ParseShortFormValid()
{
    {
        const BindingSpec_t spec = FromShort("{Binding}");
        CHECK(spec.Path.IsEmpty());
        CHECK(spec.Mode == BindingMode_e::OneWay);
        CHECK(spec.Source == BindingSource_e::Self);
        CHECK(spec.ViewModel.empty() && spec.Converter.empty());
        CHECK(spec.ConverterParameter.IsNull());
        CHECK(!spec.Fallback);
    }
    {
        const BindingSpec_t spec = FromShort("{Binding Title}");
        CHECK(spec.Path.Text() == "Title");
        CHECK(spec.Mode == BindingMode_e::OneWay);
    }
    {
        const BindingSpec_t spec = FromShort("{Binding Items[3].Title, Mode=TwoWay}");
        CHECK(spec.Path.Text() == "Items[3].Title");
        CHECK(spec.Mode == BindingMode_e::TwoWay);
    }

    // Spaces and tabs around the items, the keys and the values are ignored.
    CHECK(FromShort("{Binding  A.B ,  Mode = TwoWay ,Source= Root }") == FromObject({{"Binding", "A.B"}, {"Mode", "TwoWay"}, {"Source", "Root"}}));
    CHECK(FromShort("{\tBinding\tA.B\t,\tMode\t=\tOneTime\t}") == FromObject({{"Binding", "A.B"}, {"Mode", "OneTime"}}));
    CHECK(FromShort("{Binding\nA.B\n}") == FromObject({{"Binding", "A.B"}}));
    CHECK(FromShort("{Binding Path=A.B}") == FromShort("{Binding A.B}"));
    CHECK(FromShort("{Binding Mode=OneTime}").Path.IsEmpty());
    CHECK(FromShort("{Binding .}").Path.IsEmpty());
    CHECK(FromShort("{Binding [2].Title}").Path.Text() == "[2].Title");

    // Sources.
    CHECK(FromShort("{Binding X, Source=Self}").Source == BindingSource_e::Self);
    CHECK(FromShort("{Binding X, Source=Parent}").Source == BindingSource_e::Parent);
    CHECK(FromShort("{Binding X, Source=Root}").Source == BindingSource_e::Root);
    {
        const BindingSpec_t spec = FromShort("{Binding X, Source=ViewModel=Settings}");
        CHECK(spec.Source == BindingSource_e::ViewModel);
        CHECK(spec.ViewModel == "Settings");
        CHECK(spec == FromShort("{Binding X, ViewModel=Settings}"));
    }

    // Converter, parameter, fallback: bare values are typed, quoted ones are strings.
    {
        const BindingSpec_t spec = FromShort("{Binding X, Converter=Format, ConverterParameter='{0} items, ok', Fallback='none'}");
        CHECK(spec.Converter == "Format");
        CHECK(spec.ConverterParameter == Value_t("{0} items, ok"));
        CHECK(spec.Fallback && *spec.Fallback == Value_t("none"));
    }
    CHECK(FromShort("{Binding X, ConverterParameter=12}").ConverterParameter == Value_t(12));
    CHECK(FromShort("{Binding X, ConverterParameter=-12}").ConverterParameter == Value_t(-12));
    CHECK(FromShort("{Binding X, ConverterParameter=1.5}").ConverterParameter == Value_t(1.5));
    CHECK(FromShort("{Binding X, ConverterParameter=1e3}").ConverterParameter == Value_t(1000.0));
    CHECK(FromShort("{Binding X, ConverterParameter=true}").ConverterParameter == Value_t(true));
    CHECK(FromShort("{Binding X, ConverterParameter=False}").ConverterParameter == Value_t(false));
    CHECK(FromShort("{Binding X, ConverterParameter=abc}").ConverterParameter == Value_t("abc"));
    CHECK(FromShort("{Binding X, ConverterParameter=12abc}").ConverterParameter == Value_t("12abc"));
    CHECK(FromShort("{Binding X, ConverterParameter='12'}").ConverterParameter == Value_t("12"));
    CHECK(FromShort("{Binding X, ConverterParameter='true'}").ConverterParameter == Value_t("true"));
    CHECK(FromShort("{Binding X, ConverterParameter=\"a'b\"}").ConverterParameter == Value_t("a'b"));
    CHECK(FromShort("{Binding X, ConverterParameter='it\\'s'}").ConverterParameter == Value_t("it's"));
    CHECK(FromShort("{Binding X, ConverterParameter='a\\\\b'}").ConverterParameter == Value_t("a\\b"));
    CHECK(FromShort("{Binding X, ConverterParameter=''}").ConverterParameter == Value_t(""));
    CHECK(FromShort("{Binding X, Fallback=a=b}").Fallback == std::optional<Value_t>(Value_t("a=b")));
    CHECK(FromShort("{Binding X, Fallback=-3}").Fallback == std::optional<Value_t>(Value_t(-3)));
    CHECK(FromShort("{Binding X, Fallback=nan}").Fallback == std::optional<Value_t>(Value_t("nan")));
    CHECK(FromShort("{Binding X, Fallback=  spaced out  }").Fallback == std::optional<Value_t>(Value_t("spaced out")));
}

void LiteralsAndTheEscapedBrace()
{
    const auto literal = [](std::string_view text, std::string_view expected)
    {
        const BindingTextResult_t result = ParseBindingString(text);
        CHECK(result.Kind == BindingTextKind_e::Literal);
        CHECK(result.Ok() && !result.IsBinding());
        CHECK(result.Literal == expected);
    };

    literal("", "");
    literal("Hello", "Hello");
    literal("Hello {Binding X}", "Hello {Binding X}");
    literal(" {Binding X}", " {Binding X}");
    literal("}", "}");
    literal("{{Binding X}", "{Binding X}");
    literal("{{", "{");
    literal("{{{", "{{");
    literal("{{x}}", "{x}}");
}

struct ParseError_t
{
    const char *Text;
    const char *Marker; // The error is at the first occurrence of this text in Text, plus Delta.
    int Delta;
    const char *Message; // A part of the message.
};

void ParseShortFormErrorsHavePositions()
{
    // Position: where Marker starts in Text, plus Delta. An empty Marker is the end of the text.
    const ParseError_t cases[] = {
        {"{", "", 0, "expected \"Binding\""},
        {"{Bnding X}", "Bnding", 0, "expected \"Binding\""},
        {"{Bindingfoo}", "Bindingfoo", 0, "expected \"Binding\""},
        {"{Foo}", "Foo", 0, "expected \"Binding\""},
        {"{Binding", "", 0, "missing closing"},
        {"{Binding X", "", 0, "missing closing"},
        {"{Binding X, Mode=TwoWay", "", 0, "missing closing"},
        {"{Binding X, Mode=", "", 0, "missing closing"},
        {"{Binding X,}", "}", 0, "expected a key after ','"},
        {"{Binding X, }", "}", 0, "expected a key after ','"},
        {"{Binding ,}", ",", 0, "expected a path"},
        {"{Binding =3}", "=", 0, "expected a key before '='"},
        {"{Binding X, =3}", "=", 0, "expected a key before '='"},
        {"{Binding X, Y}", "Y", 0, "expected \"Key=value\""},
        {"{Binding X, Mode=Sideways}", "Sideways", 0, "unknown Mode"},
        {"{Binding X, Mode=TwoWay, Mode=OneWay}", "Mode=OneWay", 0, "given twice"},
        {"{Binding X, Path=Y}", "Path", 0, "given twice"},
        {"{Binding X, Source=Root, ViewModel=Main}", "ViewModel", 0, "given twice"},
        {"{Binding X, Foo=1}", "Foo", 0, "unknown binding key"},
        {"{Binding X, Mode=}", "}", 0, "expected a value"},
        {"{Binding X, Mode=,}", ",}", 0, "expected a value"},
        {"{Binding X, Fallback='unterminated}", "'unterminated", 0, "unterminated quoted value"},
        {"{Binding X, Fallback='a' b}", "b}", 0, "after the quoted value"},
        {"{Binding X, Fallback='\\n'}", "\\n", 0, "invalid escape"},
        {"{Binding X, Fallback={y}}", "{y}", 0, "quote the value"},
        {"{Binding X, ConverterParameter={0}}", "{0}", 0, "quote the value"},
        {"{Binding X} ", "} ", 1, "unexpected text after '}'"},
        {"{Binding X} y", "} y", 1, "unexpected text after '}'"},
        {"{Binding 'X'}", "'X'", 0, "unexpected '''"},
        {"{Binding {X}}", "{X}", 0, "unexpected '{'"},
        {"{Binding A B}", "A B", 1, "invalid path"},
        {"{Binding A..B}", "A..B", 2, "invalid path"},
        {"{Binding Path=[}", "[", 1, "invalid path"},
        {"{Binding A[}", "[", 1, "invalid path"},
        {"{Binding Items[x]}", "[x", 1, "invalid path"},
        {"{Binding X, Source=Nowhere}", "Nowhere", 0, "unknown Source"},
        {"{Binding X, Source=ViewModel}", "ViewModel}", 0, "needs a name"},
        {"{Binding X, Source=ViewModel=}", "ViewModel=}", 0, "not a valid ViewModel name"},
        {"{Binding X, ViewModel=1x}", "1x", 0, "not a valid ViewModel name"},
        {"{Binding X, Converter=1x}", "1x", 0, "not a valid converter name"},
    };

    for (const ParseError_t &test : cases)
    {
        const std::string text           = test.Text;
        const BindingTextResult_t result = ParseBindingString(text);

        const size_t at       = std::string_view(test.Marker).empty() ? text.size() : text.find(test.Marker);
        const size_t expected = at + static_cast<size_t>(test.Delta);

        if (result.Kind != BindingTextKind_e::Error || result.Ok() || result.IsBinding() || result.Error.Position != expected ||
            result.Error.Message.find(test.Message) == std::string::npos)
        {
            std::fprintf(
                stderr,
                "  \"%s\": expected an error \"%s\" at %zu, got kind %d \"%s\" at %zu\n",
                test.Text,
                test.Message,
                expected,
                static_cast<int>(result.Kind),
                result.Error.Message.c_str(),
                result.Error.Position);
            ++g_Failures;
        }
    }
}

void ApplyBindingKeyErrors()
{
    BindingSpec_t spec;
    BindingError_t error;

    CHECK(
        IsBindingKey("Binding") && IsBindingKey("Path") && IsBindingKey("Mode") && IsBindingKey("Source") && IsBindingKey("ViewModel") && IsBindingKey("Converter") &&
        IsBindingKey("ConverterParameter") && IsBindingKey("Fallback"));
    CHECK(!IsBindingKey("binding") && !IsBindingKey("") && !IsBindingKey("Type") && !IsBindingKey("Modes"));

    CHECK(!ApplyBindingKey(spec, "Nope", Value_t("x"), error));
    CHECK(error.Message.find("unknown binding key") != std::string::npos);

    CHECK(!ApplyBindingKey(spec, "Binding", Value_t(3), error));
    CHECK(error.Message.find("must be a string") != std::string::npos);
    CHECK(!ApplyBindingKey(spec, "Binding", Value_t(), error));

    CHECK(!ApplyBindingKey(spec, "Binding", Value_t("A..B"), error));
    CHECK(error.Message.find("invalid path") != std::string::npos);
    CHECK(error.Position == 2);
    CHECK(!ApplyBindingKey(spec, "Binding", Value_t(" A"), error));
    CHECK(error.Position == 0);
    CHECK(spec.Path.IsEmpty()); // A failure leaves the spec alone.

    CHECK(!ApplyBindingKey(spec, "Mode", Value_t("twoway"), error));
    CHECK(!ApplyBindingKey(spec, "Mode", Value_t(true), error));
    CHECK(!ApplyBindingKey(spec, "Source", Value_t("root"), error));
    CHECK(!ApplyBindingKey(spec, "Source", Value_t("ViewModel"), error));
    CHECK(!ApplyBindingKey(spec, "Source", Value_t("ViewModel=a b"), error));
    CHECK(!ApplyBindingKey(spec, "ViewModel", Value_t(""), error));
    CHECK(!ApplyBindingKey(spec, "Converter", Value_t(""), error));
    CHECK(!ApplyBindingKey(spec, "Converter", Value_t(1), error));

    const TestList_t list;
    CHECK(!ApplyBindingKey(spec, "Fallback", Value_t::FromList(&list), error));
    CHECK(error.Message.find("must be a scalar") != std::string::npos);
    CHECK(!ApplyBindingKey(spec, "ConverterParameter", Value_t::FromList(&list), error));

    // The scalars are accepted, a null fallback clears it.
    CHECK(ApplyBindingKey(spec, "Fallback", Value_t(4), error));
    CHECK(spec.Fallback && *spec.Fallback == Value_t(4));
    CHECK(ApplyBindingKey(spec, "Fallback", Value_t(), error));
    CHECK(!spec.Fallback);
    CHECK(ApplyBindingKey(spec, "ConverterParameter", Value_t(1.5), error));
    CHECK(spec.ConverterParameter == Value_t(1.5));

    // Source and ViewModel replace each other.
    CHECK(ApplyBindingKey(spec, "ViewModel", Value_t("Main"), error));
    CHECK(spec.Source == BindingSource_e::ViewModel && spec.ViewModel == "Main");
    CHECK(ApplyBindingKey(spec, "Source", Value_t("Root"), error));
    CHECK(spec.Source == BindingSource_e::Root && spec.ViewModel.empty());
    CHECK(ApplyBindingKey(spec, "Source", Value_t("ViewModel=Other"), error));
    CHECK(spec.Source == BindingSource_e::ViewModel && spec.ViewModel == "Other");

    CHECK(ApplyBindingKey(spec, "Path", Value_t("A.B"), error));
    CHECK(spec.Path.Text() == "A.B");
}

void BothSyntaxesGiveTheSameBinding()
{
    Fixture_t fixture; // Creating a binding looks its converter up: UI queue.
    struct Pair_t
    {
        const char *Short;
        BindingSpec_t Object;
    };

    const Pair_t pairs[] = {
        {"{Binding Items[3].Title, Mode=TwoWay, Source=Root, Converter=ToString, ConverterParameter='{0} pts', Fallback='?'}",
         FromObject({{"Binding", "Items[3].Title"}, {"Mode", "TwoWay"}, {"Source", "Root"}, {"Converter", "ToString"}, {"ConverterParameter", "{0} pts"}, {"Fallback", "?"}})},
        {"{Binding X, ViewModel=Main, ConverterParameter=3, Converter=Equals, Fallback=false}",
         FromObject({{"Binding", "X"}, {"Source", "ViewModel=Main"}, {"ConverterParameter", Value_t(3)}, {"Converter", "Equals"}, {"Fallback", Value_t(false)}})},
        {"{Binding}", FromObject({})},
        {"{Binding Ratio, Fallback=1.5, Mode=OneTime}", FromObject({{"Binding", "Ratio"}, {"Fallback", Value_t(1.5)}, {"Mode", "OneTime"}})},
        {"{Binding Run, Source=Parent}", FromObject({{"Binding", "Run"}, {"Source", "Parent"}})},
    };

    for (const Pair_t &pair : pairs)
    {
        const BindingSpec_t parsed = FromShort(pair.Short);
        CHECK(parsed == pair.Object);

        // The same binding once created: same description.
        ConverterRegistry_t converters;
        const BindingCreateResult_t fromShort  = Binding_t::Create(parsed, &converters);
        const BindingCreateResult_t fromObject = Binding_t::Create(pair.Object, &converters);
        CHECK(fromShort.Ok && fromObject.Ok);
        if (fromShort.Ok && fromObject.Ok)
            CHECK(fromShort.Binding->Describe() == fromObject.Binding->Describe());
    }

    // An origin is not part of the binding.
    BindingSpec_t withOrigin = FromShort("{Binding X}");
    withOrigin.Origin        = "/Content/Text";
    CHECK(withOrigin == FromShort("{Binding X}"));

    // Different bindings differ.
    CHECK(FromShort("{Binding X}") != FromShort("{Binding Y}"));
    CHECK(FromShort("{Binding X}") != FromShort("{Binding X, Mode=TwoWay}"));
    CHECK(FromShort("{Binding X, Fallback=1}") != FromShort("{Binding X, Fallback=1.0}")); // No conversion between types.
    CHECK(FromShort("{Binding X, Source=Root}") != FromShort("{Binding X, ViewModel=Root}"));
}

void DescribeReadsBackToTheSameBinding()
{
    Fixture_t fixture;
    ConverterRegistry_t converters;
    const char *texts[] = {
        "{Binding}",
        "{Binding Title}",
        "{Binding Items[3].Title, Mode=TwoWay}",
        "{Binding Mode=OneTime}",
        "{Binding X, Source=Root}",
        "{Binding X, Source=Parent}",
        "{Binding X, ViewModel=Main}",
        "{Binding X, Converter=Format, ConverterParameter='it\\'s, a\\\\b {0}'}",
        "{Binding X, Converter=Equals, ConverterParameter=3}",
        "{Binding X, Converter=Equals, ConverterParameter=3.0}",
        "{Binding X, Converter=Equals, ConverterParameter=true}",
        "{Binding X, Converter=Equals, ConverterParameter='true'}",
        "{Binding X, Fallback='12'}",
        "{Binding X, Fallback=12}",
        "{Binding X, Fallback=-0.5}",
        "{Binding X, Fallback=''}",
    };

    for (const char *text : texts)
    {
        const BindingSpec_t spec            = FromShort(text);
        const BindingCreateResult_t created = Binding_t::Create(spec, &converters);
        CHECK(created.Ok);
        if (!created.Ok)
            continue;

        const std::string described    = created.Binding->Describe();
        const BindingTextResult_t back = ParseBindingString(described);
        if (!back.IsBinding() || back.Spec != spec)
        {
            std::fprintf(stderr, "  \"%s\" described as \"%s\" does not read back\n", text, described.c_str());
            ++g_Failures;
        }
    }

    CHECK(
        Binding_t::Create(FromShort("{Binding Items[3].Title, Mode=TwoWay, Source=Root, Converter=Not}"), &converters).Binding->Describe() ==
        "{Binding Items[3].Title, Mode=TwoWay, Source=Root, Converter=Not}");
    CHECK(Binding_t::Create(FromShort("{Binding}"), &converters).Binding->Describe() == "{Binding}");
}

// ===== Creation ====================================================================================================================

void CreateChecksTheSpec()
{
    Fixture_t fixture;
    ConverterRegistry_t converters;
    ConverterRegistry_t empty(false);
    CHECK(empty.Names().empty());

    // Unknown converter, with and without a registry.
    {
        const BindingCreateResult_t created = Binding_t::Create(FromShort("{Binding X, Converter=Nope}"), &converters);
        CHECK(!created.Ok && created.Binding == nullptr);
        CHECK(created.Error.Message.find("unknown converter \"Nope\"") != std::string::npos);
        CHECK(!Binding_t::Create(FromShort("{Binding X, Converter=Not}"), nullptr).Ok);
        CHECK(!Binding_t::Create(FromShort("{Binding X, Converter=Not}"), &empty).Ok);
    }

    // A TwoWay binding needs an inverse, and a path that can be written.
    CHECK(Binding_t::Create(FromShort("{Binding X, Mode=TwoWay, Converter=Not}"), &converters).Ok);
    CHECK(Binding_t::Create(FromShort("{Binding X, Mode=TwoWay, Converter=ToString}"), &converters).Ok);
    {
        const BindingCreateResult_t created = Binding_t::Create(FromShort("{Binding X, Mode=TwoWay, Converter=Format, ConverterParameter='{0}'}"), &converters);
        CHECK(!created.Ok);
        CHECK(created.Error.Message.find("no inverse") != std::string::npos);
    }
    CHECK(Binding_t::Create(FromShort("{Binding X, Mode=OneWay, Converter=Format, ConverterParameter='{0}'}"), &converters).Ok);
    CHECK(!Binding_t::Create(FromShort("{Binding Mode=TwoWay}"), &converters).Ok);
    CHECK(!Binding_t::Create(FromShort("{Binding Items[1], Mode=TwoWay}"), &converters).Ok);
    CHECK(Binding_t::Create(FromShort("{Binding Items.Count, Mode=OneWay}"), &converters).Ok);
    CHECK(Binding_t::Create(FromShort("{Binding Items[1].Title, Mode=TwoWay}"), &converters).Ok);

    // A parameter needs a converter.
    CHECK(!Binding_t::Create(FromShort("{Binding X, ConverterParameter=1}"), &converters).Ok);

    // A hand made spec is checked too.
    {
        BindingSpec_t spec;
        spec.Source = BindingSource_e::ViewModel;
        CHECK(!Binding_t::Create(spec, &converters).Ok);
        spec.ViewModel = "Main";
        CHECK(Binding_t::Create(spec, &converters).Ok);
        spec.Source = BindingSource_e::Root;
        CHECK(!Binding_t::Create(spec, &converters).Ok);
    }

    // The accessors.
    {
        const BindingCreateResult_t created = Binding_t::Create(FromShort("{Binding Items[3].Title, Mode=OneTime, Source=Root, Converter=Not}"), &converters);
        CHECK(created.Ok);
        CHECK(created.Binding->Mode() == BindingMode_e::OneTime);
        CHECK(created.Binding->Source() == BindingSource_e::Root);
        CHECK(created.Binding->Path().Text() == "Items[3].Title");
        CHECK(created.Binding->Converter() != nullptr && created.Binding->Converter()->Name() == "Not");
    }

    // The errors of Bound_t creation come with a message (and a position for the short form).
    {
        const BoundResult_t<bool> result = Bound_t<bool>::FromString("{Binding X, Mode=Never}", &converters);
        CHECK(!result.Ok);
        CHECK(result.Error.Position == std::string_view("{Binding X, Mode=Never}").find("Never"));
        CHECK(!Bound_t<bool>::FromString("{Binding X, Converter=Nope}", &converters).Ok);
        CHECK(!Bound_t<bool>::FromBinding(nullptr).Ok);
    }
}

void LiteralBound()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    const Bound_t<int> defaulted;
    CHECK(!defaulted.IsBound() && defaulted.Binding() == nullptr);
    CHECK(defaulted.Get(context) == 0);
    CHECK(defaulted.LastStatus() == BoundStatus_e::Literal);

    const Bound_t<std::string> text(std::string("hello"));
    CHECK(text.Get(context) == "hello");
    CHECK(text.Literal() == "hello");
    CHECK(text.Set(context, "x") == BoundSetStatus_e::NotBound);

    Bound_t<bool> visible = true; // Implicit.
    CHECK(visible.Get(context));

    // FromString: a literal is converted to T with the strict rules.
    CHECK(Make<int>("12").Get(context) == 12);
    CHECK(Make<int>("-12").Get(context) == -12);
    CHECK(Make<double>("2.5").Get(context) == 2.5);
    CHECK(Make<bool>("true").Get(context));
    CHECK(Make<bool>("0").Get(context) == false);
    CHECK(Make<std::string>("hello world").Get(context) == "hello world");
    CHECK(Make<std::string>("").Get(context).empty());
    CHECK(Make<std::string>("{{Binding X}").Get(context) == "{Binding X}");
    CHECK(Make<std::string>("{{Binding X}").LastStatus() == BoundStatus_e::Literal);
    CHECK(Make<Value_t>("abc").Get(context) == Value_t("abc"));
    {
        const BoundResult_t<int> bad = Bound_t<int>::FromString("abc", nullptr);
        CHECK(!bad.Ok);
        CHECK(bad.Error.Message.find("cannot be converted to Int") != std::string::npos);
    }
    CHECK(!Bound_t<bool>::FromString("maybe", nullptr).Ok);
    CHECK(!Bound_t<int>::FromString("2.5", nullptr).Ok);
    CHECK(!Bound_t<ImageRef_t>::FromString("abc", nullptr).Ok);

    // FromLiteral: a JSON boolean, integer or number.
    CHECK(Bound_t<double>::FromLiteral(Value_t(5)).Ok);
    CHECK(Bound_t<double>::FromLiteral(Value_t(5)).Bound.Literal() == 5.0);
    CHECK(Bound_t<int>::FromLiteral(Value_t(2.0)).Bound.Literal() == 2);
    CHECK(!Bound_t<int>::FromLiteral(Value_t(2.5)).Ok);
    CHECK(!Bound_t<bool>::FromLiteral(Value_t()).Ok);
    CHECK(Bound_t<Value_t>::FromLiteral(Value_t()).Ok);
    CHECK(Bound_t<std::string>::FromLiteral(Value_t("{Binding X}")).Bound.Literal() == "{Binding X}"); // Not analyzed.
    const TestList_t list;
    CHECK(!Bound_t<Value_t>::FromLiteral(Value_t::FromList(&list)).Ok);

    // A fallback that does not convert to the type is refused when the Bound_t is created.
    {
        const BoundResult_t<bool> result = Bound_t<bool>::FromString("{Binding X, Fallback=abc}", nullptr);
        CHECK(!result.Ok);
        CHECK(result.Error.Message.find("Fallback") != std::string::npos);
        CHECK(Bound_t<int>::FromString("{Binding X, Fallback='7'}", nullptr).Ok);
        CHECK(!Bound_t<int>::FromString("{Binding X, Fallback=2.5}", nullptr).Ok);
    }

    CHECK(fixture.Errors.empty());
}

// ===== Modes =======================================================================================================================

void OneWayReadsEveryTime()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    const Bound_t<int> count = Make<int>("{Binding Count}");
    CHECK(count.IsBound() && count.Binding() != nullptr);
    CHECK(count.Get(context) == 5);
    CHECK(count.LastStatus() == BoundStatus_e::Ok);
    model.Count = 8;
    CHECK(count.Get(context) == 8);

    // Writing to a OneWay binding does nothing, and is not an error.
    CHECK(count.Set(context, 20) == BoundSetStatus_e::NotTwoWay);
    CHECK(model.Count == 8);
    CHECK(count.Get(context) == 8);

    // OneWay is the default mode, and can be written out.
    CHECK(Make<int>("{Binding Count, Mode=OneWay}").Set(context, 20) == BoundSetStatus_e::NotTwoWay);

    // Every type.
    CHECK(Make<std::string>("{Binding Title}").Get(context) == "hello");
    CHECK(Make<double>("{Binding Ratio}").Get(context) == 2.5);
    CHECK(Make<bool>("{Binding Enabled}").Get(context));
    CHECK(Make<float>("{Binding Ratio}").Get(context) == 2.5f);
    CHECK(Make<int64_t>("{Binding Count}").Get(context) == 8);
    CHECK(Make<uint8_t>("{Binding Count}").Get(context) == 8);
    model.Icon.Texture = ImTextureID(7);
    model.Icon.Width   = 16;
    CHECK(Make<ImageRef_t>("{Binding Icon}").Get(context) == model.Icon);
    CHECK(Make<Value_t>("{Binding Title}").Get(context) == Value_t("hello"));

    // The value is converted with the strict rules of Value_t.
    CHECK(Make<std::string>("{Binding Count}").Get(context) == "8");
    CHECK(Make<double>("{Binding Count}").Get(context) == 8.0);
    CHECK(Make<bool>("{Binding Count}").Get(context));

    // A path.
    CHECK(Make<std::string>("{Binding Profile.Name}").Get(context) == "Bob");
    CHECK(Make<int>("{Binding Items.Count}").Get(context) == 0);
    model.Items.push_back(Item_t{1, "first", 10});
    CHECK(Make<int>("{Binding Items.Count}").Get(context) == 1);
    CHECK(Make<std::string>("{Binding Items[0].Title}").Get(context) == "first");

    // The context itself: an empty path.
    const BindingContext_t scalar = BindingContext_t(Value_t(41));
    CHECK(Make<int>("{Binding}").Get(scalar) == 41);
    CHECK(Make<int>("{Binding .}").Get(scalar) == 41);

    // A command is read as a value.
    {
        const Bound_t<Value_t> run = Make<Value_t>("{Binding Run}");
        const Value_t command      = run.Get(context);
        CHECK(command.Type() == ValueType_e::Command);
        CHECK(command.AsCommand() != nullptr && command.AsCommand()->Execute(Value_t(3)) == Status_e::Ok);
        CHECK(model.Runs == 1 && model.LastParameter == Value_t(3));
    }
    // A list, as the value of an ItemsControl.
    CHECK(Make<Value_t>("{Binding Items}").Get(context).Type() == ValueType_e::List);

    CHECK(fixture.Errors.empty());
}

void TwoWayWritesBack()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    const Bound_t<int> count = Make<int>("{Binding Count, Mode=TwoWay}");
    CHECK(count.Get(context) == 5);
    CHECK(count.Set(context, 12) == BoundSetStatus_e::Ok);
    CHECK(model.Count == 12);
    CHECK(count.Get(context) == 12);

    // The value written is converted to the type of the property.
    const Bound_t<std::string> asText = Make<std::string>("{Binding Count, Mode=TwoWay}");
    CHECK(asText.Set(context, "30") == BoundSetStatus_e::Ok);
    CHECK(model.Count == 30);
    CHECK(asText.Get(context) == "30");

    // Through a path, and into a string and a bool.
    CHECK(Make<std::string>("{Binding Profile.Name, Mode=TwoWay}").Set(context, "Alice") == BoundSetStatus_e::Ok);
    CHECK(model.Profile.Name == "Alice");
    CHECK(Make<bool>("{Binding Profile.Online, Mode=TwoWay}").Set(context, false) == BoundSetStatus_e::Ok);
    CHECK(!model.Profile.Online);
    model.Items.push_back(Item_t{1, "first", 10});
    CHECK(Make<int>("{Binding Items[0].Score, Mode=TwoWay}").Set(context, 99) == BoundSetStatus_e::Ok);
    CHECK(model.Items[0].Score == 99);

    CHECK(fixture.Errors.empty());

    // A value that the property refuses is a failure, reported once, and the property is left alone.
    CHECK(asText.Set(context, "abc") == BoundSetStatus_e::Failed);
    CHECK(model.Count == 30);
    CHECK(fixture.Errors.size() == 1);
    CHECK(fixture.Count("TypeMismatch") == 1);
    CHECK(asText.Set(context, "abc") == BoundSetStatus_e::Failed);
    CHECK(asText.Set(context, "def") == BoundSetStatus_e::Failed);
    CHECK(fixture.Errors.size() == 1);

    // A good write recovers the binding: the next failure is reported again.
    CHECK(asText.Set(context, "31") == BoundSetStatus_e::Ok);
    CHECK(asText.Set(context, "abc") == BoundSetStatus_e::Failed);
    CHECK(fixture.Errors.size() == 2);
}

void TwoWayToAReadOnlyPropertyIsReportedOnce()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    const Bound_t<int> computed = Make<int>("{Binding Computed, Mode=TwoWay}");
    CHECK(computed.Get(context) == 10); // Reading works.
    CHECK(computed.Set(context, 3) == BoundSetStatus_e::Failed);
    CHECK(computed.Set(context, 4) == BoundSetStatus_e::Failed);
    CHECK(computed.Set(context, 5) == BoundSetStatus_e::Failed);
    CHECK(fixture.Errors.size() == 1);
    CHECK(fixture.Count("ReadOnly") == 1);
    CHECK(fixture.Count("Computed") == 1);
    CHECK(model.Count == 5);

    // A property that is read only because it points to a constant, a list, an unknown member, the context itself.
    CHECK(Make<int>("{Binding Fixed, Mode=TwoWay}").Set(context, 1) == BoundSetStatus_e::Failed);
    CHECK(fixture.Count("ReadOnly") == 2);
    CHECK(Make<Value_t>("{Binding Items, Mode=TwoWay}").Set(context, Value_t(1)) == BoundSetStatus_e::Failed);
    CHECK(Make<int>("{Binding Nope, Mode=TwoWay}").Set(context, 1) == BoundSetStatus_e::Failed);
    CHECK(fixture.Count("unknown member") == 1);
    CHECK(Make<int>("{Binding Items.Count, Mode=TwoWay}").Set(context, 1) == BoundSetStatus_e::Failed); // Not the member of a ViewModel.
    CHECK(Make<int>("{Binding Profile.Nope.Deeper, Mode=TwoWay}").Set(context, 1) == BoundSetStatus_e::Failed);

    // Two bindings to the same read-only property report separately (one report per binding).
    const Bound_t<int> other = Make<int>("{Binding Computed, Mode=TwoWay}");
    const size_t before      = fixture.Errors.size();
    CHECK(other.Set(context, 3) == BoundSetStatus_e::Failed);
    CHECK(fixture.Errors.size() == before + 1);
}

void TwoWayThroughANullViewModelIsUnset()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    const Bound_t<std::string> title = Make<std::string>("{Binding Selected.Title, Mode=TwoWay, Fallback='none'}");
    CHECK(title.Get(context) == "none");
    CHECK(title.LastStatus() == BoundStatus_e::Unset);
    CHECK(title.Set(context, "x") == BoundSetStatus_e::Unset);
    CHECK(fixture.Errors.empty());

    Item_t item{1, "selected", 0};
    ItemViewModel_t selected(item);
    model.Selected = &selected;
    CHECK(title.Get(context) == "selected");
    CHECK(title.Set(context, "changed") == BoundSetStatus_e::Ok);
    CHECK(item.Title == "changed");
    CHECK(fixture.Errors.empty());
}

void OneTimeReadsUntilItSucceedsThenKeepsTheValue()
{
    Fixture_t fixture;
    Model_t model;
    ViewModelRegistry_t registry;
    const BindingContext_t context = ContextOf(model, &registry);

    // Read once: the later changes are not seen.
    {
        const Bound_t<int> count = Make<int>("{Binding Count, Mode=OneTime}");
        CHECK(count.Get(context) == 5);
        CHECK(count.LastStatus() == BoundStatus_e::Ok);
        model.Count = 99;
        CHECK(count.Get(context) == 5);
        CHECK(count.Get(context) == 5);
        CHECK(count.Set(context, 1) == BoundSetStatus_e::NotTwoWay);

        // A copy keeps what was read.
        const Bound_t<int> copy = count;
        model.Count             = 100;
        CHECK(copy.Get(context) == 5);

        // A new Bound_t from the same binding reads again.
        const BoundResult_t<int> again = Bound_t<int>::FromBinding(Binding_t::Create(count.Binding()->Spec(), nullptr).Binding);
        CHECK(again.Ok && again.Bound.Get(context) == 100);
    }

    // While the source cannot be read it behaves like OneWay (fallback, one report) and retries until it can.
    {
        const Bound_t<std::string> late = Make<std::string>("{Binding Title, ViewModel=Late, Mode=OneTime, Fallback='waiting'}");
        CHECK(late.Get(context) == "waiting");
        CHECK(late.LastStatus() == BoundStatus_e::Failed);
        CHECK(late.Get(context) == "waiting");
        CHECK(fixture.Errors.size() == 1);

        auto lateModel   = std::make_shared<Model_t>();
        lateModel->Title = "first value";
        CHECK(registry.Register("Late", lateModel));
        CHECK(late.Get(context) == "first value");
        CHECK(late.LastStatus() == BoundStatus_e::Ok);
        lateModel->Title = "second value";
        CHECK(late.Get(context) == "first value");

        // Even when the ViewModel is gone.
        lateModel.reset();
        CHECK(late.Get(context) == "first value");
        CHECK(fixture.Errors.size() == 1);
    }

    // A borrowed value (a ViewModel, a list, a command) cannot be kept: it is read again.
    {
        Item_t first{1, "A", 0};
        Item_t second{2, "B", 0};
        ItemViewModel_t firstViewModel(first);
        ItemViewModel_t secondViewModel(second);

        const Bound_t<Value_t> selected = Make<Value_t>("{Binding Selected, Mode=OneTime}");
        model.Selected                  = &firstViewModel;
        CHECK(selected.Get(context).AsViewModel() == &firstViewModel);
        model.Selected = &secondViewModel;
        CHECK(selected.Get(context).AsViewModel() == &secondViewModel);

        // A scalar read through a Bound_t<Value_t> is kept.
        const Bound_t<Value_t> title = Make<Value_t>("{Binding Title, Mode=OneTime}");
        CHECK(title.Get(context) == Value_t("hello"));
        model.Title = "changed";
        CHECK(title.Get(context) == Value_t("hello"));
    }

    // The converter's result is what is kept.
    {
        model.Count = 3;
        ConverterRegistry_t converters;
        const Bound_t<std::string> text = Make<std::string>("{Binding Count, Mode=OneTime, Converter=Format, ConverterParameter='{0} items'}", &converters);
        CHECK(text.Get(context) == "3 items");
        model.Count = 4;
        CHECK(text.Get(context) == "3 items");
    }
}

// ===== Sources =====================================================================================================================

void SourcesSelfParentRootAndViewModel()
{
    Fixture_t fixture;
    Model_t model;
    model.Title = "root title";
    ViewModelRegistry_t registry;
    auto named   = std::make_shared<Model_t>();
    named->Title = "named title";
    CHECK(registry.Register("Named", named));

    // The view's context: Self and Root are the model, Parent does not exist.
    const BindingContext_t viewContext = ContextOf(model, &registry);
    CHECK(Make<std::string>("{Binding Title}").Get(viewContext) == "root title");
    CHECK(Make<std::string>("{Binding Title, Source=Self}").Get(viewContext) == "root title");
    CHECK(Make<std::string>("{Binding Title, Source=Root}").Get(viewContext) == "root title");
    CHECK(Make<std::string>("{Binding Title, Source=ViewModel=Named}").Get(viewContext) == "named title");
    CHECK(Make<std::string>("{Binding Title, ViewModel=Named}").Get(viewContext) == "named title");
    CHECK(fixture.Errors.empty());

    // A child that replaces the data context: Self is the child, Parent is the Self it replaced, Root and the registry are kept.
    const BindingContext_t profileContext = viewContext.WithSelf(Value_t::FromViewModel(&model.Profile));
    CHECK(Make<std::string>("{Binding Name}").Get(profileContext) == "Bob");
    CHECK(Make<std::string>("{Binding Name, Source=Self}").Get(profileContext) == "Bob");
    CHECK(Make<std::string>("{Binding Title, Source=Parent}").Get(profileContext) == "root title");
    CHECK(Make<std::string>("{Binding Title, Source=Root}").Get(profileContext) == "root title");
    CHECK(Make<std::string>("{Binding Title, ViewModel=Named}").Get(profileContext) == "named title");

    // A template instance: Self is the item, Parent the context of the list, Root the view's.
    model.Items.push_back(Item_t{7, "seven", 70});
    const Value_t items = Make<Value_t>("{Binding Items}").Get(viewContext);
    CHECK(items.Type() == ValueType_e::List);
    const IList_t *list = items.AsList();
    CHECK(list != nullptr && list->Count() == 1);
    const BindingContext_t itemContext = viewContext.WithSelf(list->At(0));
    CHECK(Make<std::string>("{Binding Title}").Get(itemContext) == "seven");
    CHECK(Make<int>("{Binding Count, Source=Parent}").Get(itemContext) == 5);
    CHECK(Make<int>("{Binding Count, Source=Root}").Get(itemContext) == 5);

    // Parent is one level: the Parent of a child of a child is the child, not the model.
    const BindingContext_t deeper = profileContext.WithSelf(list->At(0));
    CHECK(Make<std::string>("{Binding Name, Source=Parent}").Get(deeper) == "Bob");
    CHECK(Make<std::string>("{Binding Title, Source=Root}").Get(deeper) == "root title");
    CHECK(Make<std::string>("{Binding Title}").Get(deeper) == "seven");

    // A control that does not replace the context inherits it as it is: same Self, same Parent.
    const BindingContext_t inherited = itemContext;
    CHECK(Make<int>("{Binding Count, Source=Parent}").Get(inherited) == 5);

    // The commands are read from the source too: `{Binding Run, Source=Root}` in a template reaches the ViewModel's command.
    {
        const Value_t command = Make<Value_t>("{Binding Run, Source=Root}").Get(itemContext);
        CHECK(command.Type() == ValueType_e::Command);
    }

    // Writing from each source.
    CHECK(Make<int>("{Binding Count, Mode=TwoWay, Source=Root}").Set(itemContext, 51) == BoundSetStatus_e::Ok);
    CHECK(model.Count == 51);
    CHECK(Make<int>("{Binding Count, Mode=TwoWay, Source=Parent}").Set(itemContext, 52) == BoundSetStatus_e::Ok);
    CHECK(model.Count == 52);
    CHECK(Make<int>("{Binding Count, Mode=TwoWay, ViewModel=Named}").Set(itemContext, 53) == BoundSetStatus_e::Ok);
    CHECK(named->Count == 53);
    CHECK(Make<int>("{Binding Score, Mode=TwoWay}").Set(itemContext, 71) == BoundSetStatus_e::Ok);
    CHECK(model.Items[0].Score == 71);

    CHECK(fixture.Errors.empty());
}

void ASourceThatDoesNotExistIsReportedOnce()
{
    Fixture_t fixture;
    Model_t model;
    ViewModelRegistry_t registry;

    // Parent at the top of the view.
    {
        const BindingContext_t context = ContextOf(model, &registry);
        const Bound_t<int> count       = Make<int>("{Binding Count, Source=Parent, Fallback=-1}");
        CHECK(count.Get(context) == -1);
        CHECK(count.LastStatus() == BoundStatus_e::Failed);
        CHECK(count.Get(context) == -1);
        CHECK(count.Get(context) == -1);
        CHECK(fixture.Errors.size() == 1);
        CHECK(fixture.Count("no parent data context") == 1);
        CHECK(fixture.Count("Source=Parent") >= 1);

        CHECK(Make<int>("{Binding Count, Source=Parent, Mode=TwoWay}").Set(context, 3) == BoundSetStatus_e::Failed);
        CHECK(fixture.Count("cannot write") == 1);
    }
    fixture.Errors.clear();

    // Root without a root.
    {
        BindingContext_t context;
        context.Self             = Value_t::FromViewModel(&model);
        const Bound_t<int> count = Make<int>("{Binding Count, Source=Root}");
        CHECK(count.Get(context) == 0);
        CHECK(count.Get(context) == 0);
        CHECK(fixture.Errors.size() == 1);
        CHECK(fixture.Count("no root data context") == 1);
    }
    fixture.Errors.clear();

    // A ViewModel that is not registered, and no registry at all.
    {
        const BindingContext_t context = ContextOf(model, &registry);
        const Bound_t<int> count       = Make<int>("{Binding Count, ViewModel=Missing, Fallback=-2}");
        CHECK(count.Get(context) == -2);
        CHECK(count.Get(context) == -2);
        CHECK(fixture.Errors.size() == 1);
        CHECK(fixture.Count("\"Missing\" is not registered") == 1);

        const BindingContext_t noRegistry = ContextOf(model);
        const Bound_t<int> other          = Make<int>("{Binding Count, ViewModel=Missing}");
        CHECK(other.Get(noRegistry) == 0);
        CHECK(other.Get(noRegistry) == 0);
        CHECK(fixture.Errors.size() == 2);
        CHECK(fixture.Count("no ViewModel registry") == 1);
    }
    fixture.Errors.clear();

    // A null Self is not an error (nothing selected): nothing to read.
    {
        const BindingContext_t context = BindingContext_t(Value_t::FromViewModel(&model)).WithSelf(Value_t());
        const Bound_t<int> count       = Make<int>("{Binding Count, Fallback=-3}");
        CHECK(count.Get(context) == -3);
        CHECK(count.LastStatus() == BoundStatus_e::Unset);
        CHECK(Make<int>("{Binding Count, Source=Parent}").Get(context) == 5);
        CHECK(fixture.Errors.empty());
    }
}

void ADestroyedViewModelIsSeenAsAbsent()
{
    Fixture_t fixture;
    Model_t model;
    ViewModelRegistry_t registry;
    const BindingContext_t context = ContextOf(model, &registry);

    auto named   = std::make_shared<Model_t>();
    named->Title = "alive";
    CHECK(registry.Register("Named", named));

    const Bound_t<std::string> title = Make<std::string>("{Binding Title, ViewModel=Named, Fallback='gone'}");
    const Bound_t<std::string> write = Make<std::string>("{Binding Title, ViewModel=Named, Mode=TwoWay}");
    CHECK(title.Get(context) == "alive");
    CHECK(write.Set(context, "written") == BoundSetStatus_e::Ok);
    CHECK(named->Title == "written");

    // The binding does not keep the ViewModel alive.
    std::weak_ptr<ViewModel_t> weak = named;
    named.reset();
    CHECK(weak.expired());

    CHECK(title.Get(context) == "gone");
    CHECK(title.LastStatus() == BoundStatus_e::Failed);
    CHECK(title.Get(context) == "gone");
    CHECK(fixture.Errors.size() == 1);
    CHECK(fixture.Count("destroyed") == 1);
    CHECK(write.Set(context, "x") == BoundSetStatus_e::Failed);
    CHECK(write.Set(context, "y") == BoundSetStatus_e::Failed);
    CHECK(fixture.Errors.size() == 2);

    // A new ViewModel under the same name is found; the binding recovers; if it is destroyed again, it is reported again.
    auto replacement   = std::make_shared<Model_t>();
    replacement->Title = "replacement";
    CHECK(registry.Register("Named", replacement));
    CHECK(title.Get(context) == "replacement");
    CHECK(title.LastStatus() == BoundStatus_e::Ok);
    replacement.reset();
    CHECK(title.Get(context) == "gone");
    CHECK(fixture.Errors.size() == 3);

    // The registry's shared_ptr is not kept past the call: the ViewModel dies as soon as its owner lets go.
    auto third   = std::make_shared<Model_t>();
    third->Title = "third";
    CHECK(registry.Register("Named", third));
    CHECK(title.Get(context) == "third");
    std::weak_ptr<ViewModel_t> weakThird = third;
    third.reset();
    CHECK(weakThird.expired());
}

// ===== Fallback and reporting once ===================================================================================================

void AMissingPathGivesTheFallbackAndIsReportedOnce()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    const Bound_t<int> withFallback = Make<int>("{Binding Nope, Fallback=7}");
    CHECK(withFallback.Get(context) == 7);
    CHECK(withFallback.LastStatus() == BoundStatus_e::Failed);
    CHECK(withFallback.Get(context) == 7);
    CHECK(withFallback.Get(context) == 7);
    CHECK(fixture.Errors.size() == 1);
    CHECK(fixture.Count("unknown member") == 1);
    CHECK(fixture.Count("{Binding Nope, Fallback=7}") == 1);

    const Bound_t<int> withoutFallback = Make<int>("{Binding Nope}");
    CHECK(withoutFallback.Get(context) == 0);
    CHECK(withoutFallback.Get(context) == 0);
    CHECK(fixture.Errors.size() == 2);

    // The default value of each type.
    CHECK(Make<std::string>("{Binding Nope}").Get(context).empty());
    CHECK(Make<bool>("{Binding Nope}").Get(context) == false);
    CHECK(Make<double>("{Binding Nope}").Get(context) == 0.0);
    CHECK(Make<ImageRef_t>("{Binding Nope}").Get(context) == ImageRef_t());
    CHECK(Make<Value_t>("{Binding Nope}").Get(context).IsNull());

    // The fallback is typed by the Bound_t: '7' (a string) reads as an Int, true as a Bool, 'x' as a String.
    CHECK(Make<int>("{Binding Nope, Fallback='7'}").Get(context) == 7);
    CHECK(Make<bool>("{Binding Nope, Fallback=true}").Get(context));
    CHECK(Make<std::string>("{Binding Nope, Fallback=12}").Get(context) == "12");
    CHECK(Make<Value_t>("{Binding Nope, Fallback=12}").Get(context) == Value_t(12));
}

void TheOriginAndTheBindingAreInTheMessage()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    BindingSpec_t spec = FromShort("{Binding Items[2].Title, Fallback='?'}");
    spec.Origin        = "/Content/Children/2/Text";

    const BoundResult_t<std::string> result = Bound_t<std::string>::FromSpec(spec, nullptr);
    CHECK(result.Ok);
    CHECK(result.Bound.Get(context) == "?");
    CHECK(fixture.Errors.size() == 1);
    if (fixture.Errors.size() == 1)
    {
        const std::string &message = fixture.Errors[0];
        CHECK(message.rfind("/Content/Children/2/Text: ", 0) == 0);
        CHECK(message.find("{Binding Items[2].Title, Fallback='?'}") != std::string::npos);
        CHECK(message.find("index out of range") != std::string::npos);
        CHECK(message.find("[2]") != std::string::npos);
    }
}

void AnErrorIsReportedAgainWhenItChangesOrAfterARecovery()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    // Index out of range, then fine, then out of range again: reported at each failure that follows a success.
    const Bound_t<std::string> title = Make<std::string>("{Binding Items[1].Title, Fallback='-'}");
    model.Items.push_back(Item_t{1, "a", 0});
    CHECK(title.Get(context) == "-");
    CHECK(title.Get(context) == "-");
    CHECK(fixture.Errors.size() == 1);
    model.Items.push_back(Item_t{2, "b", 0});
    CHECK(title.Get(context) == "b");
    CHECK(title.LastStatus() == BoundStatus_e::Ok);
    CHECK(fixture.Errors.size() == 1);
    model.Items.pop_back();
    CHECK(title.Get(context) == "-");
    CHECK(title.Get(context) == "-");
    CHECK(fixture.Errors.size() == 2);

    // A different error, with no recovery between: reported each time it changes, not when it stays.
    fixture.Errors.clear();
    const Bound_t<int> deep = Make<int>("{Binding Dynamic.Level}");
    model.Dynamic           = Value_t(3); // NotAnObject.
    CHECK(deep.Get(context) == 0);
    CHECK(deep.Get(context) == 0);
    CHECK(fixture.Errors.size() == 1);
    CHECK(fixture.Count("not an object") == 1);
    model.Dynamic = Value_t::FromViewModel(&model.Profile); // `Level` is a member of the profile: fine.
    CHECK(deep.Get(context) == 3);
    CHECK(fixture.Errors.size() == 1);
    model.Dynamic = Value_t::FromViewModel(&model); // `Level` is not a member of the model: UnknownMember.
    CHECK(deep.Get(context) == 0);
    CHECK(deep.Get(context) == 0);
    CHECK(fixture.Errors.size() == 2);
    CHECK(fixture.Count("unknown member") == 1);
    model.Dynamic = Value_t(1); // NotAnObject again, after another error (and no success between): a change, so reported.
    CHECK(deep.Get(context) == 0);
    CHECK(fixture.Errors.size() == 3);

    // Same kind of error at another segment is another error.
    fixture.Errors.clear();
    const Bound_t<int> segment = Make<int>("{Binding Profile.Level.Deeper}");
    CHECK(segment.Get(context) == 0);
    CHECK(fixture.Errors.size() == 1);
}

void NothingToReadIsNotAnError()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    // A null ViewModel in the middle of the path.
    const Bound_t<std::string> title = Make<std::string>("{Binding Selected.Title, Fallback='nothing selected'}");
    CHECK(title.Get(context) == "nothing selected");
    CHECK(title.LastStatus() == BoundStatus_e::Unset);
    CHECK(Make<std::string>("{Binding Selected.Title}").Get(context).empty());

    // A null value at the end.
    model.Dynamic = Value_t();
    CHECK(Make<int>("{Binding Dynamic, Fallback=9}").Get(context) == 9);
    CHECK(Make<int>("{Binding Dynamic, Fallback=9}").Get(context) == 9);
    CHECK(Make<Value_t>("{Binding Dynamic}").Get(context).IsNull());
    {
        const Bound_t<Value_t> dynamic = Make<Value_t>("{Binding Dynamic}");
        dynamic.Get(context);
        CHECK(dynamic.LastStatus() == BoundStatus_e::Unset);
    }
    // The selection changes: the binding follows.
    Item_t item{1, "chosen", 0};
    ItemViewModel_t selected(item);
    model.Selected = &selected;
    CHECK(title.Get(context) == "chosen");
    CHECK(title.LastStatus() == BoundStatus_e::Ok);
    model.Selected = nullptr;
    CHECK(title.Get(context) == "nothing selected");

    CHECK(fixture.Errors.empty());
}

void AValueOfAnotherTypeIsReportedOnce()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    // "hello" is not a bool.
    const Bound_t<bool> flag = Make<bool>("{Binding Title, Fallback=true}");
    CHECK(flag.Get(context) == true);
    CHECK(flag.LastStatus() == BoundStatus_e::Failed);
    CHECK(flag.Get(context) == true);
    CHECK(fixture.Errors.size() == 1);
    CHECK(fixture.Count("cannot be converted to Bool") == 1);
    CHECK(fixture.Count("String") == 1);

    // Strict conversions: 2.0 is an Int, 2.5 is not; "12" is an Int, a list is not a string.
    const Bound_t<int> ratio = Make<int>("{Binding Ratio, Fallback=-1}");
    model.Ratio              = 2.0;
    CHECK(ratio.Get(context) == 2);
    model.Ratio = 2.5;
    CHECK(ratio.Get(context) == -1);
    CHECK(ratio.Get(context) == -1);
    CHECK(fixture.Errors.size() == 2);
    model.Title = "12";
    CHECK(Make<int>("{Binding Title}").Get(context) == 12);
    CHECK(Make<std::string>("{Binding Items}").Get(context).empty());
    CHECK(fixture.Count("List") == 1);

    // A bound `Image` reads an image and nothing else.
    CHECK(Make<ImageRef_t>("{Binding Title}").Get(context) == ImageRef_t());
    CHECK(fixture.Count("cannot be converted to Image") == 1);
}

void AGetterThatThrowsIsReportedOnceByTheViewModelAndOnceByTheBinding()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    const Bound_t<int> throws = Make<int>("{Binding Throws, Fallback=4}");
    CHECK(throws.Get(context) == 4);
    CHECK(throws.Get(context) == 4);
    CHECK(throws.Get(context) == 4);
    CHECK(throws.LastStatus() == BoundStatus_e::Failed);

    // The ViewModel reports the exception of its getter once (until it succeeds again); the binding reports once too: no report at the frame rate.
    CHECK(fixture.Count("getter failure") == 1);
    CHECK(fixture.Count("{Binding Throws, Fallback=4}") == 1);
}

void AFailingBindingKeepsGoingAfterItsSourceIsFixed()
{
    Fixture_t fixture;
    Model_t model;
    ViewModelRegistry_t registry;
    const BindingContext_t context = ContextOf(model, &registry);

    const Bound_t<std::string> title = Make<std::string>("{Binding Title, ViewModel=Later, Fallback='...'}");
    CHECK(title.Get(context) == "...");
    auto later   = std::make_shared<Model_t>();
    later->Title = "ready";
    CHECK(registry.Register("Later", later));
    CHECK(title.Get(context) == "ready");
    CHECK(fixture.Errors.size() == 1);
}

void CopiesAreIndependent()
{
    Fixture_t fixture;
    Model_t model;
    const BindingContext_t context = ContextOf(model);

    // The same Binding_t used by two Bound_t (the instances of a template): each reports.
    const BindingCreateResult_t created = Binding_t::Create(FromShort("{Binding Nope}"), nullptr);
    CHECK(created.Ok);
    const BoundResult_t<int> first  = Bound_t<int>::FromBinding(created.Binding);
    const BoundResult_t<int> second = Bound_t<int>::FromBinding(created.Binding);
    CHECK(first.Ok && second.Ok);
    first.Bound.Get(context);
    first.Bound.Get(context);
    CHECK(fixture.Errors.size() == 1);
    second.Bound.Get(context);
    CHECK(fixture.Errors.size() == 2);
    CHECK(first.Bound.Binding() == second.Bound.Binding());

    // A copy carries what was reported: it does not report the same error again.
    Bound_t<int> copy = first.Bound;
    copy.Get(context);
    CHECK(fixture.Errors.size() == 2);

    // And is independent afterwards.
    const Bound_t<std::string> title = Make<std::string>("{Binding Title}");
    Bound_t<std::string> other       = title;
    model.Title                      = "changed";
    CHECK(title.Get(context) == "changed" && other.Get(context) == "changed");
    other = Bound_t<std::string>(std::string("literal"));
    CHECK(!other.IsBound() && title.IsBound());
}

// ===== Converters ==================================================================================================================

Value_t Convert(const ConverterRegistry_t &registry, std::string_view name, const Value_t &value, const Value_t &parameter = {})
{
    const std::shared_ptr<const Converter_t> converter = registry.Find(name);
    CHECK(converter != nullptr);
    if (converter == nullptr)
        return Value_t();

    const ConversionResult_t result = converter->Convert(value, parameter);
    return result.Ok() ? result.Value : Value_t("<rejected>");
}

void TheRegistryOfConverters()
{
    Fixture_t fixture;
    ConverterRegistry_t registry;

    const std::vector<std::string> names    = registry.Names();
    const std::vector<std::string> expected = {"Not", "ToString", "Format", "IsEmpty", "IsNotEmpty", "Equals"};
    CHECK(names == expected);

    CHECK(registry.Find("Not") != nullptr && registry.Find("Not")->Name() == "Not");
    CHECK(registry.Find("Nope") == nullptr);
    CHECK(registry.Find("Not")->HasConvertBack() && registry.Find("ToString")->HasConvertBack());
    CHECK(!registry.Find("Format")->HasConvertBack() && !registry.Find("Equals")->HasConvertBack());

    // Registration: valid identifiers, unique names, a function.
    const Converter_t::Function_t identity = [](const Value_t &value, const Value_t &) -> std::optional<Value_t> { return value; };
    CHECK(registry.Register("Identity", identity));
    CHECK(!registry.Register("Identity", identity));
    CHECK(!registry.Register("Not", identity)); // A built-in too.
    CHECK(!registry.Register("", identity));
    CHECK(!registry.Register("1x", identity));
    CHECK(!registry.Register("a b", identity));
    CHECK(!registry.Register("Empty", Converter_t::Function_t()));
    CHECK(registry.Names().size() == 7);

    // Replacing: unregister first.
    CHECK(!registry.Unregister("Nope"));
    CHECK(registry.Unregister("Not"));
    CHECK(registry.Find("Not") == nullptr);
    CHECK(registry.Register("Not", identity));
    CHECK(Convert(registry, "Not", Value_t(true)) == Value_t(true));

    // Without the built-ins.
    ConverterRegistry_t bare(false);
    CHECK(bare.Names().empty());
    CHECK(bare.Find("Not") == nullptr);

    // Converter_t: never throws; a missing inverse is a rejection.
    const Converter_t forward("Forward", identity);
    CHECK(forward.Name() == "Forward" && !forward.HasConvertBack());
    CHECK(forward.Convert(Value_t(1), Value_t()).Ok());
    CHECK(forward.ConvertBack(Value_t(1), Value_t()).Status == ConversionStatus_e::Rejected);
    const Converter_t throwing("Throws", [](const Value_t &, const Value_t &) -> std::optional<Value_t> { throw std::runtime_error("boom"); });
    const ConversionResult_t threw = throwing.Convert(Value_t(1), Value_t());
    CHECK(threw.Status == ConversionStatus_e::Threw && threw.Error == "boom" && threw.Value.IsNull() && !threw.Ok());
    const Converter_t throwsInt("ThrowsInt", [](const Value_t &, const Value_t &) -> std::optional<Value_t> { throw 42; });
    CHECK(throwsInt.Convert(Value_t(1), Value_t()).Status == ConversionStatus_e::Threw);
    CHECK(std::string(ToString(ConversionStatus_e::Threw)) == "Threw");

    CHECK(fixture.Errors.empty());
}

void TheBuiltInConverters()
{
    Fixture_t fixture;
    ConverterRegistry_t registry;
    const Value_t rejected("<rejected>");
    const TestList_t emptyList;

    // Not.
    CHECK(Convert(registry, "Not", Value_t(true)) == Value_t(false));
    CHECK(Convert(registry, "Not", Value_t(false)) == Value_t(true));
    CHECK(Convert(registry, "Not", Value_t(0)) == Value_t(true));
    CHECK(Convert(registry, "Not", Value_t("true")) == Value_t(false));
    CHECK(Convert(registry, "Not", Value_t("maybe")) == rejected);
    CHECK(Convert(registry, "Not", Value_t::FromList(&emptyList)) == rejected);
    CHECK(registry.Find("Not")->ConvertBack(Value_t(true), Value_t()).Value == Value_t(false));

    // ToString.
    CHECK(Convert(registry, "ToString", Value_t(12)) == Value_t("12"));
    CHECK(Convert(registry, "ToString", Value_t(2.5)) == Value_t("2.5"));
    CHECK(Convert(registry, "ToString", Value_t(3.0)) == Value_t("3"));
    CHECK(Convert(registry, "ToString", Value_t(true)) == Value_t("true"));
    CHECK(Convert(registry, "ToString", Value_t("abc")) == Value_t("abc"));
    CHECK(Convert(registry, "ToString", Value_t(ImageRef_t())) == rejected);
    CHECK(Convert(registry, "ToString", Value_t::FromList(&emptyList)) == rejected);
    CHECK(registry.Find("ToString")->ConvertBack(Value_t("12"), Value_t()).Value == Value_t("12"));

    // Format: `{0}`, `{0:Fn}`, escaped braces.
    const Value_t items("{0} items");
    CHECK(Convert(registry, "Format", Value_t(3), items) == Value_t("3 items"));
    CHECK(Convert(registry, "Format", Value_t("a"), items) == Value_t("a items"));
    CHECK(Convert(registry, "Format", Value_t(true), items) == Value_t("true items"));
    CHECK(Convert(registry, "Format", Value_t(2.5), items) == Value_t("2.5 items"));
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{0}/{0}")) == Value_t("3/3"));
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("no placeholder")) == Value_t("no placeholder"));
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("")) == Value_t(""));
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{{{0}}}")) == Value_t("{3}"));
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{{0}}")) == Value_t("{0}"));
    CHECK(Convert(registry, "Format", Value_t(2.5), Value_t("{0:F2}")) == Value_t("2.50"));
    CHECK(Convert(registry, "Format", Value_t(2.0), Value_t("{0:F0}")) == Value_t("2"));
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{0:F1} %")) == Value_t("3.0 %"));
    CHECK(Convert(registry, "Format", Value_t(-1.005), Value_t("{0:F3}")) == Value_t("-1.005"));
    CHECK(Convert(registry, "Format", Value_t(0.5), Value_t("{0:F9}")) == Value_t("0.500000000"));
    CHECK(Convert(registry, "Format", Value_t("été"), Value_t("[{0}]")) == Value_t("[été]"));
    // Rejected: a template that is not a string, or malformed; `:F` of something that is not a number.
    CHECK(Convert(registry, "Format", Value_t(3), Value_t()) == rejected);
    CHECK(Convert(registry, "Format", Value_t(3), Value_t(3)) == rejected);
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{1}")) == rejected);
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{0")) == rejected);
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{")) == rejected);
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("}")) == rejected);
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("a}b")) == rejected);
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{0:F}")) == rejected);
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{0:F10}")) == rejected);
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{0:X}")) == rejected);
    CHECK(Convert(registry, "Format", Value_t(3), Value_t("{0:F2")) == rejected);
    CHECK(Convert(registry, "Format", Value_t("text"), Value_t("{0:F2}")) == rejected);
    CHECK(Convert(registry, "Format", Value_t(true), Value_t("{0:F2}")) == rejected);
    CHECK(Convert(registry, "Format", Value_t(ImageRef_t()), items) == rejected);

    // IsEmpty and IsNotEmpty: a string, a list, an image.
    ImageRef_t image;
    image.Texture = ImTextureID(1);
    CHECK(Convert(registry, "IsEmpty", Value_t("")) == Value_t(true));
    CHECK(Convert(registry, "IsEmpty", Value_t("x")) == Value_t(false));
    CHECK(Convert(registry, "IsEmpty", Value_t::FromList(&emptyList)) == Value_t(true));
    CHECK(Convert(registry, "IsEmpty", Value_t(ImageRef_t())) == Value_t(true));
    CHECK(Convert(registry, "IsEmpty", Value_t(image)) == Value_t(false));
    CHECK(Convert(registry, "IsEmpty", Value_t(0)) == rejected);
    CHECK(Convert(registry, "IsEmpty", Value_t(true)) == rejected);
    CHECK(Convert(registry, "IsNotEmpty", Value_t("")) == Value_t(false));
    CHECK(Convert(registry, "IsNotEmpty", Value_t("x")) == Value_t(true));
    CHECK(Convert(registry, "IsNotEmpty", Value_t(image)) == Value_t(true));
    CHECK(Convert(registry, "IsNotEmpty", Value_t::FromList(&emptyList)) == Value_t(false));
    CHECK(Convert(registry, "IsNotEmpty", Value_t(2.5)) == rejected);

    // Equals: same type, equal; another type, the parameter is converted to the type of the value.
    CHECK(Convert(registry, "Equals", Value_t(2), Value_t(2)) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t(2), Value_t(3)) == Value_t(false));
    CHECK(Convert(registry, "Equals", Value_t("a"), Value_t("a")) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t("a"), Value_t("b")) == Value_t(false));
    CHECK(Convert(registry, "Equals", Value_t(true), Value_t(true)) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t(2), Value_t("2")) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t(2), Value_t(2.0)) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t(2), Value_t(2.5)) == Value_t(false));
    CHECK(Convert(registry, "Equals", Value_t(2.0), Value_t(2)) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t(2.5), Value_t("2.5")) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t("2"), Value_t(2)) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t("abc"), Value_t(3)) == Value_t(false));
    CHECK(Convert(registry, "Equals", Value_t(3), Value_t("abc")) == Value_t(false));
    CHECK(Convert(registry, "Equals", Value_t(true), Value_t("true")) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t(true), Value_t(1)) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t(image), Value_t(image)) == Value_t(true));
    CHECK(Convert(registry, "Equals", Value_t(image), Value_t(3)) == Value_t(false));
    CHECK(Convert(registry, "Equals", Value_t::FromList(&emptyList), Value_t(3)) == Value_t(false));
    CHECK(Convert(registry, "Equals", Value_t(3), Value_t()) == rejected); // No parameter.

    CHECK(fixture.Errors.empty());
}

void TheBuiltInConvertersInBindings()
{
    Fixture_t fixture;
    Model_t model;
    ConverterRegistry_t converters;
    ViewModelRegistry_t registry;
    const BindingContext_t context = ContextOf(model, &registry);

    // Not, read and written.
    const Bound_t<bool> hidden = Make<bool>("{Binding Enabled, Mode=TwoWay, Converter=Not}", &converters);
    CHECK(hidden.Get(context) == false);
    CHECK(hidden.Set(context, true) == BoundSetStatus_e::Ok);
    CHECK(model.Enabled == false);
    CHECK(hidden.Get(context) == true);
    model.Enabled = true;

    // ToString, both ways.
    const Bound_t<std::string> count = Make<std::string>("{Binding Count, Mode=TwoWay, Converter=ToString}", &converters);
    CHECK(count.Get(context) == "5");
    CHECK(count.Set(context, "12") == BoundSetStatus_e::Ok);
    CHECK(model.Count == 12);
    CHECK(Make<std::string>("{Binding Ratio, Converter=ToString}", &converters).Get(context) == "2.5");
    CHECK(fixture.Errors.empty());

    // Format.
    CHECK(Make<std::string>("{Binding Count, Converter=Format, ConverterParameter='{0} items'}", &converters).Get(context) == "12 items");
    CHECK(Make<std::string>("{Binding Ratio, Converter=Format, ConverterParameter='{0:F2} pts'}", &converters).Get(context) == "2.50 pts");
    CHECK(Make<std::string>("{Binding Title, Converter=Format, ConverterParameter=\"'{0}'\"}", &converters).Get(context) == "'hello'");

    // IsEmpty, IsNotEmpty: strings, lists.
    CHECK(Make<bool>("{Binding Title, Converter=IsEmpty}", &converters).Get(context) == false);
    CHECK(Make<bool>("{Binding Title, Converter=IsNotEmpty}", &converters).Get(context) == true);
    CHECK(Make<bool>("{Binding Names, Converter=IsEmpty}", &converters).Get(context) == true);
    model.Names.push_back("a");
    CHECK(Make<bool>("{Binding Names, Converter=IsEmpty}", &converters).Get(context) == false);
    CHECK(Make<bool>("{Binding Names, Converter=IsNotEmpty}", &converters).Get(context) == true);
    model.Title.clear();
    CHECK(Make<bool>("{Binding Title, Converter=IsEmpty}", &converters).Get(context) == true);
    CHECK(Make<bool>("{Binding Icon, Converter=IsEmpty}", &converters).Get(context) == true);
    model.Icon.Texture = ImTextureID(5);
    CHECK(Make<bool>("{Binding Icon, Converter=IsNotEmpty}", &converters).Get(context) == true);

    // A selection that is empty: null in the path, so no converter call; the fallback says what it means.
    CHECK(Make<bool>("{Binding Selected.Title, Converter=IsEmpty, Fallback=true}", &converters).Get(context) == true);
    CHECK(Make<bool>("{Binding Selected.Title, Converter=IsNotEmpty}", &converters).Get(context) == false);

    // Equals.
    model.Count = 2;
    CHECK(Make<bool>("{Binding Count, Converter=Equals, ConverterParameter=2}", &converters).Get(context) == true);
    CHECK(Make<bool>("{Binding Count, Converter=Equals, ConverterParameter=3}", &converters).Get(context) == false);
    CHECK(Make<bool>("{Binding Count, Converter=Equals, ConverterParameter='2'}", &converters).Get(context) == true);
    CHECK(Make<bool>("{Binding Title, Converter=Equals, ConverterParameter=''}", &converters).Get(context) == true);
    CHECK(Make<bool>("{Binding Enabled, Converter=Equals, ConverterParameter=true}", &converters).Get(context) == true);
    CHECK(fixture.Errors.empty());

    // Equals needs a parameter: rejected (reported once), the fallback is used.
    const Bound_t<bool> noParameter = Make<bool>("{Binding Count, Converter=Equals, Fallback=true}", &converters);
    CHECK(noParameter.Get(context) == true);
    CHECK(noParameter.Get(context) == true);
    CHECK(fixture.Errors.size() == 1);
    CHECK(fixture.Count("rejected") == 1);
    CHECK(fixture.Count("Equals") >= 1);
}

void AConverterThatRejectsOrThrowsIsReportedOnce()
{
    Fixture_t fixture;
    Model_t model;
    ConverterRegistry_t converters;
    const BindingContext_t context = ContextOf(model);

    CHECK(converters.Register("Boom", [](const Value_t &, const Value_t &) -> std::optional<Value_t> { throw std::runtime_error("boom in the converter"); }));
    CHECK(converters.Register("Reject", [](const Value_t &, const Value_t &) -> std::optional<Value_t> { return std::nullopt; }));
    CHECK(converters.Register("ToNull", [](const Value_t &, const Value_t &) -> std::optional<Value_t> { return Value_t(); }));
    CHECK(converters.Register(
        "BoomBack",
        [](const Value_t &value, const Value_t &) -> std::optional<Value_t> { return value; },
        [](const Value_t &, const Value_t &) -> std::optional<Value_t> { throw std::runtime_error("boom in the inverse"); }));
    CHECK(converters.Register(
        "RejectBack",
        [](const Value_t &value, const Value_t &) -> std::optional<Value_t> { return value; },
        [](const Value_t &, const Value_t &) -> std::optional<Value_t> { return std::nullopt; }));

    // An exception: caught, reported once, the fallback is returned, nothing reaches the caller.
    const Bound_t<int> boom = Make<int>("{Binding Count, Converter=Boom, Fallback=-1}", &converters);
    CHECK(boom.Get(context) == -1);
    CHECK(boom.Get(context) == -1);
    CHECK(boom.Get(context) == -1);
    CHECK(boom.LastStatus() == BoundStatus_e::Failed);
    CHECK(fixture.Errors.size() == 1);
    CHECK(fixture.Count("boom in the converter") == 1);
    CHECK(fixture.Count("\"Boom\"") == 1);

    // A rejection.
    const Bound_t<int> reject = Make<int>("{Binding Count, Converter=Reject}", &converters);
    CHECK(reject.Get(context) == 0);
    CHECK(reject.Get(context) == 0);
    CHECK(fixture.Errors.size() == 2);
    CHECK(fixture.Count("rejected the value (type Int)") == 1);

    // A converter that gives null: nothing to show, not an error.
    const Bound_t<int> toNull = Make<int>("{Binding Count, Converter=ToNull, Fallback=8}", &converters);
    CHECK(toNull.Get(context) == 8);
    CHECK(toNull.LastStatus() == BoundStatus_e::Unset);
    CHECK(fixture.Errors.size() == 2);

    // The converter's result is converted to the type of the control: a String is not a Bool.
    CHECK(converters.Register("Text", [](const Value_t &, const Value_t &) -> std::optional<Value_t> { return Value_t("text"); }));
    const Bound_t<bool> asBool = Make<bool>("{Binding Count, Converter=Text, Fallback=true}", &converters);
    CHECK(asBool.Get(context) == true);
    CHECK(asBool.Get(context) == true);
    CHECK(fixture.Errors.size() == 3);
    CHECK(fixture.Count("after the converter \"Text\"") == 1);

    // The inverse: thrown, rejected; the property is untouched.
    const Bound_t<int> boomBack = Make<int>("{Binding Count, Mode=TwoWay, Converter=BoomBack}", &converters);
    CHECK(boomBack.Get(context) == 5);
    CHECK(boomBack.Set(context, 9) == BoundSetStatus_e::Failed);
    CHECK(boomBack.Set(context, 9) == BoundSetStatus_e::Failed);
    CHECK(model.Count == 5);
    CHECK(fixture.Errors.size() == 4);
    CHECK(fixture.Count("boom in the inverse") == 1);
    const Bound_t<int> rejectBack = Make<int>("{Binding Count, Mode=TwoWay, Converter=RejectBack}", &converters);
    CHECK(rejectBack.Set(context, 9) == BoundSetStatus_e::Failed);
    CHECK(rejectBack.Set(context, 9) == BoundSetStatus_e::Failed);
    CHECK(fixture.Errors.size() == 5);
    CHECK(fixture.Count("the inverse of the converter \"RejectBack\" rejected") == 1);
}

void ACustomConverterWithAnInverse()
{
    Fixture_t fixture;
    Model_t model;
    ConverterRegistry_t converters;
    const BindingContext_t context = ContextOf(model);

    // Percent <-> ratio, with a parameter.
    CHECK(converters.Register(
        "Scale",
        [](const Value_t &value, const Value_t &parameter) -> std::optional<Value_t>
        {
            const std::optional<double> number = value.TryAsDouble();
            if (!number)
                return std::nullopt;
            return Value_t(*number * parameter.AsDouble(1.0));
        },
        [](const Value_t &value, const Value_t &parameter) -> std::optional<Value_t>
        {
            const std::optional<double> number = value.TryAsDouble();
            if (!number)
                return std::nullopt;
            return Value_t(*number / parameter.AsDouble(1.0));
        }));

    const Bound_t<double> percent = Make<double>("{Binding Ratio, Mode=TwoWay, Converter=Scale, ConverterParameter=100}", &converters);
    model.Ratio                   = 0.5;
    CHECK(percent.Get(context) == 50.0);
    CHECK(percent.Set(context, 25.0) == BoundSetStatus_e::Ok);
    CHECK(model.Ratio == 0.25);
    CHECK(fixture.Errors.empty());

    // A converter is not called for a null value.
    int calls = 0;
    CHECK(converters.Register(
        "Count",
        [&calls](const Value_t &value, const Value_t &) -> std::optional<Value_t>
        {
            ++calls;
            return value;
        }));
    model.Dynamic = Value_t();
    CHECK(Make<int>("{Binding Dynamic, Converter=Count, Fallback=1}", &converters).Get(context) == 1);
    CHECK(Make<int>("{Binding Selected.Level, Converter=Count, Fallback=1}", &converters).Get(context) == 1);
    CHECK(calls == 0);
    model.Dynamic = Value_t(6);
    CHECK(Make<int>("{Binding Dynamic, Converter=Count}", &converters).Get(context) == 6);
    CHECK(calls == 1);
}

void ABindingKeepsItsConverterAlive()
{
    Fixture_t fixture;
    Model_t model;
    auto converters                = std::make_unique<ConverterRegistry_t>();
    const BindingContext_t context = ContextOf(model);

    CHECK(converters->Register("Twice", [](const Value_t &value, const Value_t &) -> std::optional<Value_t> { return Value_t(value.AsInt() * 2); }));
    const Bound_t<int> twice = Make<int>("{Binding Count, Converter=Twice}", converters.get());
    CHECK(twice.Get(context) == 10);

    // Unregistering, replacing, even destroying the registry does not change the binding.
    CHECK(converters->Unregister("Twice"));
    CHECK(converters->Register("Twice", [](const Value_t &value, const Value_t &) -> std::optional<Value_t> { return Value_t(value.AsInt() * 3); }));
    CHECK(twice.Get(context) == 10);
    converters.reset();
    CHECK(twice.Get(context) == 10);
    CHECK(fixture.Errors.empty());
}

// ===== Allocations =================================================================================================================

void ReadingABindingDoesNotAllocate()
{
    Fixture_t fixture;
    Model_t model;
    model.Items.push_back(Item_t{1, "first", 10});
    model.Items.push_back(Item_t{2, "second", 20});
    model.Names.push_back("a");
    ConverterRegistry_t converters;
    ViewModelRegistry_t registry;
    auto named = std::make_shared<Model_t>();
    CHECK(registry.Register("Named", named));

    const BindingContext_t root    = ContextOf(model, &registry);
    const BindingContext_t profile = root.WithSelf(Value_t::FromViewModel(&model.Profile));

    const Bound_t<int> level                = Make<int>("{Binding Level}");
    const Bound_t<int> nested               = Make<int>("{Binding Profile.Level}");
    const Bound_t<bool> online              = Make<bool>("{Binding Online}");
    const Bound_t<double> ratio             = Make<double>("{Binding Ratio}");
    const Bound_t<std::string> name         = Make<std::string>("{Binding Name}"); // "Bob": fits the small string buffer.
    const Bound_t<Value_t> items            = Make<Value_t>("{Binding Items}");
    const Bound_t<Value_t> command          = Make<Value_t>("{Binding Run, Source=Root}");
    const Bound_t<int> score                = Make<int>("{Binding Items[1].Score}");
    const Bound_t<std::string> parentTitle  = Make<std::string>("{Binding Title, Source=Parent}");
    const Bound_t<std::string> named_title  = Make<std::string>("{Binding Title, ViewModel=Named}");
    const Bound_t<bool> notEnabled          = Make<bool>("{Binding Enabled, Converter=Not}", &converters);
    const Bound_t<bool> isEmpty             = Make<bool>("{Binding Names, Converter=IsEmpty}", &converters);
    const Bound_t<bool> equals              = Make<bool>("{Binding Count, Converter=Equals, ConverterParameter=5}", &converters);
    const Bound_t<int> unset                = Make<int>("{Binding Selected.Level, Fallback=3}");
    const Bound_t<std::string> fallbackText = Make<std::string>("{Binding Nope, Fallback='?'}");
    const Bound_t<int> missing              = Make<int>("{Binding Nope, Fallback=3}");
    const Bound_t<int> noParent             = Make<int>("{Binding Count, Source=Parent}");
    const Bound_t<int> twoWay               = Make<int>("{Binding Level, Mode=TwoWay}");
    const Bound_t<int> oneTime              = Make<int>("{Binding Level, Mode=OneTime}");

    const auto readAll = [&]()
    {
        level.Get(profile);
        nested.Get(root);
        online.Get(profile);
        ratio.Get(root);
        name.Get(profile);
        items.Get(root);
        command.Get(profile);
        score.Get(root);
        parentTitle.Get(profile);
        named_title.Get(root);
        notEnabled.Get(root);
        isEmpty.Get(root);
        equals.Get(root);
        unset.Get(root);
        fallbackText.Get(root);
        missing.Get(root);
        noParent.Get(root);
        oneTime.Get(profile);
    };

    // The first reads create the element ViewModels, and report the errors of `fallbackText`, `missing` and `noParent`.
    readAll();
    CHECK(fixture.Errors.size() == 3);

    // From now on: nothing allocates, not even the bindings that keep failing (their error was reported already).
    size_t allocations = CountAllocations(readAll);
    CHECK(allocations == 0);
    allocations = CountAllocations(readAll);
    CHECK(allocations == 0);
    CHECK(fixture.Errors.size() == 3);

    // The counter works: a string longer than the small string buffer costs the copy that a Value_t makes (and nothing else).
    {
        model.Title                      = "a title longer than the small string buffer";
        const Bound_t<std::string> title = Make<std::string>("{Binding Title}");
        CHECK(CountAllocations([&]() { title.Get(root); }) > 0);
        model.Title = "hello";
    }

    // Writing too.
    allocations = CountAllocations([&]() { twoWay.Set(profile, 4); });
    CHECK(allocations == 0);
    CHECK(model.Profile.Level == 4);

    // The values are right.
    CHECK(level.Get(profile) == 4 && nested.Get(root) == 4 && online.Get(profile) && ratio.Get(root) == 2.5 && name.Get(profile) == "Bob");
    CHECK(score.Get(root) == 20);
    CHECK(unset.Get(root) == 3 && missing.Get(root) == 3 && fallbackText.Get(root) == "?");
    CHECK(notEnabled.Get(root) == false && isEmpty.Get(root) == false && equals.Get(root));
}

} // namespace

struct TestCase_t
{
    const char *Name;
    void (*Function)();
};

#define TEST_CASE(name) {#name, &name}

const TestCase_t g_Tests[] = {
    TEST_CASE(ParseShortFormValid),
    TEST_CASE(LiteralsAndTheEscapedBrace),
    TEST_CASE(ParseShortFormErrorsHavePositions),
    TEST_CASE(ApplyBindingKeyErrors),
    TEST_CASE(BothSyntaxesGiveTheSameBinding),
    TEST_CASE(DescribeReadsBackToTheSameBinding),
    TEST_CASE(CreateChecksTheSpec),
    TEST_CASE(LiteralBound),
    TEST_CASE(OneWayReadsEveryTime),
    TEST_CASE(TwoWayWritesBack),
    TEST_CASE(TwoWayToAReadOnlyPropertyIsReportedOnce),
    TEST_CASE(TwoWayThroughANullViewModelIsUnset),
    TEST_CASE(OneTimeReadsUntilItSucceedsThenKeepsTheValue),
    TEST_CASE(SourcesSelfParentRootAndViewModel),
    TEST_CASE(ASourceThatDoesNotExistIsReportedOnce),
    TEST_CASE(ADestroyedViewModelIsSeenAsAbsent),
    TEST_CASE(AMissingPathGivesTheFallbackAndIsReportedOnce),
    TEST_CASE(TheOriginAndTheBindingAreInTheMessage),
    TEST_CASE(AnErrorIsReportedAgainWhenItChangesOrAfterARecovery),
    TEST_CASE(NothingToReadIsNotAnError),
    TEST_CASE(AValueOfAnotherTypeIsReportedOnce),
    TEST_CASE(AGetterThatThrowsIsReportedOnceByTheViewModelAndOnceByTheBinding),
    TEST_CASE(AFailingBindingKeepsGoingAfterItsSourceIsFixed),
    TEST_CASE(CopiesAreIndependent),
    TEST_CASE(TheRegistryOfConverters),
    TEST_CASE(TheBuiltInConverters),
    TEST_CASE(TheBuiltInConvertersInBindings),
    TEST_CASE(AConverterThatRejectsOrThrowsIsReportedOnce),
    TEST_CASE(ACustomConverterWithAnInverse),
    TEST_CASE(ABindingKeepsItsConverterAlive),
    TEST_CASE(ReadingABindingDoesNotAllocate),
};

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

    std::printf("binding_test: %d failed check(s)\n", g_Failures);
    return g_Failures == 0 ? 0 : 1;
}
