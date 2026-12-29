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

#include <OverlayUi/UiHost.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

// The models of the example. They hold the application's data and actions; the views (views/*.json) only describe how they look.

namespace Example
{

inline bool ReadFile(const std::filesystem::path &path, std::string &text)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    std::ostringstream content;
    content << file.rdbuf();
    text = content.str();
    return true;
}

// "Demo": what the main window shows. Every member is Public: a view loaded from the watched folder or typed in the editor (a document the
// application did not build in) may read and write them. A member left Internal is only reachable from the embedded views.
class DemoViewModel_t : public OverlayUi::ViewModel_t
{
  public:
    DemoViewModel_t()
    {
        Property("Count", &_Count);
        Property("Name", &_Name);
        Property("Volume", &_Volume);
        List("Items", &_Items);
        Command("Increment", [this](const OverlayUi::Value_t &) { ++_Count; });
        Command("Reset", [this](const OverlayUi::Value_t &) { _Count = 0; }, [this](const OverlayUi::Value_t &) { return _Count != 0; });
        Command("AddItem", [this](const OverlayUi::Value_t &text) { _Items.push_back(text.AsString()); }, [](const OverlayUi::Value_t &text) { return !text.AsString().empty(); });
    }

  private:
    int64_t _Count    = 0;
    std::string _Name = "OverlayUI";
    double _Volume    = 0.5;
    std::vector<std::string> _Items{"Edit views/Demo.json", "or type a view in the editor"};
};

// "Machine": what the SVG bindings window binds to the elements of the SVG source "machine" (views/Machine.json, svg/machine.svg). Public, like Demo.
class MachineViewModel_t : public OverlayUi::ViewModel_t
{
  public:
    MachineViewModel_t()
    {
        Property("LampColor", &_LampColor);
        Property("LampOn", &_LampOn);
        Property("Needle", &_Needle);
        Property("Size", &_Size);
        Property("FanOn", &_FanOn);
        Property("Fan", &_Fan);
    }

    // Each frame: the fan turns while FanOn (every change is a new raster of the bound instance only).
    void Tick(float seconds)
    {
        if (_FanOn)
            _Fan = std::fmod(_Fan + 180.0 * seconds, 360.0);
    }

  private:
    std::string _LampColor = "#f0c040ff";
    bool _LampOn           = true;
    double _Needle         = -45.0;
    double _Size           = 160.0;
    bool _FanOn            = false;
    double _Fan            = 0.0;
};

// "Themes": the style sheets of a folder, applied as the global sheet of the host while the views stay loaded.
class ThemesViewModel_t : public OverlayUi::ViewModel_t
{
  public:
    ThemesViewModel_t(OverlayUi::UiHost_t &host, std::filesystem::path directory)
        : _Host(host)
        , _Directory(std::move(directory))
    {
        List("Names", &_Names);
        Property("Selected", &_Selected);
        Property("Status", &_Status);
        Command("Apply", [this](const OverlayUi::Value_t &) { Apply(); }, [this](const OverlayUi::Value_t &) { return !_Selected.empty(); });
        Command("Rescan", [this](const OverlayUi::Value_t &) { Rescan(); });
        Command(
            "Clear",
            [this](const OverlayUi::Value_t &)
            {
                _Host.ClearGlobalStyles();
                _Status = "ImGui style";
            });
        Rescan();
    }

    // Lists the *.json of the folder.
    void Rescan()
    {
        _Names.clear();
        std::error_code error;
        for (const auto &entry : std::filesystem::directory_iterator(_Directory, error))
        {
            if (entry.path().extension() == ".json")
                _Names.push_back(entry.path().stem().string());
        }
        std::sort(_Names.begin(), _Names.end());
        if (std::find(_Names.begin(), _Names.end(), _Selected) == _Names.end())
            _Selected = _Names.empty() ? std::string() : _Names.front();
        if (_Selected.empty() || _Selected == _Names.front())
        {
            if (std::find(_Names.begin(), _Names.end(), "Dark") != _Names.end())
                _Selected = "Dark";
        }
        _Status = std::to_string(_Names.size()) + " theme(s) in " + _Directory.string();
    }

