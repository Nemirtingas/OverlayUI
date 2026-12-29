#include "ControlTestSupport.h"
#include <OverlayUi/DiskViewSource.h>
#include <OverlayUi/Log.h>
#include <OverlayUi/UiHost.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
using namespace OverlayUi;
using namespace OverlayUi::Tests;
using namespace std::chrono_literals;

namespace
{

// The warnings of the library, written by the worker of the source.
std::mutex g_LogMutex;
std::vector<std::string> g_Warnings;

void RecordLog(LogLevel_e level, const char *message, void *)
{
    if (level != LogLevel_e::Warn)
        return;
    std::lock_guard<std::mutex> lock(g_LogMutex);
    g_Warnings.emplace_back(message);
}

size_t CountWarnings(const std::string &text)
{
    std::lock_guard<std::mutex> lock(g_LogMutex);
    size_t count = 0;
    for (const std::string &warning : g_Warnings)
        count += warning.find(text) != std::string::npos ? 1 : 0;
    return count;
}

} // namespace
int main()
{
    QueueFixture_t f;
    UiHost_t host(f.Queue);
    const std::string first  = R"({"Type":"Window","Name":"W","Title":"A","ShowWhen":"Always","Content":{"Type":"TextBox","Name":"Edit","Text":"initial"}})";
    const std::string second = R"({"Type":"Window","Name":"W","Title":"Changed","ShowWhen":"Always","Content":{"Type":"TextBox","Name":"Edit","Text":"other"}})";
    CHECK(host.AddView("Test", first).Ok());
    auto dir = std::filesystem::temp_directory_path() / ("overlay-ui-disk-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir);
    auto write = [&](const char *name, const std::string &value)
    {
        std::ofstream out(dir / name, std::ios::binary | std::ios::trunc);
        out << value;
    };
    f.Frame.Release();
    DiskViewSource_t source(host, f.Queue, dir);
    auto wait = [&](auto predicate)
    {
        auto deadline = std::chrono::steady_clock::now() + 5s;
        while (std::chrono::steady_clock::now() < deadline)
        {
            f.Queue.RunPending(1000);
            if (predicate())
                return true;
            std::this_thread::sleep_for(10ms);
        }
        return false;
    };
    auto textIs = [&](const std::string &text)
    {
        auto s = host.ViewStore().GetViewSource("Test");
        return s && s->Text == text;
    };
    write("Test.json", second);
    CHECK(wait([&] { return textIs(second); }));
    {
        auto frame = f.Queue.EnterFrame();
        ControlState_t state;
        state.Set("Text", Value_t("typed"));
        host.FindView("Test")->FindByName("Edit")->RestoreState(state);
    }
    write("Test.json", "{");
    auto until = std::chrono::steady_clock::now() + 1300ms;
    while (std::chrono::steady_clock::now() < until)
    {
        f.Queue.RunPending(1000);
        std::this_thread::sleep_for(10ms);
    }
    CHECK(textIs(second));
    write("Test.json", first);
    CHECK(wait([&] { return textIs(first); }));
    {
        auto frame = f.Queue.EnterFrame();
        ControlState_t state;
        host.FindView("Test")->FindByName("Edit")->SaveState(state);
        CHECK(state.Find("Text") && state.Find("Text")->AsString() == "typed");
    }
    write("Styles.json", R"({"Text":{"Text":"#ff0000"}})");
    CHECK(wait(
        [&]
        {
            auto frame = f.Queue.EnterFrame();
            return bool(host.GlobalStyles());
        }));
    std::shared_ptr<const StyleSheet_t> style;
    {
        auto frame = f.Queue.EnterFrame();
        style      = host.GlobalStyles();
    }
    write("Styles.json", "{");
    until = std::chrono::steady_clock::now() + 1300ms;
    while (std::chrono::steady_clock::now() < until)
    {
        f.Queue.RunPending(1000);
        std::this_thread::sleep_for(10ms);
    }
    {
        auto frame = f.Queue.EnterFrame();
        CHECK(host.GlobalStyles() == style);
    }
    write("Styles.json", R"({"Text":{"Text":"#00ff00"},"#Edit":{"Opacity":0.5}})");
    CHECK(wait(
        [&]
        {
            auto frame = f.Queue.EnterFrame();
            return host.GlobalStyles() && host.GlobalStyles() != style;
        }));
    std::filesystem::remove(dir / "Styles.json");
    CHECK(wait(
        [&]
        {
            auto frame = f.Queue.EnterFrame();
            return !host.GlobalStyles();
        }));
    std::filesystem::remove(dir / "Test.json");
    CHECK(wait(
        [&]
        {
            auto s = host.ViewStore().GetViewSource("Test");
            return s && s->Layer == ViewLayer_e::Embedded;
        }));
    // Names are compared exactly. A name that differs only by its case from a view, from Styles.json or from the .json extension is reported once
    // (Windows does not tell them apart); the files are read as before.
    SetLogCallback(&RecordLog, nullptr);
    write("test.json", first);
    write("styles.json", R"({"Text":{"Text":"#00ff00"}})");
    write("Other.JSON", first);
    CHECK(wait([&] { return CountWarnings("Disk view test.json does not replace the view Test: the file must be named exactly Test.json") == 1; }));
    CHECK(wait([&] { return CountWarnings("Disk file styles.json is not the style sheet: its name must be exactly Styles.json") == 1; }));
    CHECK(wait([&] { return CountWarnings("Disk file Other.JSON ignored: the extension must be exactly .json") == 1; }));
    CHECK(wait([&] { return host.ViewStore().GetViewSource("test").has_value(); })); // read as the view "test", as before
    until = std::chrono::steady_clock::now() + 2300ms; // two more scans: nothing is reported again
    while (std::chrono::steady_clock::now() < until)
    {
        f.Queue.RunPending(1000);
        std::this_thread::sleep_for(10ms);
    }
    CHECK(CountWarnings("does not replace the view Test") == 1 && CountWarnings("is not the style sheet") == 1 && CountWarnings("extension must be exactly") == 1);
    const auto test = host.ViewStore().GetViewSource("Test");
    CHECK(test && test->Layer == ViewLayer_e::Embedded); // test.json did not replace Test
    for (const char *name : {"test.json", "styles.json", "Other.JSON"})
        std::filesystem::remove(dir / name);
    CHECK(wait([&] { return !host.ViewStore().GetViewSource("test", ViewLayer_e::Disk).has_value(); }));
    SetLogCallback(nullptr, nullptr);

    source.Stop();
    write("Test.json", second);
    {
        DiskViewSource_t once(host, f.Queue, dir, false);
        CHECK(wait([&] { return textIs(second); }));
        write("Test.json", first);
        until = std::chrono::steady_clock::now() + 1300ms;
        while (std::chrono::steady_clock::now() < until)
        {
            f.Queue.RunPending(1000);
            std::this_thread::sleep_for(10ms);
        }
        CHECK(textIs(second));
        once.Stop();
    }
    std::filesystem::remove_all(dir);
    f.Frame = f.Queue.EnterFrame();
    return g_Failures ? 1 : 0;
}
