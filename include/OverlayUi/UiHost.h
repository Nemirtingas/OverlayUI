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

#pragma once

#include <OverlayUi/ControlRegistry.h>
#include <OverlayUi/Converter.h>
#include <OverlayUi/CustomRenderer.h>
#include <OverlayUi/Diagnostics.h>
#include <OverlayUi/Document.h>
#include <OverlayUi/HostPlatform.h>
#include <OverlayUi/ImGui.h>
#include <OverlayUi/Localization.h>
#include <OverlayUi/Style.h>
#include <OverlayUi/Svg.h>
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/View.h>
#include <OverlayUi/ViewStore.h>
#include <OverlayUi/ViewLoader.h>
#include <OverlayUi/ViewModel.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// UiHost_t: the engine of an overlay, in one object
// ------------------------------------------------
// A UiHost_t ties together what the host application needs to show declarative views: the registries (ViewModels, controls, converters), the views
// themselves, the "overlay is open" state, and the frame. The application creates one per life of its UI queue, registers its ViewModels and its controls, adds views, and calls
// Frame() from the render thread, once per rendered frame.
//
// Ownership and lifetime
// ----------------------
//  - The queue is borrowed: it must outlive the host. The host is created and destroyed in the queue (the thread holds its execution lock: a frame,
//    a pump, an inline task), like every object of the library. Destroying it destroys the views, then the registries; it never calls the platform
//    (the renderer it captured the inputs from may be gone: the adapter that detaches it closes the host first, see Close()).
//  - The platform (IHostPlatform_t) is borrowed too and must outlive the host. Null: a NullHostPlatform_t.
//  - The registries are owned by the host and handed out by reference: they live as long as it does. A ViewModel is held by whoever registers it (the
//    registry only keeps a weak pointer).
//
// Threads
// -------
// Every method runs in the UI queue, except RequestOpen(), RequestToggle() and IsOpenRequested(), which any thread may call (they only record a
// request, an atomic flag). Frame() takes the execution lock itself (EnterFrame, recursive: a caller that already holds a frame is fine) and is called
// by the render thread, inside an ImGui frame (between NewFrame and Render), with the ImGui context current. It is the only way the host draws.
//
// The frame
// ---------
//  1. EnterFrame, then RunPending(PendingBudget): the handlers posted since the last frame run first, so what they changed is drawn at once.
//  2. The ImGui settings are loaded the first time the host sees an ImGui context (the platform gives the path), see "Settings".
//  3. The requested open state is applied (see "Open"): the settings are saved when the overlay closes, then the platform is told, once.
//  4. The visible views are drawn, in the order they were added. A view is visible when its ShowWhen says so.
// A handler posted during a frame (by a control, a command) runs in the next frame, never in the one that posted it.
//
// Open
// ----
// "Open" means the overlay has the user's attention (the game's input is captured). It is a property of the host: the application asks (RequestOpen,
// RequestToggle: from a hotkey thread, an application callback...) and the *frame* applies it. IsOpen() is the applied state; IsOpenRequested() the asked one.
// IHostPlatform_t::OnOverlayOpenChanged is called once per effective change, in the frame (a request that changes nothing, or two that cancel out
// between two frames, call nothing). A view says when it is drawn with the view-level property `ShowWhen`:
//   "ShowWhen": "Always"        drawn every frame (notifications, FPS counter);
//   "ShowWhen": "OverlayOpen"   drawn only while the overlay is open (the default: a view that says nothing never covers the game unasked).
// ShowWhen is a member of the root object of the view's JSON, not a property of its root control (LoadOptions_t::ViewProperties).
//
// Settings
// --------
// When the platform gives a settings path, the host loads that ImGui settings file (window positions and sizes) in the first frame that runs with a
// given ImGui context, saves it when the overlay closes (and on SaveSettings()), and sets ImGui's IniFilename to null so that ImGui does not write it
// itself. A new context (the renderer was reset) is noticed by its address; the adapter that knows better calls OnImGuiContextChanged().
//
// Styles
// ------
// The host owns the fonts (Fonts(): names to ImFont*, given by the application) and the global style sheet (SetGlobalStyles: Style.h describes the format
// and the cascade). A view can have its own `Styles` (a view-level property, like ShowWhen) and its controls an inline `Style`. The global sheet is the
// lowest layer: replacing it (a hot reload) reaches the loaded views at their next frame (the frame hands it to every view it draws), nothing is reloaded.
// A sheet that names a font must be set after the font was registered.
//
// Runtime loading
// ---------------
//  - ViewStore() (ViewStore.h) replaces a view atomically, by layer (Embedded < Disk < Runtime): the state of the controls is kept across the
//    replacement (View_t::SaveState / RestoreState) and an invalid document leaves the displayed view unchanged.
//  - DiskViewSource_t (DiskViewSource.h) watches a folder: `<Id>.json` is the Disk layer of the view `<Id>`, `Styles.json` the global sheet.

