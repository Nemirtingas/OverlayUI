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

// The `Svg` and `SvgElement` controls end to end: a host registers a source, a view binds element overrides to a ViewModel, frames draw it through
// the ImageStore_t of the host and a fake renderer that records every texture it is asked for (size and a copy of the pixels).

#include "ControlTestSupport.h"
#include "ImGuiTestContext.h"

#include <OverlayUi/ImageStore.h>
#include <OverlayUi/Svg.h>
#include <OverlayUi/UiHost.h>
#include <OverlayUi/ViewStore.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

using namespace OverlayUi;
using namespace OverlayUi::Tests;

namespace
{

struct Texture_t
{
    uint32_t Width  = 0;
    uint32_t Height = 0;
    std::vector<uint8_t> Pixels;

    // RGBA at (x, y).
    std::array<int, 4> At(uint32_t x, uint32_t y) const
    {
        if (x >= Width || y >= Height)
            return {-1, -1, -1, -1};
        const uint8_t *p = Pixels.data() + (static_cast<size_t>(y) * Width + x) * 4;
        return {p[0], p[1], p[2], p[3]};
    }
};

class Resource_t final : public IImageResource_t
{
  public:
    Resource_t(int &live, int loadedAfter, uint64_t id)
        : _Live(live)
        , _LoadedAfter(loadedAfter)
        , _Id(id)
    {
        ++_Live;
    }
    ~Resource_t() override { --_Live; }

    uint64_t TextureId() override { return ++_Calls >= _LoadedAfter ? _Id : 0; }

  private:
    int &_Live;
    int _LoadedAfter;
    uint64_t _Id;
    int _Calls = 0;
};

class Factory_t final : public IImageResourceFactory_t
{
  public:
    std::unique_ptr<IImageResource_t> Create(const void *pixels, uint32_t width, uint32_t height) override
    {
        Texture_t texture;
        texture.Width     = width;
        texture.Height    = height;
        const auto *bytes = static_cast<const uint8_t *>(pixels);
        texture.Pixels.assign(bytes, bytes + static_cast<size_t>(width) * height * 4);
        Created.push_back(std::move(texture));
        return std::make_unique<Resource_t>(Live, LoadedAfter, NextId++);
    }

    // The textures made with this width, oldest first.
    std::vector<const Texture_t *> OfWidth(uint32_t width) const
    {
        std::vector<const Texture_t *> found;
        for (const Texture_t &texture : Created)
        {
            if (texture.Width == width)
                found.push_back(&texture);
        }
        return found;
    }
    const Texture_t *LastOfWidth(uint32_t width) const
    {
        const auto found = OfWidth(width);
        return found.empty() ? nullptr : found.back();
    }

    std::vector<Texture_t> Created;
    int Live        = 0;
    int LoadedAfter = 1;
    uint64_t NextId = 1;
};

struct Model_t : ViewModel_t
{
    Model_t()
    {
        Property("Lamp", &Lamp);
        Property("On", &On);
        Property("Angle", &Angle);
        Property("Width", &Width);
        Property("Secret", &Secret);
        Command("Spin", [this]() { ++Spins; });
    }

    std::string Lamp;
    bool On      = true;
    double Angle = 0.0;
    float Width  = 40.0f;
    std::string Secret;
    int Spins = 0;
};

// A 20x10 document: the lamp on the left, the dial (a bar from the center to the right) on the right.
const char *const kMachine = R"~(<svg xmlns="http://www.w3.org/2000/svg" width="20" height="10" viewBox="0 0 20 10">
  <rect id="lamp" x="0" y="0" width="10" height="10" fill="#0000ff"/>
  <g transform="translate(15 5)"><rect id="dial" x="0" y="-1" width="5" height="2" fill="#00ff00"/></g>
</svg>)~";

