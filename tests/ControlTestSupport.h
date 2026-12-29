#pragma once

// Shared by the tests of the controls and of the loader: the CHECK macro, a fixture that holds a frame of a UiQueue_t and records the reported errors,
// and the runner. Header only.

#include <OverlayUi/ControlRegistry.h>
#include <OverlayUi/Converter.h>
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/View.h>
#include <OverlayUi/ViewLoader.h>
#include <OverlayUi/ViewModel.h>

#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace OverlayUi::Tests
{

inline int g_Failures = 0;

#define CHECK(condition)                                                                          \
    do                                                                                            \
    {                                                                                             \
        if (!(condition))                                                                         \
        {                                                                                         \
            std::fprintf(stderr, "  CHECK failed: %s (%s:%d)\n", #condition, __FILE__, __LINE__); \
            ++::OverlayUi::Tests::g_Failures;                                                     \
        }                                                                                         \
    } while (0)

inline void RecordError(const char *message, void *userData)
{
    static_cast<std::vector<std::string> *>(userData)->push_back(message);
}

// The controls, the registries and the loader run in the UI queue: the fixture holds a frame of a queue for the duration of a test and records the
// errors reported through it.
struct QueueFixture_t
{
    QueueFixture_t()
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

// A control that reads a number from the test (g_ProbeSource) every time it is drawn and keeps the last one (g_ProbeSeen). Declared after the controls
// that run a command, it shows whether the command ran before or after the view was drawn: it sees the effect of a command one frame later when the
// command was deferred to the end of the draw (Control.h, "Commands"). Register it: Controls.Register<Probe_t>("Probe").
inline std::function<int64_t()> g_ProbeSource;
inline int64_t g_ProbeSeen = -1;

class Probe_t final : public Control_t
{
  public:
    static void Declare(ControlTypeBuilder_t<Probe_t> &) {}

  protected:
    void OnDraw(const DrawContext_t &) override
    {
        g_ProbeSeen = g_ProbeSource ? g_ProbeSource() : -1;
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
    }
};

// How many times the glyph of `character` was drawn in the last frame (the draw data that Render() built; the font of the current size). Dear ImGui cuts a
// label at "##", so a text that the control gave whole shows its '#': count them (a test that wants every character of "a##b" counts 2).
inline size_t CountDrawnGlyphs(ImWchar character)
{
    const ImDrawData *data   = ImGui::GetDrawData();
    ImFontBaked *baked       = ImGui::GetFont()->GetFontBaked(ImGui::GetFontSize());
    const ImFontGlyph *glyph = baked != nullptr ? baked->FindGlyph(character) : nullptr;
    if (data == nullptr || glyph == nullptr)
        return 0;

    // A glyph is a quad whose first corner has the top left of its texture rectangle.
    size_t count = 0;
    for (int list = 0; list < data->CmdLists.Size; ++list)
    {
        for (const ImDrawVert &vertex : data->CmdLists[list]->VtxBuffer)
        {
            if (vertex.uv.x == glyph->U0 && vertex.uv.y == glyph->V0)
                ++count;
        }
    }
    return count;
}

// True when `errors` has an error of `kind` at `pointer`.
inline bool HasError(const std::vector<LoadError_t> &errors, LoadErrorKind_e kind, std::string_view pointer)
{
    for (const LoadError_t &error : errors)
    {
        if (error.Kind == kind && error.Pointer == pointer)
            return true;
    }
    return false;
}

inline void PrintErrors(const std::vector<LoadError_t> &errors)
{
    for (const LoadError_t &error : errors)
        std::fprintf(stderr, "    [%s] %s\n", ToString(error.Kind), error.ToString().c_str());
}

// Checks that loading `json` fails with exactly one error, of `kind` at `pointer`.
#define CHECK_SINGLE_ERROR(errors, kind, pointer)                                                        \
    do                                                                                                   \
    {                                                                                                    \
        const auto &checkedErrors = (errors);                                                            \
        const bool matches        = checkedErrors.size() == 1 && HasError(checkedErrors, kind, pointer); \
        CHECK(matches);                                                                                  \
        if (!matches)                                                                                    \
            ::OverlayUi::Tests::PrintErrors(checkedErrors);                                              \
    } while (0)

struct TestCase_t
{
    const char *Name;
    void (*Function)();
};

#define TEST_CASE(name) {#name, &name}

template <size_t N>
int RunTests(const char *suite, const TestCase_t (&tests)[N])
{
    for (const TestCase_t &test : tests)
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

    std::printf("%s: %d failed check(s)\n", suite, g_Failures);
    return g_Failures == 0 ? 0 : 1;
}

} // namespace OverlayUi::Tests