    // Reads the selected file again (an edited theme is picked up) and makes it the global sheet. A refused sheet keeps the current one.
    void Apply()
    {
        std::string text;
        if (!ReadFile(_Directory / (_Selected + ".json"), text))
        {
            _Status = "cannot read " + _Selected + ".json";
            return;
        }
        const OverlayUi::StyleSheetResult_t result = _Host.SetGlobalStyles(text);
        _Status                                    = result.Ok() ? "theme " + _Selected + " applied" : "theme " + _Selected + " refused:\n" + result.ErrorText();
    }

  private:
    OverlayUi::UiHost_t &_Host;
    std::filesystem::path _Directory;
    std::vector<std::string> _Names;
    std::string _Selected;
    std::string _Status;
};

// "Editor": replaces a view by a document typed at runtime (the Runtime layer), or saves it to the watched folder (the Disk layer, hot reloaded).
class EditorViewModel_t : public OverlayUi::ViewModel_t
{
  public:
    EditorViewModel_t(OverlayUi::UiHost_t &host, std::filesystem::path watchDirectory)
        : _Host(host)
        , _WatchDirectory(std::move(watchDirectory))
    {
        Property("ViewId", &_ViewId);
        Property("Source", &_Source);
        Property("Status", &_Status);
        Property("ActiveLayer", [this]() { return ActiveLayer(); });
        Command("Load", [this](const OverlayUi::Value_t &) { Load(); });
        Command("Apply", [this](const OverlayUi::Value_t &) { Apply(); });
        Command("Revert", [this](const OverlayUi::Value_t &) { Revert(); });
        Command("SaveToDisk", [this](const OverlayUi::Value_t &) { SaveToDisk(); });
        Command("RemoveFromDisk", [this](const OverlayUi::Value_t &) { RemoveFromDisk(); });
    }

    // The document of the view as it is displayed.
    void Load()
    {
        const auto source = _Host.ViewStore().GetViewSource(_ViewId);
        _Source           = source ? source->Text : std::string();
        _Status           = source ? "loaded " + _ViewId + " (" + ActiveLayer() + ")" : "no view " + _ViewId;
    }

    void Apply()
    {
        const OverlayUi::SetViewResult_t result = _Host.ViewStore().SetView(_ViewId, OverlayUi::ViewLayer_e::Runtime, _Source);
        if (result.Ok)
        {
            _Status = "applied to " + _ViewId + ": the controls were replaced, the models and what you typed were kept";
            return;
        }
        _Status = "refused, the displayed view is unchanged:";
        if (!result.Message.empty())
            _Status += "\n" + result.Message;
        for (const OverlayUi::LoadError_t &error : result.Errors)
            _Status += "\n" + error.ToString();
    }

    void Revert()
    {
        _Status = _Host.ViewStore().ClearView(_ViewId, OverlayUi::ViewLayer_e::Runtime) ? "runtime document removed: " + ActiveLayer() + " layer shown"
                                                                                        : "no runtime document for " + _ViewId;
    }

    void SaveToDisk()
    {
        std::error_code error;
        std::filesystem::create_directories(_WatchDirectory, error);
        std::ofstream file(_WatchDirectory / (_ViewId + ".json"), std::ios::binary | std::ios::trunc);
        file << _Source;
        _Status =
            file ? "saved to " + (_WatchDirectory / (_ViewId + ".json")).string() + ": the folder watcher loads it (Disk layer)" : "cannot write to " + _WatchDirectory.string();
    }

    void RemoveFromDisk()
    {
        std::error_code error;
        _Status = std::filesystem::remove(_WatchDirectory / (_ViewId + ".json"), error) ? "file removed: the watcher clears the Disk layer"
                                                                                        : "no " + _ViewId + ".json in the watched folder";
    }

  private:
    std::string ActiveLayer() const
    {
        for (const OverlayUi::ViewDescription_t &view : _Host.DescribeViews())
        {
            if (view.Id != _ViewId || !view.ActiveLayer)
                continue;
            switch (*view.ActiveLayer)
            {
                case OverlayUi::ViewLayer_e::Embedded: return "Embedded";
                case OverlayUi::ViewLayer_e::Disk: return "Disk";
                case OverlayUi::ViewLayer_e::Runtime: return "Runtime";
            }
        }
        return "none";
    }

    OverlayUi::UiHost_t &_Host;
    std::filesystem::path _WatchDirectory;
    std::string _ViewId = "Demo";
    std::string _Source;
    std::string _Status = "Load the displayed document, edit it, then Apply (or Save to disk).";
};

} // namespace Example