struct Fixture_t : QueueFixture_t
{
    explicit Fixture_t(SvgLimits_t limits = {})
    {
        Store.SetFactory(&Factory);
        UiHostOptions_t options;
        options.Images    = &Store;
        options.SvgLimits = limits;
        Host              = std::make_unique<UiHost_t>(Queue, std::move(options));
        Model             = std::make_shared<Model_t>();
        CHECK(Host->ViewModels().Register("Main", Model));
    }
    ~Fixture_t()
    {
        Host.reset();
        Store.SetFactory(nullptr);
    }

    void Run(int frames = 1)
    {
        for (int i = 0; i < frames; ++i)
        {
            Context.RunFrame(
                [&]()
                {
                    ImageStoreFrame_t frame(Store);
                    Host->Frame();
                });
        }
    }

    void Add(std::string_view id, const std::string &content)
    {
        const std::string json = R"~({"Type": "Window", "Name": "W)~" + std::string(id) + R"~(", "Title": "T)~" + std::string(id) +
                                 R"~(", "ShowWhen": "Always", "DataContext": "{Binding ViewModel=Main}", "Content": )~" + content + "}";
        AddViewResult_t result = Host->AddView(id, json);
        if (!result.Ok())
            std::fprintf(stderr, "    AddView: %s\n", result.ErrorText().c_str());
        CHECK(result.Ok());
    }

    Factory_t Factory;
    ImageStore_t Store;
    ImGuiTestContext_t Context;
    std::shared_ptr<Model_t> Model;
    std::unique_ptr<UiHost_t> Host;
};

bool Near(const std::array<int, 4> &pixel, int r, int g, int b, int a)
{
    const bool ok = std::abs(pixel[0] - r) <= 2 && std::abs(pixel[1] - g) <= 2 && std::abs(pixel[2] - b) <= 2 && std::abs(pixel[3] - a) <= 2;
    if (!ok)
        std::fprintf(stderr, "    pixel (%d, %d, %d, %d), expected (%d, %d, %d, %d)\n", pixel[0], pixel[1], pixel[2], pixel[3], r, g, b, a);
    return ok;
}

const char *const kTwoInstances = R"~({"Type": "StackPanel", "Children": [
    {"Type": "Svg", "Name": "A", "Source": "machine", "Width": "{Binding Width}", "Elements": [
        {"Type": "SvgElement", "Id": "lamp", "Fill": "{Binding Lamp}", "Visible": "{Binding On}"},
        {"Type": "SvgElement", "Id": "dial", "Rotate": "{Binding Angle}"}]},
    {"Type": "Svg", "Name": "B", "Source": "machine", "Width": 30}]})~";

// ----- Tests ------------------------------------------------------------------------------------------------------------------------------

// A white 10x10 square: drawn in the text color by the Icon of a Button.
const char *const kWhite = R"~(<svg xmlns="http://www.w3.org/2000/svg" width="10" height="10" viewBox="0 0 10 10"><rect width="10" height="10" fill="#ffffff"/></svg>)~";

