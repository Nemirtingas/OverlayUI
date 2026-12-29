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

#include <OverlayUi/UiHost.h>
#include "DiagnosticsInternal.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace OverlayUi
{

namespace
{

constexpr std::string_view kShowWhenProperty = "ShowWhen";

// The queue is checked before anything else is constructed: the registries assert it too, but a message about the host is clearer.
UiQueue_t &CheckedQueue(UiQueue_t &queue)
{
    queue.AssertInUiThread();
    return queue;
}

LoadOptions_t MakeLoadOptions(const UiHostOptions_t &options, const CustomRendererRegistry_t *customRenderers, const FontRegistry_t *fonts, const SvgLibrary_t *svgs)
{
    LoadOptions_t load;
    load.CustomRenderers = customRenderers;
    load.Svgs            = svgs;
    load.Fonts           = fonts;
    load.Limits          = options.Limits;
    load.MaxErrors       = options.MaxErrors;
    // ShowWhen and the style sheet of the view are members of the root object that belong to the view, not to its root control.
    load.ViewProperties = {std::string(kShowWhenProperty), std::string(kViewStylesProperty)};
    return load;
}

// Reads the view-level property ShowWhen. Absent: OverlayOpen. A bad value fills `error`.
std::optional<ShowWhen_e> ReadShowWhen(const std::vector<DocMember_t> &properties, LoadError_t &error)
{
    for (const DocMember_t &member : properties)
    {
        if (member.Key != kShowWhenProperty)
            continue;

        if (member.Value.IsString())
        {
            if (member.Value.GetString() == "Always")
                return ShowWhen_e::Always;
            if (member.Value.GetString() == "OverlayOpen")
                return ShowWhen_e::OverlayOpen;
        }

        error.Kind    = LoadErrorKind_e::InvalidValue;
        error.Pointer = AppendPointer("", kShowWhenProperty);
        error.Message = "ShowWhen must be \"Always\" or \"OverlayOpen\"";
        return std::nullopt;
    }

    return ShowWhen_e::OverlayOpen;
}

} // namespace

const char *ToString(ShowWhen_e value) noexcept
{
    switch (value)
    {
        case ShowWhen_e::Always: return "Always";
        case ShowWhen_e::OverlayOpen: return "OverlayOpen";
    }
    return "Unknown";
}

std::string AddViewResult_t::ErrorText() const
{
    if (Ok())
        return {};

    if (!Message.empty())
        return Message;

    std::string text;
    for (const LoadError_t &error : Errors)
    {
        if (!text.empty())
            text.push_back('\n');
        text += error.ToString();
    }
    return text;
}

// ----- Life --------------------------------------------------------------------------------------------------------------------------------

UiHost_t::UiHost_t(UiQueue_t &queue, UiHostOptions_t options)
    : _Queue(CheckedQueue(queue))
    , _Store(*this)
    , _Options(std::move(options))
    , _Platform(_Options.Platform != nullptr ? _Options.Platform : &_NullPlatform)
    , _Localization(std::make_shared<Localization_t>())
    , _Controls(_Options.RegisterBuiltInControls)
    , _Converters(_Options.RegisterBuiltInConverters)
    , _Svgs(_Options.SvgLimits)
    , _Loader(_Controls, &_Converters, MakeLoadOptions(_Options, &_CustomRenderers, &_Fonts, &_Svgs))
{
    _Svgs.SetImageStore(_Options.Images);
    _Converters.SetLocalization(_Localization);

    if (_Options.RegisterBuiltInConverters)
    {
        // `{Tr Key}` and `Converter=Tr`: the converter keeps the localization alive as long as a binding keeps the converter.
        _Converters.Register("Tr",
                             [localization = _Localization](const Value_t &value, const Value_t &parameter) -> std::optional<Value_t>
                             {
                                 std::optional<std::string> text = localization->Convert(value, parameter);
                                 if (!text)
                                     return std::nullopt;
                                 return Value_t(std::move(*text));
                             });
    }
}

UiHost_t::~UiHost_t()
{
    // The views, the host's controls and the ViewModel registry are destroyed in the queue, like they were created. The platform is not called:
    // the renderer it works for may be gone (see Close()).
    AssertInAnyUiQueue();
    assert(!_InFrame && "UiHost_t destroyed from inside its own Frame()");
}

std::chrono::steady_clock::time_point UiHost_t::Now() const
{
    try
    {
        return _Platform->Now();
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
        return std::chrono::steady_clock::now();
    }
}

// ----- Styles ------------------------------------------------------------------------------------------------------------------------------

StyleSheetResult_t UiHost_t::SetGlobalStyles(std::string_view json)
{
    AssertInAnyUiQueue();

    DocumentResult_t read = ParseJsonDocument(json, _Options.Limits);
    if (!read.Ok)
    {
        StyleSheetResult_t result;
        result.Errors.push_back(std::move(read.Error));
        return result;
    }
    return SetGlobalStyles(read.Document);
}

StyleSheetResult_t UiHost_t::SetGlobalStyles(const DocValue_t &document)
{
    AssertInAnyUiQueue();

    StyleSheetResult_t result = StyleSheet_t::FromDocument(document, &_Fonts, {}, _Options.MaxErrors);
    if (result.Ok())
    {
        _GlobalStylesSource = document.ToJson();
        _GlobalStyles       = result.Sheet; // The views get it from the next frame.
    }
    return result;
}

void UiHost_t::ClearGlobalStyles()
{
    AssertInAnyUiQueue();

    _GlobalStyles.reset();
    _GlobalStylesSource.clear();
}

// ----- Views -------------------------------------------------------------------------------------------------------------------------------

AddViewResult_t UiHost_t::AddView(std::string_view id, std::string_view json)
{
    auto result = _Add(id, json, nullptr);
    for (const auto &error : result.Errors)
        _Diagnostics.Record(DiagnosticKind_e::Load, std::string(id), error.Pointer, error.Message);
    return result;
}

AddViewResult_t UiHost_t::AddView(std::string_view id, const DocValue_t &document)
{
    auto result = _Add(id, {}, &document);
    for (const auto &error : result.Errors)
        _Diagnostics.Record(DiagnosticKind_e::Load, std::string(id), error.Pointer, error.Message);
    return result;
}

AddViewResult_t UiHost_t::_Add(std::string_view id, std::string_view json, const DocValue_t *document)
{
    AssertInAnyUiQueue();

    AddViewResult_t result;

    if (id.empty())
    {
        result.Status  = AddViewStatus_e::InvalidId;
        result.Message = "the id of a view cannot be empty";
        return result;
    }

    if (_FindEntry(id) != nullptr)
    {
        result.Status  = AddViewStatus_e::DuplicateId;
        result.Message = "a view with the id \"" + std::string(id) + "\" already exists";
        return result;
    }

    // 1. Syntax (any thread in principle, here in the queue for the text form).
    DocValue_t parsed;
    if (document == nullptr)
    {
        DocumentResult_t read = ParseJsonDocument(json, _Options.Limits);
        if (!read.Ok)
        {
            result.Status = AddViewStatus_e::Invalid;
            result.Errors.push_back(std::move(read.Error));
            return result;
        }
        parsed   = std::move(read.Document);
        document = &parsed;
    }

    return _SetDocument(id, ViewLayer_e::Embedded, json, *document);
}

AddViewResult_t UiHost_t::_SetDocument(std::string_view id, ViewLayer_e layer, std::string_view json, const DocValue_t &document)
{
    AssertInAnyUiQueue();
    AddViewResult_t result;
    if (id.empty() || static_cast<unsigned>(layer) > 2)
    {
        result.Status  = AddViewStatus_e::InvalidId;
        result.Message = "invalid view id or layer";
        return result;
    }
    // 2. Compilation, then the view-level properties, before any control of the host is created.
    CompiledView_t compiled = _Loader.Compile(document);
    if (!compiled.Ok)
    {
        result.Status = AddViewStatus_e::Invalid;
        result.Errors = std::move(compiled.Errors);
        return result;
    }

    LoadError_t showWhenError;
    const std::optional<ShowWhen_e> showWhen = ReadShowWhen(compiled.ViewProperties, showWhenError);
    if (!showWhen)
    {
        result.Status = AddViewStatus_e::Invalid;
        result.Errors.push_back(std::move(showWhenError));
        return result;
    }

    // 3. The controls.
    ViewLoadResult_t loaded = _Loader.Instantiate(std::string(id), compiled);
    if (!loaded.Ok())
    {
        result.Status = AddViewStatus_e::Invalid;
        result.Errors = std::move(loaded.Errors);
        return result;
    }

    auto view          = std::shared_ptr<View_t>(std::move(loaded.View));
    auto it            = _Layers.find(id);
    const auto index   = static_cast<size_t>(layer);
    ViewEntry_t *entry = _FindEntry(id);
    int active         = -1;
    if (it != _Layers.end())
        for (int i = 2; i >= 0; --i)
        {
            if (it->second[static_cast<size_t>(i)])
            {
                active = i;
                break;
            }
        }

    // Prepare all potentially throwing work before publishing the candidate.
    Layer_t candidate{view, *showWhen, std::string(json), document, ++_NextLayerRevision};
    if (entry && static_cast<int>(index) >= active)
        view->RestoreState(entry->View->SaveState());
    if (it == _Layers.end())
        it = _Layers.emplace(std::string(id), Layers_t{}).first;
    if (!entry)
    {
        ViewEntry_t added;
        added.Id       = std::string(id);
        added.View     = view;
        added.ShowWhen = *showWhen;
        _Views.push_back(std::move(added));
        entry = &_Views.back();
    }
    else if (static_cast<int>(index) >= active)
    {
        entry->View     = view;
        entry->ShowWhen = *showWhen;
    }
    it->second[index] = std::move(candidate);
    result.Status     = AddViewStatus_e::Ok;
    result.View       = entry->View.get();
    return result;
}

bool UiHost_t::RemoveView(std::string_view id)
{
    AssertInAnyUiQueue();

    for (size_t index = 0; index < _Views.size(); ++index)
    {
        ViewEntry_t &entry = _Views[index];
        if (entry.Dead || entry.Id != id)
            continue;

        _Layers.erase(std::string(id));
        if (_Drawing)
        {
            // A command of a view removed its own view (or another one) in the middle of the drawing: the controls are running. Destroyed afterwards.
            entry.Dead   = true;
            _SweepNeeded = true;
        }
        else
        {
            _Views.erase(_Views.begin() + static_cast<std::ptrdiff_t>(index));
        }
        return true;
    }

    return false;
}

bool UiHost_t::_ClearLayer(std::string_view id, ViewLayer_e layer)
{
    AssertInAnyUiQueue();
    if (static_cast<unsigned>(layer) > 2)
        return false;
    auto it = _Layers.find(id);
    if (it == _Layers.end() || !it->second[static_cast<size_t>(layer)])
        return false;
    int active = -1;
    int next   = -1;
    for (int i = 2; i >= 0; --i)
    {
        if (!it->second[static_cast<size_t>(i)])
            continue;
        if (active < 0)
            active = i;
        if (i != static_cast<int>(layer) && next < 0)
            next = i;
    }
    ViewEntry_t *entry = _FindEntry(id);
    if (active == static_cast<int>(layer) && next >= 0 && entry)
    {
        auto &replacement       = *it->second[static_cast<size_t>(next)];
        CompiledView_t compiled = _Loader.Compile(replacement.Document);
        if (!compiled.Ok)
            return false;
        ViewLoadResult_t loaded = _Loader.Instantiate(std::string(id), compiled);
        if (!loaded.Ok())
            return false;
        auto fresh = std::shared_ptr<View_t>(std::move(loaded.View));
        fresh->RestoreState(entry->View->SaveState());
        replacement.View = fresh;
        entry->View      = std::move(fresh);
        entry->ShowWhen  = replacement.ShowWhen;
    }
    if (next < 0)
        return RemoveView(id);
    it->second[static_cast<size_t>(layer)].reset();
    return true;
}

std::optional<ViewSource_t> UiHost_t::_Source(std::string_view id) const
{
    AssertInAnyUiQueue();
    auto it = _Layers.find(id);
    if (it == _Layers.end())
        return {};
    for (int i = 2; i >= 0; --i)
        if (it->second[static_cast<size_t>(i)])
            return ViewSource_t{static_cast<ViewLayer_e>(i), it->second[static_cast<size_t>(i)]->Source, it->second[static_cast<size_t>(i)]->Revision};
    return {};
}

UiHost_t::ViewEntry_t *UiHost_t::_FindEntry(std::string_view id) const
{
    for (ViewEntry_t &entry : _Views)
    {
        if (!entry.Dead && entry.Id == id)
            return &entry;
    }
    return nullptr;
}

View_t *UiHost_t::FindView(std::string_view id) const
{
    AssertInAnyUiQueue();

    const ViewEntry_t *entry = _FindEntry(id);
    return entry != nullptr ? entry->View.get() : nullptr;
}

std::optional<ShowWhen_e> UiHost_t::GetShowWhen(std::string_view id) const
{
    AssertInAnyUiQueue();

    const ViewEntry_t *entry = _FindEntry(id);
    if (entry == nullptr)
        return std::nullopt;
    return entry->ShowWhen;
}

std::vector<std::string> UiHost_t::ViewIds() const
{
    AssertInAnyUiQueue();

    std::vector<std::string> ids;
    for (const ViewEntry_t &entry : _Views)
    {
        if (!entry.Dead)
            ids.push_back(entry.Id);
    }
    return ids;
}

void UiHost_t::_SweepDeadViews()
{
    _SweepNeeded = false;
    _Views.erase(std::remove_if(_Views.begin(), _Views.end(), [](const ViewEntry_t &entry) { return entry.Dead; }), _Views.end());
}

// ----- Open --------------------------------------------------------------------------------------------------------------------------------

void UiHost_t::RequestOpen(bool open)
{
    _OpenRequested.store(open, std::memory_order_release);
}

void UiHost_t::RequestToggle()
{
    bool expected = _OpenRequested.load(std::memory_order_acquire);
    while (!_OpenRequested.compare_exchange_weak(expected, !expected, std::memory_order_acq_rel, std::memory_order_acquire))
    {
    }
}

void UiHost_t::Close(bool notifyPlatform)
{
    AssertInAnyUiQueue();

    _OpenRequested.store(false, std::memory_order_release);

    if (!_IsOpen)
        return;

    _IsOpen = false;
    if (notifyPlatform)
        _NotifyOpenChanged(false);
}

bool UiHost_t::_ApplyRequestedOpenState()
{
    const bool requested = _OpenRequested.load(std::memory_order_acquire);
    if (requested == _IsOpen)
        return false;

    // Closing: the positions of the windows are saved while the overlay is still the one that moved them (as the overlay always did).
    if (!requested)
        SaveSettings();

    _IsOpen = requested;
    _NotifyOpenChanged(requested);
    return true;
}

void UiHost_t::_NotifyOpenChanged(bool open)
{
    try
    {
        _Platform->OnOverlayOpenChanged(open);
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
    }
}

// ----- Settings ----------------------------------------------------------------------------------------------------------------------------

std::string UiHost_t::_SettingsPath() const
{
    try
    {
        return _Platform->GetSettingsPath();
    }
    catch (...)
    {
        Details::ReportCurrentUiException();
        return {};
    }
}

void UiHost_t::_EnsureSettings()
{
    const void *context = ImGui::GetCurrentContext();
    const int frame     = ImGui::GetFrameCount();

    // A lower frame count than the one seen with this address: the context was destroyed and another one created at the same address.
    if (context == _SettingsContext && frame >= _SettingsFrame)
    {
        _SettingsFrame = frame;
        return;
    }

    _SettingsContext = context;
    _SettingsFrame   = frame;

    const std::string path = _SettingsPath();
    if (path.empty())
        return;

    ImGui::GetIO().IniFilename = nullptr;
    ImGui::LoadIniSettingsFromDisk(path.c_str());
}

bool UiHost_t::SaveSettings()
{
    AssertInAnyUiQueue();

    if (ImGui::GetCurrentContext() == nullptr)
        return false;

    const std::string path = _SettingsPath();
    if (path.empty())
        return false;

    ImGui::SaveIniSettingsToDisk(path.c_str());
    return true;
}

void UiHost_t::OnImGuiContextChanged()
{
    AssertInAnyUiQueue();

    _SettingsContext = nullptr;
}

// ----- Frame -------------------------------------------------------------------------------------------------------------------------------

namespace
{
void CleanSnapshot(ControlSnapshot_t &node)
{
    for (auto &property : node.Properties)
    {
        const auto type = property.Value.Type();
        if (type == ValueType_e::List || type == ValueType_e::ViewModel || type == ValueType_e::Command || type == ValueType_e::Image)
            property.Value = Value_t();
    }
    for (auto &child : node.Children)
        CleanSnapshot(child);
}

} // namespace
std::vector<ViewDescription_t> UiHost_t::DescribeViews() const
{
    AssertInAnyUiQueue();
    std::vector<ViewDescription_t> result;
    const auto errors = _Diagnostics.LastErrors();
    for (const auto &pair : _Layers)
    {
        ViewDescription_t item;
        item.Id = pair.first;
        for (size_t i = 0; i < pair.second.size(); ++i)
            if (pair.second[i])
            {
                item.ActiveLayer = static_cast<ViewLayer_e>(i);
                item.Layers.push_back(*item.ActiveLayer);
            }
        const auto *entry = _FindEntry(pair.first);
        if (entry && !entry->Dead && (entry->ShowWhen == ShowWhen_e::Always || _IsOpen) && entry->View->IsVisible(Value_t(), &_ViewModels))
            item.Status = ViewStatus_e::Displayed;
        for (auto it = errors.rbegin(); it != errors.rend(); ++it)
            if (it->ViewId == pair.first)
            {
                item.LastError = *it;
                break;
            }
        result.push_back(std::move(item));
    }
    for (const auto &error : errors)
    {
        auto found = std::find_if(result.begin(), result.end(), [&](const ViewDescription_t &item) { return item.Id == error.ViewId; });
        if (found == result.end())
        {
            ViewDescription_t item;
            item.Id        = error.ViewId;
            item.Status    = ViewStatus_e::Error;
            item.LastError = error;
            result.push_back(std::move(item));
        }
        else if (!found->ActiveLayer)
        {
            found->LastError = error;
        }
    }
    return result;
}
std::optional<ControlSnapshot_t> UiHost_t::DumpViewTree(std::string_view id) const
{
    AssertInAnyUiQueue();
    const auto *entry = _FindEntry(id);
    if (!entry || entry->Dead)
        return std::nullopt;
    auto snapshot = entry->View->Snapshot(Value_t(), &_ViewModels);
    CleanSnapshot(snapshot);
    return snapshot;
}

FrameStats_t UiHost_t::Frame()
{
    FrameStats_t stats;

    // Takes the execution lock for the whole frame (recursive for a caller that already holds it).
    FrameScope_t scope = _Queue.EnterFrame();

    if (_InFrame)
    {
        ReportUiError("UiHost_t::Frame: called from inside a frame");
        return stats;
    }

    if (_Queue.IsStopped())
        return stats;

    struct InFrameGuard_t
    {
        explicit InFrameGuard_t(bool &flag)
            : Flag(flag)
        {
            Flag = true;
        }
        ~InFrameGuard_t() { Flag = false; }
        bool &Flag;
    } inFrame(_InFrame);

    // 1. The handlers posted since the last frame: what they change is drawn now.
    stats.TasksRun = _Queue.RunPending(_Options.PendingBudget);

    if (ImGui::GetCurrentContext() == nullptr)
    {
        ReportUiError("UiHost_t::Frame: no current ImGui context, nothing drawn");
        return stats;
    }

    // 2. and 3. The settings, then the open state asked for.
    _EnsureSettings();
    stats.OpenStateChanged = _ApplyRequestedOpenState();

    // 4. The views. Only those that existed at the start are visited: a view added by a command is first drawn next frame. A view removed by a command
    // is skipped from then on and destroyed when the loop is over.
    const bool open    = _IsOpen;
    const size_t count = _Views.size();

    _Drawing = true;
    for (size_t index = 0; index < count; ++index)
    {
        const ViewEntry_t &entry = _Views[index];
        if (entry.Dead || (entry.ShowWhen == ShowWhen_e::OverlayOpen && !open))
            continue;

        std::shared_ptr<View_t> view = entry.View; // A command may replace this very view.
        try
        {
            // The global sheet in use now (it may have changed since the last frame, by a handler or a hot reload): the controls resolve it again once.
            if (view->GlobalStyles() != _GlobalStyles)
                view->SetGlobalStyles(_GlobalStyles);
            Details::DiagnosticScope diagnosticScope(_Diagnostics, view->Id());
            view->Draw(Value_t(), &_ViewModels);
        }
        catch (...)
        {
            Details::ReportCurrentUiException();
        }
        ++stats.ViewsDrawn;
    }
    _Drawing = false;

    if (_SweepNeeded)
        _SweepDeadViews();

    stats.Drawn = true;
    return stats;
}

} // namespace OverlayUi
