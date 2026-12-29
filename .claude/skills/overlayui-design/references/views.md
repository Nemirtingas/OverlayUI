# The view document

`ui_list_controls` is authoritative for the controls and their properties; the library's `README.md` ("Controls and views", "Bindings
and converters") has every detail. This page is what a design needs.

## Shape

The root is a control, usually a `Window`. Next to its `Type`, two view-level members: `ShowWhen` (`"OverlayOpen"`, the default: drawn
only while the overlay is open; `"Always"`: every frame, for notifications or counters) and `Styles` (a style sheet for this view).

Base properties of every control: `Type`, `Name` (unique in the view; needed to keep the user's state across a replacement), `Class`
(classes separated by spaces), `Visible`, `DataContext`, `Style` (inline declarations, see styles.md).

```json
{
  "Type": "Window", "Name": "Scores", "Title": "Scores", "ShowWhen": "OverlayOpen", "Position": [40, 40], "Size": [360, 240],
  "DataContext": "{Binding ViewModel=Game}",
  "Styles": { ".muted": { "Text": "rgba(230, 230, 230, 0.6)" } },
  "Content": { "Type": "StackPanel", "Spacing": 6, "Children": [
    { "Type": "Text", "Text": "{Binding Score, Converter=Format, ConverterParameter='Score: {0}'}" },
    { "Type": "TextBox", "Name": "Nick", "Text": "{Binding Nickname, Mode=TwoWay}", "Hint": "Nickname" },
    { "Type": "Button", "Text": "Reset", "Class": "danger", "Command": "{Binding Reset}" },
    { "Type": "ListBox", "Items": "{Binding Players}", "Height": 120, "ItemTemplate": { "Type": "Text", "Text": "{Binding Name}" } },
    { "Type": "Text", "Class": "muted", "Text": "{Binding Players.Count, Converter=Format, ConverterParameter='{0} players'}" }
  ] }
}
```

## Controls

Containers and layout:

| Control | Main properties |
| --- | --- |
| `Window` | `Title`, `Closable` (writes `Visible`: bind it TwoWay), `Position` / `Size` (initial), `X` `Y` `Width` `Height` (bindable, applied on change), `Flags`, `KeepBehind`, `RememberPlacement` (false: bound geometry wins over saved placement), `ConstrainToViewport`, `Content` |
| `StackPanel` | `Orientation` (`Vertical`, `Horizontal`), `Spacing`, `Children` |
| `Grid` | `Columns` (`"120, 2*, *, Auto"`), `Borders`, `RowBackground`, `Children` (cells row by row) |
| `Group` | `Header`, `Width`, `Content` (titled frame) |
| `Card` | `Header`, `Width` (-1: available), `Height` (0: automatic), `Content` (padded rounded surface) |
| `ScrollViewer` | `Width`, `Height`, `Border`, `Horizontal`, `StickToBottom` (logs, chats), `Content` |
| `TabControl` / `TabItem` | `SelectedIndex` (TwoWay) / `Header`, `Closable`, `Content` |
| `Popup` | `IsOpen` (TwoWay), `Modal`, `Title`, `Closable`, `Flags`, `Content`; put it last in its parent |
| `ContextMenu` / `MenuItem` | `Content` (the target), `Menu` / `Header`, `Command`, `CommandParameter`, `Checked`, `Shortcut` |
| `Transition` | `Duration` (s, 0.18), `OffsetY`, `Content`: fades its content in when it appears |
| `ItemsControl`, `ListBox` | `Items` (bound list), `ItemTemplate`, `Orientation`, `ItemHeight`, `ClipThreshold` (0: draw only the visible elements of any vertical list); `ListBox`: `SelectedIndex` / `SelectedItem` (TwoWay), `DoubleClickCommand`, `Height` |

Simple controls (most also take `Enabled`, `Width` (-1 fills) and `Tooltip`; `ui_list_controls` says which):

| Control | Main properties |
| --- | --- |
| `Text` | `Text`, `Wrap` |
| `Button` | `Text`, `Command`, `CommandParameter`, `IsSelected` (navigation highlight), `Icon` (an SVG source of the host, drawn white-tinted in the text color; no `Text`: a square icon button); disabled while the command cannot run |
| `CheckBox`, `Toggle`, `RadioButton` | `Text`, `IsChecked` (TwoWay) |
| `TextBox`, `SearchBox` | `Text` (TwoWay), `Hint`, `ReadOnly`, `Password`, `MaxLength`, `SubmitCommand` (Enter, text as parameter), `ClearOnSubmit` |
| `MultilineTextBox` | `Text`, `ReadOnly`, `MaxLength`, `Height`, `WordWrap` |
| `ComboBox` | `Items` + `DisplayMember`, or `Options: "Low\|Medium\|High"`; `SelectedIndex` / `SelectedItem` (TwoWay) |
| `Slider` | `Value` (TwoWay), `Minimum`, `Maximum`, `Integer`, `Format` (`"%.2f"`) |
| `ProgressBar` | `Value`, `Minimum`, `Maximum`, `IsIndeterminate`, `Text`, `Height` |
| `Image` | `Source` (a bound image of the host), `Height` |
| `Avatar` | `Source` or `Text` (initial), `Size` (48), `Online` |
| `Svg` | `Source` (name of an SVG the host registered, never a path), `Height`, `Elements` (`SvgElement`: `Id`, `Fill`, `Stroke`, `Visible`, `TranslateX/Y`, `ScaleX/Y`, `Rotate`) |
| `Separator` | `Text` (no common properties) |
| `Spacer` | `Width`, `Height` (no common properties) |
| `Custom` | `Renderer` (a draw function of the host) and free properties, literal or bound |

A control that edits a value (`CheckBox`, `Toggle`, `RadioButton`, `TextBox`, `ComboBox`, `Slider`...) writes the model only with
`Mode=TwoWay`.

## Bindings

Short form: `"{Binding Path, Mode=OneWay|TwoWay|OneTime, Source=Self|Parent|Root, ViewModel=Name, Converter=..., ConverterParameter='...', Fallback='...'}"`.
Object form: `{"Binding": "Path", "Mode": "TwoWay", ...}`. A string starting with `{` must be a binding; `{{` escapes a literal brace.

- Paths: `A.B`, `Items[3].Title`, `Items.Count`, `.` (the element itself, in the template of a list of scalars); `""` is the data context.
- Sources: `Self` (the data context, default), `Parent` (the context it replaced, one level), `Root` (the view's), `ViewModel=Name`
  (a registered model, any depth).
- Converters: `Not`, `ToString`, `Format` (`{0}`, `{0:F2}`), `IsEmpty`, `IsNotEmpty`, `Equals` (with the parameter).
- An item template's data context is the element; reach the outer model with `ViewModel=Name` or `Source=Root`.
- A failed binding draws the `Fallback` (or nothing) and is reported in `ui_diagnostics`: check it after every change.

## Translated texts

When the host gives a language, write a key instead of a text (README "Localization"):

- `"{Tr Section.Key}"`: the text of the key.
- `"{Tr Section.Key, Path0, Path1}"`: `{0}`, `{1}` of the text are those paths, read from the data context.
- `"{Tr Section.Key, Count, Plurals=Count}"`: `Plurals=` chooses the variant (`=0`, `=1`, `Other`); without it, `Other`.
- `"{Binding Value, Converter=Tr, ConverterParameter='Section.Key.{0}'}"`: the value chooses the key (an enumeration). The value must be one name
  (letters, digits, `_`); `ConverterParameter` is required.

A key that no language has shows the key itself and is reported once. Add a new key to the reference language of the host.