void ButtonIconsAreSquareTintedAndReported()
{
    Fixture_t f;
    CHECK(f.Host->Svgs().Register("spin", kWhite).Ok());
    f.Add("v", R"~({"Type": "StackPanel", "Children": [
        {"Type": "Button", "Name": "Square", "Icon": "spin", "Command": "{Binding Spin}", "Tooltip": "Spin"},
        {"Type": "Button", "Name": "Labeled", "Icon": "spin", "Text": "Spin it", "Command": "{Binding Spin}"},
        {"Type": "Button", "Name": "Plain", "Text": "Spin it", "Command": "{Binding Spin}"},
        {"Type": "Button", "Name": "Missing", "Icon": "nothing", "Command": "{Binding Spin}"}]})~");
    f.Run(2);

    const auto tree = f.Host->DumpViewTree("v");
    CHECK(tree.has_value() && tree->Children.size() == 1 && tree->Children[0].Children.size() == 4);
    if (!tree || tree->Children.size() != 1 || tree->Children[0].Children.size() != 4)
        return;
    const auto &buttons = tree->Children[0].Children;
    auto width          = [](const ControlSnapshot_t &c) { return c.LastRect.Max.x - c.LastRect.Min.x; };
    auto height         = [](const ControlSnapshot_t &c) { return c.LastRect.Max.y - c.LastRect.Min.y; };

    // Without Text: a square of the frame height. With Text: wider than the same button without icon (the icon and a spacing more).
    CHECK(std::abs(width(buttons[0]) - height(buttons[0])) < 0.5f && height(buttons[0]) == height(buttons[2]));
    CHECK(width(buttons[1]) > width(buttons[2]));
    // A missing source: the button is drawn (square) without icon; reported once.
    CHECK(std::abs(width(buttons[3]) - height(buttons[3])) < 0.5f);
    CHECK(f.Errors.size() == 1);
    f.Run(3);
    CHECK(f.Errors.size() == 1);

    // One raster of the font size per icon, the document's white kept: the tint is applied when drawing, not in the pixels.
    const auto icons = f.Factory.OfWidth(f.Factory.Created.front().Width);
    CHECK(f.Factory.Created.size() == 2 && icons.size() == 2);
    CHECK(Near(f.Factory.Created.front().At(f.Factory.Created.front().Width / 2, f.Factory.Created.front().Height / 2), 255, 255, 255, 255));

    // A click runs the command, like a button with a label.
    ImGuiIO &io     = ImGui::GetIO();
    const ImVec2 at = ImVec2((buttons[0].LastRect.Min.x + buttons[0].LastRect.Max.x) * 0.5f, (buttons[0].LastRect.Min.y + buttons[0].LastRect.Max.y) * 0.5f);
    io.AddMousePosEvent(at.x, at.y);
    f.Run();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    f.Run();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    f.Run();
    CHECK(f.Model->Spins == 1);

    // Registering the source later gives the icon to the button (reported again only if it fails again).
    CHECK(f.Host->Svgs().Register("nothing", kWhite).Ok());
    f.Run(2);
    CHECK(f.Factory.Created.size() == 3 && f.Errors.size() == 1);
}

void BoundOverridesFollowTheModelPerInstance()
{
    Fixture_t f;
    CHECK(f.Host->Svgs().Register("machine", kMachine).Ok());
    f.Add("v", kTwoInstances);
    f.Run();

    // A: 40x20 (Width 40, the aspect of the document); B: 30x15. Both blue lamps.
    const Texture_t *a = f.Factory.LastOfWidth(40);
    const Texture_t *b = f.Factory.LastOfWidth(30);
    CHECK(a != nullptr && b != nullptr);
    if (a == nullptr || b == nullptr)
        return;
    CHECK(a->Height == 20 && b->Height == 15);
    CHECK(Near(a->At(10, 10), 0, 0, 255, 255));
    CHECK(Near(a->At(36, 10), 0, 255, 0, 255)); // The dial, pointing right.

    // Unchanged frames rasterize and upload nothing.
    const uint64_t rasters = f.Host->Svgs().RasterCount();
    const size_t textures  = f.Factory.Created.size();
    f.Run(3);
    CHECK(f.Host->Svgs().RasterCount() == rasters);
    CHECK(f.Factory.Created.size() == textures);

    // A changes on the next frame; B and the source stay the same.
    f.Model->Lamp = "#ff0000";
    f.Run();
    CHECK(Near(f.Factory.LastOfWidth(40)->At(10, 10), 255, 0, 0, 255));
    CHECK(f.Factory.OfWidth(30).size() == 1);
    CHECK(f.Host->Svgs().RasterCount() == rasters + 1);

    // Visibility, then the transform (90 degrees around the origin of the dial's parent: the bar points down, out of the document's bottom half).
    f.Model->On = false;
    f.Run();
    CHECK(Near(f.Factory.LastOfWidth(40)->At(10, 10), 0, 0, 0, 0));
    f.Model->On    = true;
    f.Model->Angle = 90.0;
    f.Run();
    const Texture_t *turned = f.Factory.LastOfWidth(40);
    CHECK(Near(turned->At(10, 10), 255, 0, 0, 255));
    CHECK(Near(turned->At(36, 10), 0, 0, 0, 0));
    CHECK(Near(turned->At(30, 16), 0, 255, 0, 255));

    // Removing the overrides restores the document.
    f.Model->Lamp  = "";
    f.Model->Angle = 0.0;
    f.Run();
    CHECK(Near(f.Factory.LastOfWidth(40)->At(10, 10), 0, 0, 255, 255));
    CHECK(Near(f.Factory.LastOfWidth(40)->At(36, 10), 0, 255, 0, 255));
    CHECK(f.Factory.OfWidth(30).size() == 1);
    CHECK(f.Errors.empty());
}