namespace OverlayUi
{

// When a view is drawn.
enum class ShowWhen_e
{
    Always,
    OverlayOpen,
};

// "Always", "OverlayOpen". Never null.
const char *ToString(ShowWhen_e value) noexcept;

struct UiHostOptions_t
{
    // Borrowed; must outlive the host. Null: a NullHostPlatform_t.
    IHostPlatform_t *Platform = nullptr;

    // Limits of the documents the host reads, and how many errors the compilation of a view collects.
    LoadLimits_t Limits;
    size_t MaxErrors = 50;

    // How long Frame() runs the pending handlers (UiQueue_t::RunPending): at least one if there is one, then until the budget is spent.
    std::chrono::microseconds PendingBudget = std::chrono::milliseconds(2);

    // Register the controls (Window, StackPanel...) and the converters (Not, Format..., and Tr, the translated texts of Localization()) of the library.
    // A host that wants only its own turns them off.
    bool RegisterBuiltInControls   = true;
    bool RegisterBuiltInConverters = true;

    // The store that makes the textures of the `Svg` control (Svg.h). Borrowed; must outlive the host. Null: an `Svg` draws an empty space until
    // Svgs().SetImageStore() gives one.
    ImageStore_t *Images = nullptr;
    // The limits of the SVG sources and rasters of the host (Svgs()).
    SvgLimits_t SvgLimits;
};

enum class AddViewStatus_e
{
    Ok,
    InvalidId,   // Empty id.
    DuplicateId, // A view of this id exists (remove it first).
    Invalid,     // The document was refused: see Errors.
};

struct AddViewResult_t
{
    AddViewStatus_e Status = AddViewStatus_e::Invalid;
    std::vector<LoadError_t> Errors; // Status Invalid: every error, in document order, each with its JSON pointer.
    std::string Message;             // InvalidId, DuplicateId: what is wrong.
    View_t *View = nullptr;          // Status Ok: the view, owned by the host, valid until RemoveView or the end of the host.

    bool Ok() const { return Status == AddViewStatus_e::Ok; }

    // Empty when Ok. The message, or the errors one per line ("<pointer>: <message>").
    std::string ErrorText() const;
};

// What a frame did, for the application and the tests.
struct FrameStats_t
{
    size_t TasksRun       = 0; // Handlers run by the pump of the frame.
    size_t ViewsDrawn     = 0;
    bool OpenStateChanged = false; // The platform was called.
    bool Drawn            = false; // False when the frame did not draw (queue stopped, no ImGui context, nested frame).
};

class UiHost_t
{
  public:
    // UI queue only (asserted). `queue` must outlive the host.
    explicit UiHost_t(UiQueue_t &queue, UiHostOptions_t options = {});
    // UI queue only (asserted): not from inside Frame().
    ~UiHost_t();

    UiHost_t(const UiHost_t &)            = delete;
    UiHost_t &operator=(const UiHost_t &) = delete;

    UiQueue_t &Queue() const { return _Queue; }
    // Immutable document limits, safe to copy from any thread.
    LoadLimits_t LoadLimits() const { return _Options.Limits; }
    IHostPlatform_t &Platform() const { return *_Platform; }

    // ----- The registries ---------------------------------------------------------------------------------------------------------------

    ViewModelRegistry_t &ViewModels() { return _ViewModels; }
    ControlRegistry_t &Controls() { return _Controls; }
    ConverterRegistry_t &Converters() { return _Converters; }
    // The draw functions of the `Custom` control, resolved when a view is loaded (a view keeps the function it was loaded with).
    CustomRendererRegistry_t &CustomRenderers() { return _CustomRenderers; }
    // The fonts that style sheets may name (`"Font": "Small"`), resolved when a sheet or a view is loaded. The application registers its ImFont* here.
    FontRegistry_t &Fonts() { return _Fonts; }
    const FontRegistry_t &Fonts() const { return _Fonts; }
    // The SVG sources that `Svg` controls name (`"Source": "machine"`), registered by the application (Svg.h). A source may be registered or replaced
    // after the views that use it were loaded: they see it from their next frame.
    SvgLibrary_t &Svgs() { return _Svgs; }
    const SvgLibrary_t &Svgs() const { return _Svgs; }

