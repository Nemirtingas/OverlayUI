# The MCP tools of an OverlayUI host

## Common rules of the `ui_*` tools

- **Results are JSONL**: one JSON record per line. A list gives one record per element, a single answer one record. Parse every line;
  never expect one JSON document for the whole result.
- Arguments are a JSON object; an unknown argument is refused (`Unknown argument: <key>`).
- Every tool accepts `offset` (>= 0) and `limit` (1 to the host's page size, 100 by default). To read a whole list, call again with
  `offset` increased by the number of records received, until fewer than `limit` records come back.
- Answers are capped (64 KB by default): `Response exceeds size limit` means a smaller `limit` or a narrower `path`.
- An error is returned as text. A refused document or sheet lists every error with its `pointer` (JSON pointer) and `message`, and
  nothing changed.
- The tools see every registered member of the models, like a view does.

## Read tools (always present)

| Tool | Arguments | Records |
| --- | --- | --- |
| `ui_list_views` | | one per view: `id`, `layers`, `active` (displayed layer), `status` (`displayed`, `hidden`, `error`), `lastError` |
| `ui_get_view` | `id`, `layer?` (`Embedded`, `Disk`, `Runtime`; default: the displayed one); for a part: `pointer?` or `name?`, `depth?` | one: `layer`, `revision`, then `source` (the whole document as a JSON **string**) or, for a part, `pointer` and `node` (an object) |
| `ui_view_tree` | `id` | one per control, parents first: `type`, `name`, `origin` (JSON pointer), `visible`, `depth`, `lastDrawnFrame` (-1: never drawn), `rect` (`x`, `y`, `width`, `height`), `properties` (`name`, `bound`, resolved `value`) |
| `ui_list_controls` | | one per control type, with its properties: the authoritative list of what a document may use |
| `ui_list_viewmodels` | | one per model: `name`, `members` (`name`, `type`, `readOnly`, `members` of list elements) |
| `ui_read_viewmodel` | `name`, `path?` (`Players[2].Name`, `Items.Count`) | the value at `path`: a scalar, a model's members or a list's elements, with `total` and `truncated` when the level was cut; `offset` / `limit` page that level |
| `ui_diagnostics` | | one per entry: `view`, `pointer`, `message`, `kind` (`load`, `binding`), `timestampMs` |
| `ui_get_styles` | `selector?` (exactly as written in the sheet: `Button.danger`, `Text, .muted`) | one: `sheet`, the global sheet in rule order, or `null` (the ImGui style); with `selector`: `selector`, `index` (position among the `count` rules), `rule` |
| `ui_list_style_properties` | | the style declarations (`name`, type, limits) and the registered `fonts` |
| `ui_get_paths` | `id?` | one: `directory` (`null`: the host has no override folder), `exists`, `loaded`, `hotReload`, `canSave`, `viewFile`, `stylesFile` |

Errors to expect: `View not found`, `View layer not found`, `ViewModel not found`, `Invalid path`, `Path unavailable` (the path does not
resolve now: a null element, an index out of range), `No control named ...`, `Several controls are named ...` (with their pointers),
`No member at pointer ...`, `No rule with selector ...` (with the selectors of the sheet).

### Reading a part of a view

- `pointer`: a JSON pointer (RFC 6901) into the document, `/Content/Children/2`; `""` is the root. The `origin` of `ui_view_tree`
  records and the `pointer` of errors and diagnostics are such pointers.
- `name`: the control whose `Name` is this (searched everywhere but in style blocks); the answer gives its `pointer`.
- `depth`: keeps that many levels of controls below the node; deeper controls become stubs `{"Type", "Name", "$pointer"}`. `depth: 1` on
  the root is a cheap outline of a big view; follow a `$pointer` to read that part. A stub is not a control: never send an outlined node
  back in a write.
- `Response exceeds size limit` on `ui_get_view`: read a part.

## Write tools (host option `AllowWrite`)

| Tool | Arguments | Effect |
| --- | --- | --- |
| `ui_set_view` | `id`, `document` (object), `revision?` | sets the Runtime layer, creating the view if the id is new; answers `ok: true` and the new `revision` |
| `ui_patch_view` | `id`, `patch` (array of RFC 6902 operations), `pointer?` or `name?`, `revision?` | applies the patch to the **displayed** document and sets the result as Runtime; answers `ok: true` and the new `revision` |
| `ui_remove_view` | `id` | removes the Runtime layer (`Runtime view not found or fallback invalid` when there is none) |
| `ui_set_overlay_open` | `open` (bool) | asks the host to open or close the overlay, applied at a next frame |
| `ui_set_styles` | `sheet` (object) | replaces the global sheet, all or nothing |
| `ui_patch_styles` | `patch` (RFC 6902 operations on the sheet) | changes some rules, all or nothing: `/Button/Button` is a declaration, `/Button.danger` a rule |
| `ui_clear_styles` | | removes the global sheet |

### Writing a part of a view

- With `pointer` or `name`, the `path` / `from` of each operation are relative to that node: `{"name": "Send", "patch": [{"op":
  "replace", "path": "/Text", "value": "Send now"}]}` touches the control named `Send` only, wherever it is. `""` is the node itself
  (`replace` it whole). Without them, paths start at the root: `/Content/Children/1/Text`, `/Styles/Button/Button`,
  `/Content/Children/-` (append).
- `revision` (from `ui_get_view`, or the answer of the previous write): the write is refused with `Revision mismatch` if the displayed
  document changed since (hot reload, another client); read again, then write. Use it whenever the patch relies on array indexes.
- A `test` operation guards a value: `{"op": "test", "path": "/Text", "value": "Go"}` first, and the patch fails if it differs.
- `Patch failed, nothing changed: ...`: an operation did not apply (missing member, failed `test`). Every write still recompiles the whole
  document, all or nothing; the errors point into the whole document.

In `ui_patch_styles`, an added rule goes **last** in the sheet, so it wins over the earlier rules of the same specificity; to place it
elsewhere, rebuild the sheet with `ui_set_styles`.

## Save tools (host options `AllowWrite` and `AllowSave`)

| Tool | Arguments | Effect |
| --- | --- | --- |
| `ui_save_view` | `id` | writes the Runtime document to `<override>/<id>.json`; once written it becomes the Disk layer and the Runtime layer is removed |
| `ui_save_styles` | | writes the global sheet to `<override>/Styles.json` |

Both are asynchronous: the first call answers `pending: true`; call again with the same arguments until `saved: true` or an error
(`Save in progress`: call again; `Runtime changed during save`: the view changed meanwhile, save again). `ui_save_view` needs a Runtime
layer (`Runtime view not found`), `ui_save_styles` a global sheet (`No global style sheet`).

## InGameOverlay tools used to check a design

Served next to the `ui_*` tools when the host runs on InGameOverlay. Full reference: skill `ingameoverlay-mcp` (InGameOverlay repository,
`.claude/skills/ingameoverlay-mcp/`).

| Tool | Use |
| --- | --- |
| `overlay_status` | renderer, `hook_state` (`Ready`), frame count, display size |
| `overlay_wait_frames {"count", "timeout_ms"?}` | let a change reach the screen |
| `overlay_screenshot {"include_overlay"?, "max_dimension"?}` | PNG of the window, scaled down: multiply its coordinates by `source_width / width` before clicking |
| `overlay_windows` | ImGui windows with position and size |
| `imgui_find {"query"?, "type"?, "window"?}` | locate an item by label, text or type; gives its `id` |
| `imgui_tree {"window"?}` | windows and items with type, value, rect and state |
| `imgui_item {"id" or "label", "action", ...}` | `click`, `set_text`, `set_value`, `check`, `open`... on an item |
| `imgui_window {"name", "action"}` | focus, move, resize, scroll, collapse, close a window |
| `overlay_mouse`, `overlay_key`, `overlay_text` | raw input, in display pixels |

The ImGui name of a view's window is `<Title>###<view id>/<Name or JSON pointer>`; find it with `overlay_windows`.