void SizeAndFramebufferScale()
{
    Fixture_t f;
    CHECK(f.Host->Svgs().Register("machine", kMachine).Ok());
    f.Add("v", R"~({"Type": "StackPanel", "Children": [
        {"Type": "Svg", "Source": "machine"},
        {"Type": "Svg", "Source": "machine", "Height": 30},
        {"Type": "Svg", "Source": "machine", "Width": 50, "Height": 50}]})~");
    f.Run();
    CHECK(f.Factory.OfWidth(20).size() == 1 && f.Factory.LastOfWidth(20)->Height == 10); // Intrinsic.
    CHECK(f.Factory.OfWidth(60).size() == 1 && f.Factory.LastOfWidth(60)->Height == 30); // Height only.
    const Texture_t *boxed = f.Factory.LastOfWidth(50);                                  // Both: fitted, centered.
    CHECK(boxed != nullptr && boxed->Height == 50);
    if (boxed != nullptr)
    {
        CHECK(Near(boxed->At(10, 5), 0, 0, 0, 0));
        CHECK(Near(boxed->At(10, 20), 0, 0, 255, 255));
    }

    // A framebuffer scale of 2: physical pixels double, the layout does not.
    const uint64_t rasters                 = f.Host->Svgs().RasterCount();
    ImGui::GetIO().DisplayFramebufferScale = ImVec2(2.0f, 2.0f);
    f.Context.RunFrame(
        [&]()
        {
            ImGui::GetIO().DisplayFramebufferScale = ImVec2(2.0f, 2.0f);
            ImageStoreFrame_t frame(f.Store);
            f.Host->Frame();
        });
    CHECK(f.Host->Svgs().RasterCount() == rasters + 3);
    CHECK(f.Factory.OfWidth(40).size() == 1 && f.Factory.LastOfWidth(40)->Height == 20);
    CHECK(f.Factory.OfWidth(120).size() == 1);
    CHECK(f.Factory.OfWidth(100).size() == 1);
}

void SourcesMayComeLateBeReplacedAndRecover()
{
    Fixture_t f;
    f.Add("v", R"~({"Type": "Svg", "Source": "machine", "Width": 40})~");
    f.Run(3);
    CHECK(f.Factory.Created.empty());
    CHECK(f.Count("no SVG source named 'machine'") == 1); // Once, not every frame.

    CHECK(f.Host->Svgs().Register("machine", kMachine).Ok());
    f.Run();
    CHECK(f.Factory.OfWidth(40).size() == 1);

    // A refused replacement changes nothing; an accepted one is drawn from the next frame.
    CHECK(!f.Host->Svgs().Register("machine", "<svg><script/></svg>").Ok());
    f.Run();
    CHECK(f.Factory.OfWidth(40).size() == 1);
    std::string red = kMachine;
    red.replace(red.find("#0000ff"), 7, "#ff0000");
    CHECK(f.Host->Svgs().Register("machine", red).Ok());
    f.Run();
    CHECK(f.Factory.OfWidth(40).size() == 2);
    CHECK(Near(f.Factory.LastOfWidth(40)->At(10, 10), 255, 0, 0, 255));

    // Removed: an empty space, reported again (it recovered in between).
    CHECK(f.Host->Svgs().Unregister("machine"));
    f.Run(2);
    CHECK(f.Count("no SVG source named 'machine'") == 2);
}

