---
name: overlayui-design
description: Create, edit, theme and debug the views of a running OverlayUI host through its ui_* MCP tools (views, style sheets, ViewModels, diagnostics, saves). Use when asked to add or change an overlay window, restyle the overlay, read what a view or model shows, or find why a view is refused or empty. Not for C++ changes of the library (overlayui-dev).
metadata:
  version: "2"
---

# Designing OverlayUI views at runtime

An OverlayUI host draws **views**: JSON documents of controls bound to the application's **ViewModels** and styled by CSS-like **style
sheets**. The `ui_*` MCP tools read all of it, replace a view or the theme while the application runs, and save the result. The
`overlay_*` / `imgui_*` tools of InGameOverlay, served by the same MCP server, show the real frame. Tool results are JSONL: one record
per line, to read in full.

Load a reference only when the step needs it:

| File | Read it for |
| --- | --- |
| [references/tools.md](references/tools.md) | every `ui_*` tool: arguments, results, errors; the `overlay_*` / `imgui_*` tools used to check |
| [references/views.md](references/views.md) | the view document: controls, bindings, converters, a full example |
| [references/styles.md](references/styles.md) | style sheets: selectors, declarations, cascade, the readability checklist of a theme |

## 1. Know what you may do

The tool list of the server says it:

- only read tools (`ui_list_*`, `ui_get_*`, `ui_view_tree`, `ui_read_viewmodel`, `ui_diagnostics`): inspect only;
- `ui_set_view`, `ui_patch_view`, `ui_remove_view`, `ui_set_overlay_open`, `ui_set_styles`, `ui_patch_styles`, `ui_clear_styles`: runtime
  changes, lost at restart;
- `ui_save_view`, `ui_save_styles`: the changes can be written to the host's override folder;
- `overlay_*`, `imgui_*`: screenshots, ImGui windows and items, injected input.

A missing write tool means the host was started without that permission: tell the user, never work around it. No `ui_*` tool at all: the
MCP client is not connected to an OverlayUI host (InGameOverlay alone: skill `ingameoverlay-mcp`; connecting: the host's docs).

## 2. Discover before writing

1. `ui_list_views`: ids, layers (`Embedded` < `Disk` < `Runtime`, the highest is displayed), status, last error.
2. `ui_list_viewmodels`, then `ui_read_viewmodel {"name": ..., "path": ...}`: the members a view can bind, and their real values.
3. `ui_get_view {"id": ...}`: start from an existing view, it shows the conventions of the host. Read only what you need: `"depth": 1`
   for an outline of a big view, then `"name": ...` or `"pointer": ...` for one control. Keep the `revision` it answers.
4. `ui_list_controls`, `ui_get_styles` (`"selector"` for one rule), `ui_list_style_properties`: what a document and a sheet may contain.

## 3. Change a view

- New view or rewrite: `ui_set_view {"id": ..., "document": {...}}`.
- Change one control: `ui_patch_view {"id": ..., "name": "<Name>", "revision": <read>, "patch": [RFC 6902 ops relative to it]}`; with
  `pointer` instead of `name` for an unnamed node. `Revision mismatch`: read again, then patch.
- Refused: nothing changed. Fix exactly the listed `pointer`s and send again.
- A binding to a missing member is not a refusal: it shows in `ui_diagnostics` and `ui_view_tree`.
- Undo: `ui_remove_view {"id": ...}`; the Disk or Embedded version comes back.

State of **named** controls (typed text, selected tab, closed window) survives a replacement; models are never touched.

## 4. Check on screen

1. A view without `"ShowWhen": "Always"` is drawn only while the overlay is open: `ui_set_overlay_open {"open": true}`.
2. `overlay_wait_frames {"count": 5}`, then `ui_diagnostics` and `ui_view_tree {"id": ...}` (`lastDrawnFrame` -1: never drawn).
3. `overlay_screenshot` to look; `imgui_find` / `imgui_item` to click or type and check a command or a TwoWay binding end to end.

MCP input reaches ImGui only, not the application's own input hooks. Report what you verified on screen and what you did not.

## 5. Change the theme

Change some rules with `ui_patch_styles {"patch": [...]}` (`/Button/Button`, a new rule goes last); rewrite the theme with
`ui_get_styles`, then `ui_set_styles {"sheet": {...}}`. Refused: the current sheet stays. `ui_clear_styles` returns to the ImGui style. A view's `Styles` and a control's inline `Style` change with the view document. Before calling a theme done,
follow the checklist of [references/styles.md](references/styles.md): popups, tooltips, selection, text caret.

## 6. Keep it, only when the user asks

- `ui_get_paths {"id": ...}`: the override folder, whether the host loads and hot reloads it, `canSave`, the exact files.
- With `canSave`: `ui_save_view {"id": ...}` / `ui_save_styles {}` answer `pending: true`; call again with the same arguments until
  `saved: true` or an error.
- Otherwise write `viewFile` / `stylesFile` yourself if you can: picked up within a second with `hotReload`, at next start with only
  `loaded`, never without (say so).
- To ship a design in the product, give the developer the final `ui_get_view` document for the application's embedded views.
