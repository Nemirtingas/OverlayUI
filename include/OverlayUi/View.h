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

#include <OverlayUi/Control.h>
#include <OverlayUi/Document.h>
#include <OverlayUi/Style.h>
#include <OverlayUi/Value.h>
#include <OverlayUi/ViewModel.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// A view: a tree of controls loaded from one document (ViewLoader.h), with an id given by the host. It is drawn with a data context (usually a
// ViewModel) and the registry for the `ViewModel=Name` bindings. Created, drawn and destroyed in the UI queue (asserted).
//
// The data context of the view
// ----------------------------
// Draw(dataContext, registry) makes the binding context of the root: Self = Root = dataContext. When the root control sets a DataContext (for example
// "DataContext": "{Binding ViewModel=Inventory}"), it becomes both Self and Root for the whole view, so that `Source=Root` designates it in templates.

namespace OverlayUi
{

class ControlDesc_t;
class ViewLoader_t;

// The state of the named controls of a view, by Name (Control_t::SaveState).
using ViewState_t = std::map<std::string, ControlState_t, std::less<>>;

class View_t
{
  public:
    ~View_t();

    View_t(const View_t &)            = delete;
    View_t &operator=(const View_t &) = delete;

    const std::string &Id() const { return _Id; }
    Control_t &Root() const { return *_Root; }
    const ControlDesc_t &Description() const { return *_Description; }

    // The members of the root object declared as view properties (LoadOptions_t::ViewProperties).
    const std::vector<DocMember_t> &ViewProperties() const { return _ViewProperties; }
    const DocValue_t *FindViewProperty(std::string_view name) const;

    // The global style sheet of the host that this view is drawn with (Style.h): the lowest layer of the cascade, under the `Styles` of the view and the
    // `Style` of the controls. Shared, so that the sheet outlives the frames that use it. Null (the default): none. Replacing it (a hot reload of the
    // host's sheet) takes effect at the next Draw, without reloading the view: each control description resolves it again once. UiHost_t sets it
    // before it draws a view; a host that draws views itself calls it with its own sheet.
    void SetGlobalStyles(std::shared_ptr<const StyleSheet_t> sheet);
    const std::shared_ptr<const StyleSheet_t> &GlobalStyles() const { return _GlobalStyles; }

    // Draws the view. UI queue, inside an ImGui frame (between NewFrame and Render).
    void Draw(const Value_t &dataContext, const ViewModelRegistry_t *registry);

    // The tree with the current values (UI queue; the values are read again: use the snapshot in the same task).
    ControlSnapshot_t Snapshot(const Value_t &dataContext, const ViewModelRegistry_t *registry) const;
    bool IsVisible(const Value_t &dataContext, const ViewModelRegistry_t *registry) const;

    // The first control named `name` (template instances excluded). Null when absent.
    Control_t *FindByName(std::string_view name) const;

    // What the user changed in the named controls; restored into another view (a replacement of this one) by RestoreState: the controls are matched
    // by Name, those without a match are ignored.
    ViewState_t SaveState() const;
    void RestoreState(const ViewState_t &state);

  private:
    friend class ViewLoader_t;

    View_t(std::string id, std::shared_ptr<const ControlDesc_t> description, std::unique_ptr<Control_t> root, std::vector<DocMember_t> viewProperties);

    std::string _Id;
    std::shared_ptr<const ControlDesc_t> _Description;
    std::unique_ptr<Control_t> _Root;
    std::vector<DocMember_t> _ViewProperties;
    std::shared_ptr<const StyleSheet_t> _GlobalStyles;
};

} // namespace OverlayUi