void InvalidValuesAreReportedOnceAndRecover()
{
    Fixture_t f;
    CHECK(f.Host->Svgs().Register("machine", kMachine).Ok());
    f.Add("v", R"~({"Type": "Svg", "Source": "machine", "Width": 40, "Elements": [
        {"Type": "SvgElement", "Id": "lamp", "Fill": "{Binding Lamp}"},
        {"Type": "SvgElement", "Id": "nothere", "Fill": "#ff0000"},
        {"Type": "Text", "Text": "not an element"}]})~");
    f.Model->Lamp = "nonsense";
    f.Run(3);
    CHECK(f.Count("invalid fill color 'nonsense'") == 1);
    CHECK(f.Count("no element with id 'nothere'") == 1);
    CHECK(f.Count("only hold SvgElement") == 1);
    CHECK(Near(f.Factory.LastOfWidth(40)->At(10, 10), 0, 0, 255, 255)); // The document's color.

    // The journal of the host (ui_diagnostics) has it too, with the view and the pointer of the control.
    bool journaled = false;
    for (const DiagnosticEntry_t &entry : f.Host->Diagnostics().Entries())
        journaled = journaled || (entry.ViewId == "v" && entry.Pointer == "/Content" && entry.Message.find("invalid fill color") != std::string::npos);
    CHECK(journaled);

    f.Model->Lamp = "#ff0000";
    f.Run();
    CHECK(Near(f.Factory.LastOfWidth(40)->At(10, 10), 255, 0, 0, 255));
    f.Model->Lamp = "nonsense";
    f.Run(2);
    CHECK(f.Count("invalid fill color 'nonsense'") == 2);
}

void RuntimeDocumentsBindAnyMember()
{
    Fixture_t f;
    CHECK(f.Host->Svgs().Register("machine", kMachine).Ok());
    const char *secret =
        R"~({"Type": "Svg", "DataContext": "{Binding ViewModel=Main}", "Source": "machine", "Elements": [{"Type": "SvgElement", "Id": "lamp", "Fill": "{Binding Secret}"}]})~";
    CHECK(f.Host->ViewStore().SetView("runtime", ViewLayer_e::Runtime, secret).Ok);
    const char *open =
        R"~({"Type": "Svg", "DataContext": "{Binding ViewModel=Main}", "Source": "machine", "Elements": [{"Type": "SvgElement", "Id": "lamp", "Fill": "{Binding Lamp}"}]})~";
    CHECK(f.Host->ViewStore().SetView("runtime", ViewLayer_e::Runtime, open).Ok);
    CHECK(f.Host->ViewStore().SetView("disk", ViewLayer_e::Disk, secret).Ok);

    // The view refuses what the control table refuses.
    CHECK(!f.Host->AddView("bad", R"~({"Type": "Svg"})~").Ok());
    CHECK(!f.Host->AddView("bad", R"~({"Type": "Svg", "Source": "machine", "Elements": [{"Type": "SvgElement"}]})~").Ok());
    CHECK(!f.Host->AddView("bad", R"~({"Type": "Svg", "Source": "{Binding Lamp}"})~").Ok());
}