    // The languages of the texts that `{Tr Key}` and the `Tr` converter show (Localization.h). The application gives the reference language, then
    // selects one; the views show the change at their next frame. The code of the application uses it too for the texts it builds (Tr, FormatDate).
    Localization_t &Localization() { return *_Localization; }
    const Localization_t &Localization() const { return *_Localization; }
    const ViewModelRegistry_t &ViewModels() const { return _ViewModels; }
    const ControlRegistry_t &Controls() const { return _Controls; }
    const ConverterRegistry_t &Converters() const { return _Converters; }
    const CustomRendererRegistry_t &CustomRenderers() const { return _CustomRenderers; }

    // The loader the host uses (its registries, its limits, ShowWhen as a view-level property). For the code that compiles a document itself.
    const ViewLoader_t &Loader() const { return _Loader; }

    // The clock of the platform.
    std::chrono::steady_clock::time_point Now() const;

    // ----- The global style sheet -----------------------------------------------------------------------------------------------------

    // Replaces the global style sheet (Style.h) with the one in `json` (the root object is the sheet, like the content of a `Styles.json`). All or nothing:
    // when the sheet is refused (syntax, an unknown property, an invalid color, a font that was not registered...) the errors are returned, each with its
    // JSON pointer, and the previous sheet stays. The loaded views use the new one from the next frame. UI queue.
    StyleSheetResult_t SetGlobalStyles(std::string_view json);
    // The same for a document that was parsed elsewhere.
    StyleSheetResult_t SetGlobalStyles(const DocValue_t &document);
    // No global sheet any more (the `Styles.json` of the disk was deleted).
    void ClearGlobalStyles();
    // The sheet in use; null when there is none.
    const std::shared_ptr<const StyleSheet_t> &GlobalStyles() const { return _GlobalStyles; }
    // The document of the sheet in use, as compact JSON (the members in their order); empty when there is none. For the tools that read and save it.
    const std::string &GlobalStylesSource() const { return _GlobalStylesSource; }

    // Layered replacements: any thread; the host and queue must outlive calls.
    Diagnostics_t &Diagnostics() { return _Diagnostics; }
    const Diagnostics_t &Diagnostics() const { return _Diagnostics; }
    // Called under the UI queue; snapshots own scalar values and omit borrowed values.
    std::vector<ViewDescription_t> DescribeViews() const;
    std::optional<ControlSnapshot_t> DumpViewTree(std::string_view id) const;
    ViewStore_t &ViewStore() { return _Store; }
    const ViewStore_t &ViewStore() const { return _Store; }

    // ----- The views --------------------------------------------------------------------------------------------------------------------

    // Loads a view and adds it. Not added (and the errors returned) when the id is empty or taken, when the document is refused (syntax, limits, the
    // property tables of the controls, ShowWhen), or when the code of the host throws while the controls are created: all or nothing. The view is
    // drawn from the next frame. The data context of the view is nothing: the root control picks its ViewModel with
    // `"DataContext": "{Binding ViewModel=Name}"` (View.h). Callable from inside Frame(), by a command for example: the view is first drawn in the next frame.
    AddViewResult_t AddView(std::string_view id, std::string_view json);
    // The same for a document that was parsed elsewhere (ParseJsonDocument may run on any thread).
    AddViewResult_t AddView(std::string_view id, const DocValue_t &document);

    // Destroys the view. False when there is none. Callable from inside Frame(), by a command of the view itself for example: the view is then
    // destroyed when the frame has finished drawing, and FindView already says it is gone.
    bool RemoveView(std::string_view id);

    // The view, or null. The pointer is valid until replacement, RemoveView or the end of the host: do not keep it across tasks.
    View_t *FindView(std::string_view id) const;

    // When the view is drawn; empty when there is no such view.
    std::optional<ShowWhen_e> GetShowWhen(std::string_view id) const;

    // The ids of the views, in the order they were added (their drawing order).
    std::vector<std::string> ViewIds() const;

    // ----- Open -----------------------------------------------------------------------------------------------------------------------------

