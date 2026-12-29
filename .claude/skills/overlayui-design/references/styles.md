# Style sheets and themes

The library's `README.md` ("Styles") has every detail; `ui_list_style_properties` lists every declaration with its type and limits.

## Sheet

An object of rules, `"selector": {declarations}`, kept in order:

```json
{
  "*":             { "Text": "#e6e6e6", "WindowBg": "#1b1d22f0", "FrameRounding": 4, "FramePadding": [8, 4] },
  "Button":        { "Button": "#2d4f8a", "ButtonHovered": "#3a63a8", "ButtonActive": "#244276" },
  "Button.danger": { "Button": "#8a2d2d", "ButtonHovered": "#a83a3a" },
  "Text, .muted":  { "Text": "rgba(200, 200, 200, 0.6)" },
  "#Send":         { "Opacity": 0.8 }
}
```

- **Selectors**: `*`, `Type`, `.class`, `Type.class`, `#Name`, comma separated lists. No descendant selector, no `:hover`.
- **Declarations**: the ImGui names without prefix. Every `ImGuiCol_` is a color (`Text`, `WindowBg`, `Button`, `FrameBg`, `Border`...);
  every `ImGuiStyleVar_` but `Alpha` a number or `[x, y]` (`WindowPadding`, `FramePadding`, `ItemSpacing`, `FrameRounding`...). Also
  `Opacity` (0 to 1, multiplied with the enclosing one), `Font` (a font the host registered, listed by `ui_list_style_properties`; an
  unknown font refuses the sheet) and `FontSize` (pixels).
- **Colors**: `#rgb`, `#rgba`, `#rrggbb`, `#rrggbbaa`, `rgb(r, g, b)`, `rgba(r, g, b, a)` (a from 0 to 1), `transparent`.
- Values are literals only; there are no variables.

## Where styles live

| Layer, low to high | Where | Changed with |
| --- | --- | --- |
| global sheet | the host's theme (`Styles.json` of the override folder) | `ui_set_styles`, `ui_clear_styles`, `ui_save_styles` |
| `Styles` of a view | a member of the root object, next to `Type` | `ui_set_view` / `ui_patch_view` |
| inline `Style` | a block of declarations on one control | `ui_set_view` / `ui_patch_view` |

A higher layer overrides the lower one declaration by declaration, whatever the specificity. Within a layer: `#Name` (100) > `.class`
(10) > `Type` (1) > `*` (0), then the **later rule wins**: keep the order of the rules when editing. Styles are inherited: a `Text` color
on a `Window` colors its whole content; a `Window` rule also sets the window's own `WindowBg`, `WindowPadding`, `WindowRounding`.

## Readability checklist of a theme

A theme that changes `Text` or the backgrounds must stay readable everywhere, not only in the windows you looked at:

- set the surfaces that pop up: `PopupBg` (combo lists, tooltips, menus), `Header` / `HeaderHovered` / `HeaderActive` (selection, hovered
  rows), `FrameBg` / `FrameBgHovered` / `FrameBgActive`, `ScrollbarBg` / `ScrollbarGrab*`, `TitleBg*`, `Tab*`, `TextDisabled`,
  `TextSelectedBg`, `Border`;
- set `InputTextCursor`: the caret has its own color (a light theme without it keeps a white caret on white fields);
- a `"Button": {"Text": ...}` rule colors the label only; the tooltip uses the enclosing window's colors, so `PopupBg` and the window's
  `Text` must contrast too;
- on screen, open a combo box, hover a control that has a tooltip, select a list row and type in a text box before calling it done.