void ImagesFollowTheStoreLifetime()
{
    Fixture_t f;
    f.Factory.LoadedAfter = 3; // The renderer loads the texture a few frames later: no new raster meanwhile.
    CHECK(f.Host->Svgs().Register("machine", kMachine).Ok());
    f.Add("v", R"~({"Type": "Svg", "Source": "machine", "Width": 40})~");
    f.Run(4);
    CHECK(f.Factory.Created.size() == 1);
    CHECK(f.Host->Svgs().RasterCount() == 1);

    // A renderer reset: the texture is made again from the same raster.
    f.Store.ReleaseResources();
    CHECK(f.Factory.Live == 0);
    f.Run();
    CHECK(f.Factory.Created.size() == 2);
    CHECK(f.Host->Svgs().RasterCount() == 1);
    CHECK(f.Host->Svgs().RasterBytes() == 40u * 20u * 8u);

    // A resize retires the raster: it keeps counting until the store deletes its texture in the next frame.
    f.Model->Width = 20.0f;
    f.Add("w", R"~({"Type": "Svg", "Source": "machine", "Width": "{Binding Width}"})~");
    f.Run();
    f.Model->Width = 30.0f;
    f.Run();
    f.Run();
    CHECK(f.Host->Svgs().RasterBytes() == 40u * 20u * 8u + 30u * 15u * 8u);

    // Destroying the views releases everything after the store's next frame.
    CHECK(f.Host->RemoveView("v"));
    CHECK(f.Host->RemoveView("w"));
    f.Run(2);
    CHECK(f.Factory.Live == 0);
    CHECK(f.Host->Svgs().RasterBytes() == 0);
}

// The texture ids of the fake renderer that the last frame drew (the draw data of ImGui stays valid until the next frame).
std::vector<uint64_t> DrawnSvgTextures(uint64_t firstId)
{
    std::vector<uint64_t> drawn;
    const ImDrawData *data = ImGui::GetDrawData();
    if (data == nullptr)
        return drawn;
    for (const ImDrawList *list : data->CmdLists)
    {
        for (const ImDrawCmd &command : list->CmdBuffer)
        {
            const uint64_t id = static_cast<uint64_t>(command.GetTexID());
            if (id >= firstId && command.ElemCount > 0)
                drawn.push_back(id);
        }
    }
    return drawn;
}

void ANewRasterNeverShowsAnEmptyFrame()
{
    Fixture_t f;
    f.Factory.LoadedAfter = 3;    // The renderer loads each texture a few frames after it was asked for.
    f.Factory.NextId      = 1000; // Apart from the ids the ImGui harness gives to its own textures.
    CHECK(f.Host->Svgs().Register("machine", kMachine).Ok());
    f.Add("v", R"~({"Type": "Svg", "Source": "machine", "Width": 40, "Elements": [{"Type": "SvgElement", "Id": "lamp", "Fill": "{Binding Lamp}"}]})~");
    f.Run(3);
    CHECK(DrawnSvgTextures(1000) == std::vector<uint64_t>{1000});

    // Each change makes a new raster whose texture is not loaded yet: the previous image stays on screen until it is.
    f.Model->Lamp = "#ff0000ff";
    f.Run();
    CHECK(f.Factory.Created.size() == 2);
    CHECK(DrawnSvgTextures(1000) == std::vector<uint64_t>{1000});
    f.Run();
    CHECK(DrawnSvgTextures(1000) == std::vector<uint64_t>{1000});
    f.Run();
    CHECK(DrawnSvgTextures(1000) == std::vector<uint64_t>{1001});

    // Changes faster than the renderer loads: the last loaded image stays until the newest one is ready.
    f.Model->Lamp = "#00ff00ff";
    f.Run();
    f.Model->Lamp = "#ffff00ff";
    f.Run();
    CHECK(DrawnSvgTextures(1000) == std::vector<uint64_t>{1001});
    f.Run(2);
    CHECK(DrawnSvgTextures(1000) == std::vector<uint64_t>{1003});

    // The images that were replaced are released by the store.
    f.Run(2);
    CHECK(f.Factory.Live == 1);
}