    // Asks for the overlay to open or close. ANY THREAD. Only records the request: the next frame applies it (and calls the platform, once, when the
    // state changes). A request made while no frame runs stays pending.
    void RequestOpen(bool open);
    // Asks for the opposite of the state asked so far (two toggles between two frames cancel out). ANY THREAD.
    void RequestToggle();
    // The state asked for last. ANY THREAD.
    bool IsOpenRequested() const { return _OpenRequested.load(std::memory_order_acquire); }
    // The applied state: what the last frame decided. UI queue.
    bool IsOpen() const { return _IsOpen; }

    // Closes at once, without waiting for a frame: both the applied and the requested state become false and, when the overlay was open and
    // `notifyPlatform` is true, the platform is called once (OnOverlayOpenChanged(false)). For the adapter that loses its renderer while the overlay is
    // open: it closes the host *before* the renderer goes away so that the platform can still give the inputs back (it saves nothing: the ImGui
    // context may not be current; call SaveSettings() first when it is). UI queue.
    void Close(bool notifyPlatform);

    // ----- Frame ----------------------------------------------------------------------------------------------------------------------------

    // The frame (see the top of this file). Render thread, inside an ImGui frame. Draws nothing, and says so in the result, when the queue is stopped,
    // when called from inside a frame, or without an ImGui context (the handlers still ran).
    FrameStats_t Frame();

    // ----- ImGui settings -------------------------------------------------------------------------------------------------------------

    // Writes the ImGui settings to the file of the platform. True when written; false without path or without current ImGui context. UI queue, with the
    // context of the renderer current (the frame, or the callback of the hook that precedes the destruction of the context).
    bool SaveSettings();

    // The ImGui context changed or was recreated (the renderer was reset): the settings are loaded again by the next frame.
    void OnImGuiContextChanged();

  private:
    friend class ViewStore_t;

    struct ViewEntry_t
    {
        std::string Id;
        std::shared_ptr<View_t> View;
        ShowWhen_e ShowWhen = ShowWhen_e::OverlayOpen;
        bool Dead           = false; // Removed while the views were being drawn: destroyed when the loop ends.
    };

    struct Layer_t
    {
        std::shared_ptr<View_t> View;
        ShowWhen_e ShowWhen;
        std::string Source;
        DocValue_t Document;
        uint64_t Revision;
    };
    using Layers_t = std::array<std::optional<Layer_t>, 3>;
    AddViewResult_t _SetDocument(std::string_view id, ViewLayer_e layer, std::string_view json, const DocValue_t &document);
    bool _ClearLayer(std::string_view id, ViewLayer_e layer);
    std::optional<ViewSource_t> _Source(std::string_view id) const;
    AddViewResult_t _Add(std::string_view id, std::string_view json, const DocValue_t *document);
    ViewEntry_t *_FindEntry(std::string_view id) const;
    void _SweepDeadViews();
    bool _ApplyRequestedOpenState();
    void _EnsureSettings();
    std::string _SettingsPath() const;
    void _NotifyOpenChanged(bool open);

    UiQueue_t &_Queue;
    ViewStore_t _Store;
    Diagnostics_t _Diagnostics;
    UiHostOptions_t _Options;
    NullHostPlatform_t _NullPlatform;
    IHostPlatform_t *_Platform = nullptr;

    // Shared with the Tr converter, which a binding may keep alive.
    std::shared_ptr<Localization_t> _Localization;

    // The registries, in the order of their construction (the views are destroyed first).
    ViewModelRegistry_t _ViewModels;
    ControlRegistry_t _Controls;
    ConverterRegistry_t _Converters;
    CustomRendererRegistry_t _CustomRenderers;
    FontRegistry_t _Fonts;
    SvgLibrary_t _Svgs;
    ViewLoader_t _Loader;
    std::shared_ptr<const StyleSheet_t> _GlobalStyles; // Handed to every view drawn by the frame.
    std::string _GlobalStylesSource;

    // mutable: FindView hands out a non const pointer.
    mutable std::vector<ViewEntry_t> _Views;
    std::map<std::string, Layers_t, std::less<>> _Layers;
    uint64_t _NextLayerRevision = 0;

    std::atomic<bool> _OpenRequested{false};
    bool _IsOpen = false;

    bool _InFrame                = false;
    bool _Drawing                = false;
    bool _SweepNeeded            = false;
    const void *_SettingsContext = nullptr; // The ImGui context the settings were loaded for (compared, never dereferenced).
    int _SettingsFrame           = 0;       // Its frame count at that time: a lower one means a new context at the same address.
};

} // namespace OverlayUi