void TheBudgetIsSharedAndRecovers()
{
    SvgLimits_t limits;
    limits.MaxRasterBytes = 40 * 20 * 8 * 2; // Two rasters of 40x20.
    Fixture_t f(limits);
    CHECK(f.Host->Svgs().Register("machine", kMachine).Ok());
    f.Add("first", R"~({"Type": "StackPanel", "Children": [{"Type": "Svg", "Source": "machine", "Width": 40}, {"Type": "Svg", "Source": "machine", "Width": 40}]})~");
    f.Add("second", R"~({"Type": "Svg", "Source": "machine", "Width": 40})~");
    f.Run(3);
    CHECK(f.Factory.OfWidth(40).size() == 2);
    CHECK(f.Count("budget") == 1); // Once, although the bytes in use change while the other rasters settle.
    CHECK(f.Host->Svgs().RasterBytes() <= limits.MaxRasterBytes);

    CHECK(f.Host->RemoveView("first"));
    f.Run(3);
    CHECK(f.Factory.OfWidth(40).size() == 3); // The third instance recovered once the others were released.
}

void WithoutAStoreNothingIsDrawn()
{
    QueueFixture_t q;
    ImGuiTestContext_t context;
    UiHost_t host(q.Queue);
    CHECK(host.Svgs().ImageStore() == nullptr);
    CHECK(host.Svgs().Register("machine", kMachine).Ok());
    CHECK(host.AddView("v", R"~({"Type": "Window", "Name": "W", "Title": "T", "ShowWhen": "Always", "Content": {"Type": "Svg", "Source": "machine"}})~").Ok());
    context.RunFrame([&]() { host.Frame(); });
    context.RunFrame([&]() { host.Frame(); });
    CHECK(q.Count("no ImageStore_t") == 1);
}

// The example of runtime_reload: its SVG is accepted and its view loads and draws both instances, the bound one with its overrides.
void TheExampleLoads()
{
    Fixture_t f;
    auto read = [](const char *name)
    {
        std::ifstream file(std::string(OVERLAYUI_EXAMPLE_DIR) + "/" + name, std::ios::binary);
        std::ostringstream content;
        content << file.rdbuf();
        return content.str();
    };
    const SvgResult_t registered = f.Host->Svgs().Register("machine", read("svg/machine.svg"));
    if (!registered.Ok())
        std::fprintf(stderr, "    %s\n", registered.Message.c_str());
    CHECK(registered.Ok());

    struct Machine_t : ViewModel_t
    {
        Machine_t()
        {
            Property("LampColor", &LampColor);
            Property("LampOn", &LampOn);
            Property("Needle", &Needle);
            Property("Size", &Size);
            Property("FanOn", &FanOn);
            Property("Fan", &Fan);
        }
        std::string LampColor = "#ff0000ff";
        bool LampOn = true, FanOn = false;
        double Needle = -45.0, Size = 160.0, Fan = 0.0;
    };
    auto machine = std::make_shared<Machine_t>();
    CHECK(f.Host->ViewModels().Register("Machine", machine));
    // Loaded as a Disk document: every binding passes the exposure checks.
    const SetViewResult_t loaded = f.Host->ViewStore().SetView("Machine", ViewLayer_e::Disk, read("views/Machine.json"));
    for (const LoadError_t &error : loaded.Errors)
        std::fprintf(stderr, "    %s\n", error.ToString().c_str());
    CHECK(loaded.Ok);
    f.Run();
    // The plain instance: 160 wide (the slider's value), the document's lamp. The bound one fills the rest of the window, with the bound lamp.
    const Texture_t *plain = f.Factory.LastOfWidth(160);
    CHECK(plain != nullptr && plain->Height == 100);
    if (plain != nullptr)
        CHECK(Near(plain->At(28, 28), 0x3c, 0x8c, 0x3c, 255));
    CHECK(f.Factory.Created.size() == 2);
    const Texture_t *bound = nullptr;
    for (const Texture_t &texture : f.Factory.Created)
    {
        if (texture.Width != 160)
            bound = &texture;
    }
    CHECK(bound != nullptr && bound->Width > 300 && bound->Height > 200);
    if (bound != nullptr)
    {
        // Fitted and centered: the document (160 x 100) as wide or as tall as the box; its lamp (28, 28) has the bound color.
        const float scale = std::min(bound->Width / 160.0f, bound->Height / 100.0f);
        const float dx    = (bound->Width - 160.0f * scale) * 0.5f;
        const float dy    = (bound->Height - 100.0f * scale) * 0.5f;
        CHECK(Near(bound->At(static_cast<uint32_t>(dx + 28.0f * scale), static_cast<uint32_t>(dy + 28.0f * scale)), 255, 0, 0, 255));
    }
    CHECK(f.Errors.empty());
    for (const std::string &error : f.Errors)
        std::fprintf(stderr, "    %s\n", error.c_str());
}

// Width and Height -1: the SVG fills what is left of its window, follows the window when it is resized, and the document is fitted and centered.
void NegativeSizesFillTheContainer()
{
    Fixture_t f;
    CHECK(f.Host->Svgs().Register("machine", kMachine).Ok());
    f.Model->Width         = 300.0f;
    const std::string json = R"~({"Type": "Window", "Name": "W", "Title": "T", "ShowWhen": "Always", "DataContext": "{Binding ViewModel=Main}",
        "Width": "{Binding Width}", "Height": 400, "Content": {"Type": "Svg", "Source": "machine", "Width": -1, "Height": -1}})~";
    CHECK(f.Host->AddView("v", json).Ok());
    f.Run(2);
    CHECK(!f.Factory.Created.empty());
    if (f.Factory.Created.empty())
        return;
    const Texture_t first = f.Factory.Created.back();
    CHECK(first.Width > 250 && first.Width < 300); // The content width of a 300 wide window.
    CHECK(first.Height > 300 && first.Height < 400);
    // A 2:1 document in a taller box: centered vertically, transparent above, the lamp at the left of the middle row.
    CHECK(Near(first.At(first.Width / 4, 2), 0, 0, 0, 0));
    CHECK(Near(first.At(first.Width / 4, first.Height / 2), 0, 0, 255, 255));

    // The window grows: a new raster of the new size; the next frames reuse it.
    f.Model->Width = 500.0f;
    f.Run(2);
    const Texture_t wider = f.Factory.Created.back();
    CHECK(wider.Width > first.Width + 150);
    CHECK(wider.Height == first.Height);
    const size_t textures = f.Factory.Created.size();
    f.Run(3);
    CHECK(f.Factory.Created.size() == textures);

    // -N leaves N-1 pixels: 40 pixels narrower than the filling one.
    CHECK(f.Host->RemoveView("v"));
    std::string inset = json;
    inset.replace(inset.find(R"~("Width": -1)~"), 11, R"~("Width": -41)~");
    CHECK(f.Host->AddView("v", inset).Ok());
    f.Run(2);
    CHECK(f.Factory.Created.back().Width == wider.Width - 40);
}

} // namespace

int main()
{
    static const TestCase_t tests[] = {
        TEST_CASE(BoundOverridesFollowTheModelPerInstance),
        TEST_CASE(ButtonIconsAreSquareTintedAndReported),
        TEST_CASE(SizeAndFramebufferScale),
        TEST_CASE(SourcesMayComeLateBeReplacedAndRecover),
        TEST_CASE(InvalidValuesAreReportedOnceAndRecover),
        TEST_CASE(RuntimeDocumentsBindAnyMember),
        TEST_CASE(ImagesFollowTheStoreLifetime),
        TEST_CASE(ANewRasterNeverShowsAnEmptyFrame),
        TEST_CASE(TheBudgetIsSharedAndRecovers),
        TEST_CASE(WithoutAStoreNothingIsDrawn),
        TEST_CASE(TheExampleLoads),
        TEST_CASE(NegativeSizesFillTheContainer),
    };

    return RunTests("svg_control_test", tests);
}
