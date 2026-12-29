# OverlayUI

Declarative UI engine for Dear ImGui overlays: views written in JSON, bound to the application's models (ViewModels), styled with CSS-like sheets,
and replaced while the application runs (hot reload from a folder, documents loaded by code).

C++17 with the standard library; `overlay_ui` is a static library. nlohmann-json and LunaSVG (with plutovg, for the `Svg` control) are private
dependencies (sources only, never in a public header).
No exception goes to the host: errors are values (statuses, error lists) or reports to the error callback of the queue.

The only other dependency is Dear ImGui, which [InGameOverlay](https://github.com/Nemirtingas/ingame_overlay)
provides by default, together with the renderer hook of the optional adapter (`OverlayUi/InGameOverlay/Adapter.h`). An application that has its own
ImGui target can use it instead.

## Building

The packages (`lunasvg`, which brings `plutovg`, and `nlohmann-json`) come from vcpkg: `vcpkg.json` is the manifest of the standalone build, with a
fixed `builtin-baseline` (LunaSVG 3.5.0, plutovg 1.3.3) so that every machine resolves the same versions. Use the vcpkg toolchain and a triplet with
the static MSVC runtime (`x64-windows-static`) for the configure, the build, the install and the consumers alike:

```sh
git clone --recursive git@github.com:Nemirtingas/OverlayUI.git
cmake -S OverlayUI -B build -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows-static \
      -DCMAKE_PREFIX_PATH="<InGameOverlay prefix>"
cmake --build build --config Release
cmake --install build --config Release --prefix <install prefix>
```

| Option | Default | Effect |
| --- | --- | --- |
| `OVERLAYUI_IMGUI_TARGET` | `Nemirtingas::InGameOverlay` | The target that provides Dear ImGui. The default finds the installed InGameOverlay package. |
| `OVERLAYUI_WITH_INGAMEOVERLAY` | ON with InGameOverlay | Builds the InGameOverlay adapter and the MCP binding. |
| `OVERLAYUI_INGAMEOVERLAY_INCLUDE_DIR` | | The InGameOverlay headers, for the adapter, when there is no `Nemirtingas::InGameOverlay` target. |
| `OVERLAYUI_BUILD_TESTS` | OFF | Builds the tests (see `tests/README.md`). |
| `OVERLAYUI_BUILD_EXAMPLES` | OFF | Builds the examples (see `examples/`). |
| `OVERLAYUI_BUNDLED_IMGUI` | ON with tests or examples | Builds Dear ImGui from the `deps/ingame_overlay` submodule instead of using InGameOverlay: no installed package and no renderer hook needed. |
| `OVERLAYUI_ASAN` | OFF | AddressSanitizer for the library, the tests and the examples. |
| `OVERLAYUI_INSTALL` | ON when top level with InGameOverlay | Install rules and the `OverlayUI` CMake package. |
| `OVERLAYUI_EMBED_VIEWS_TOOL` | | A prebuilt `overlay_ui_embed_views_tool` for the build machine (cross builds, see "Embedded views"). |

The tests and the examples only need the submodule and the vcpkg packages of the manifest:

```sh
git submodule update --init --recursive
cmake -S . -B build/dev -DOVERLAYUI_BUILD_TESTS=ON -DOVERLAYUI_BUILD_EXAMPLES=ON \
      -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows-static
cmake --build build/dev --config Release
ctest --test-dir build/dev -C Release --output-on-failure
```

The library and its tools use the static MSVC runtime (`/MT`, `/MTd`): match it in InGameOverlay and in the application. With MSVC every target of
OverlayUI is compiled with `/MP` (the sources of a target in parallel); the targets of a parent project are not affected.

## Using the library in an application

**Installed package.** `find_package(OverlayUI CONFIG REQUIRED)` finds InGameOverlay, nlohmann-json, lunasvg (and through it plutovg) and Threads, defines `Nemirtingas::OverlayUi`,
the `overlay_ui_embed_views` function (with the installed tool) and `OVERLAYUI_DIAGNOSTICS_VIEW` (the diagnostics view of the library):

```cmake
find_package(OverlayUI CONFIG REQUIRED)
target_link_libraries(my_application PRIVATE Nemirtingas::OverlayUi)
overlay_ui_embed_views(my_application ${my_views} "${OVERLAYUI_DIAGNOSTICS_VIEW}")
```

**Sub-project.** Add the directory to the application's build; targets the application already declares (`Nemirtingas::InGameOverlay`,
`nlohmann_json::nlohmann_json`, `lunasvg::lunasvg`) are reused, the others are looked up as packages. The `vcpkg.json` of OverlayUI is then ignored:
the embedding project controls its own manifest, baseline, toolchain and triplet, and must provide `lunasvg` (with `plutovg`) and `nlohmann-json`
compatible with them (the versions of the baseline above are the ones tested):

```cmake
add_subdirectory(path/to/OverlayUI OverlayUI)
target_link_libraries(my_application PRIVATE Nemirtingas::OverlayUi)
```

`examples/standalone` is a complete consumer of either form: it loads a JSON view, registers an application-owned model and verifies its resolved
binding, and rasterizes a registered SVG with an element override, without starting a renderer. Configured on its own (`cmake -S examples/standalone
-B build/standalone -DCMAKE_PREFIX_PATH=... -DCMAKE_TOOLCHAIN_FILE=...`) it uses the installed package, and its own `vcpkg.json` for the dependencies.

**Without InGameOverlay.** Create an ImGui target, set `OVERLAYUI_IMGUI_TARGET` to its name and `OVERLAYUI_WITH_INGAMEOVERLAY=OFF` before
`add_subdirectory`. That target must publish `OVERLAYUI_IMGUI_HEADER` (the include path of its `imgui.h`, `<imgui.h>` for instance) and a compatible ImGui
configuration. A visible UI then needs the application's ImGui frame and renderer backend (`examples/runtime_reload` does that with Win32 and
Direct3D 11). Image resources, input policy, logging and the other application services go through the generic public interfaces and callbacks.

Application models belong to the application, not to this library: the library knows views, bindings and controls, nothing of what they show.

## Headers

| Header | Role |
| --- | --- |
| `OverlayUi/UiQueue.h` | `UiQueue_t`: the execution queue. Everything that touches the UI state runs in it. Also the thread marker (below). |
| `OverlayUi/Value.h` | `Value_t`, `ImageRef_t`, `IList_t`. |
| `OverlayUi/ViewModel.h` | `ViewModel_t` (properties, commands, `List`, `Child`), `Command_t`, `ViewModelRegistry_t`, `Status_e`. |
| `OverlayUi/Collection.h` | The list adapters behind `ViewModel_t::List` (`std::vector`, `std::map`), stable keys, `ListKeyLess_t`. |
| `OverlayUi/Path.h` | `Path_t`: `A.B`, `Items[3].Title`, `Items.Count`; parsed once, resolved every frame without allocation; typed errors. |
| `OverlayUi/Binding.h` | `Bound_t<T>` (a literal or a binding), `Binding_t`, `BindingSpec_t`, `BindingContext_t`; the short form `{Binding Path, Mode=TwoWay}` and the object form. |
| `OverlayUi/Converter.h` | `Converter_t`, `ConverterRegistry_t` and the built-in converters (`Not`, `ToString`, `Format`, `IsEmpty`, `IsNotEmpty`, `Equals`). |
| `OverlayUi/Localization.h` | `Language_t` (a language document: texts by key, variants, `$Format`), `Localization_t` (the reference and the selected language, `Tr`, `TrPlural`, dates and numbers). |
| `OverlayUi/Document.h` | `DocValue_t`: the syntax-independent description of a view; `ParseJsonDocument` (with `LoadLimits_t`); `LoadError_t` (kind, JSON pointer, message). |
| `OverlayUi/Control.h` | `Control_t` (the base of every control), `DrawContext_t`, `Rect_t`, `ControlState_t`, snapshots. |
| `OverlayUi/ControlRegistry.h` | Property tables (`ControlTypeBuilder_t`, `PropertyInfo_t`), `ControlType_t`, `ControlRegistry_t` (type name to factory; `Describe()` for the tools). |
| `OverlayUi/ViewLoader.h` | `ViewLoader_t` (parse, compile, instantiate), `ControlDesc_t` (a validated control, instantiable N times), `LoadOptions_t`. |
| `OverlayUi/CustomRenderer.h` | `CustomRendererRegistry_t` (name to draw function), `CustomDrawContext_t`: what the `Custom` control calls. |
| `OverlayUi/View.h` | `View_t`: a loaded tree of controls, drawn with a data context; `Snapshot`, `SaveState`/`RestoreState`. |
| `OverlayUi/Style.h` | `StyleSheet_t` (JSON style sheets with CSS-like rules), `Style_t`, `StyleScope_t` (balanced pushes), `FontRegistry_t` (the fonts of the host, by name). |
| `OverlayUi/UiHost.h` | `UiHost_t`: the engine of an overlay: the registries, the views, the open state and the frame. `ShowWhen_e`, `AddViewResult_t`, `FrameStats_t`. |
| `OverlayUi/HostPlatform.h` | `IHostPlatform_t` (what the application provides: input capture, settings file, clock) and `NullHostPlatform_t`. |
| `OverlayUi/EmbeddedViews.h` | `EmbeddedViews_t`: the table (name to content) of the views compiled into the binary by the CMake function `overlay_ui_embed_views`; `OVERLAYUI_DECLARE_EMBEDDED_VIEWS`. |
| `OverlayUi/ImageStore.h` | `ImageStore_t`, `Image_t`: images for the views, made in the frame by a factory of textures (`IImageResourceFactory_t`), independent of the renderer. `ImageSlot_t`: an image property that changes without blinking. |
| `OverlayUi/Svg.h` | `SvgLibrary_t` (the named SVG sources of a host, validated, with their limits), `SvgInstance_t` (one use of a source with its own element overrides, rasterized with LunaSVG), `SvgElementOverride_t`, `SvgTransform_t`, `SvgLimits_t`. |
| `OverlayUi/InGameOverlay/Adapter.h` | Optional (`OVERLAYUI_WITH_INGAMEOVERLAY`): `InGameOverlayPlatform_t`, the platform of a `UiHost_t` in a game through InGameOverlay, with `Attach` / `Detach`; `RendererResourcePtr_t`. |
| `OverlayUi/InGameOverlay/McpBinding.h` | Optional InGameOverlay MCP transport binding for the generic tool registry. Together with the adapter, this is the public surface that depends on InGameOverlay. |
| `OverlayUi/Tools.h` | `ToolRegistry_t`, `RegisterUiTools`: the tools that inspect and change the UI at runtime (see "Tools (MCP)"). |
| `OverlayUi/Log.h` | Log callback of the host. |
| `OverlayUi/ImGui.h` | The only include of Dear ImGui. |

## Thread rule

All the classes below are used in the UI queue only. `IsInAnyUiQueue()` is true while the current thread holds the execution lock of any `UiQueue_t`
(a frame, a pump, an inline task); `AssertInAnyUiQueue()` asserts it (compiled out with `NDEBUG`). `ViewModel_t::Get/Set/Invoke/Members/Describe`,
`Command_t::Execute/CanExecute` and `ViewModelRegistry_t` assert it. Declaring members does not (constructors).
`ReportUiError(message)` delivers a message to the error callback of the queue the thread is in (the log when it is in none): this is how the exceptions
of the host's code are reported without the ViewModel knowing the queue.

## Value_t

A tagged value: `Null`, `Bool`, `Int` (int64), `Double`, `String`, `Image` (`ImageRef_t`), `List` (`const IList_t *`), `ViewModel` (`ViewModel_t *`),
`Command` (`const Command_t *`). List, ViewModel and Command are **borrowed**: the value does not keep them alive and is only valid for the task or frame
that produced it. Re-read instead of storing. Conversions are explicit, strict and never throw: `TryAsBool/Int/Double/String()` return an empty optional
when incompatible, `AsBool(fallback)`... return the fallback. The rules (null converts to nothing; `2.5` is not an `Int`; `"12"` is; `"abc"` is not) are in
the header and tested in `tests/viewmodel_test.cpp`.

## Adding a ViewModel

```cpp
class InventoryViewModel_t : public OverlayUi::ViewModel_t
{
  public:
    InventoryViewModel_t()
    {
        Property("IsVisible", &_IsVisible);                                  // variable: bool, integers, float, double, std::string, ImageRef_t
        Property("Summary", [this]() { return _Summary(); });                 // computed: read only
        Property("Volume", [this]() { return _Volume; }, [this](int v) {}); // computed, writable
        Command("Equip", [this](const OverlayUi::Value_t &id) { ... }, [this](const OverlayUi::Value_t &id) { return CanEquip(id); });
    }
};

auto viewModel = std::make_shared<InventoryViewModel_t>();
registry.Register("Inventory", viewModel);   // the registry keeps a weak_ptr
```

- Names are identifiers (letters, digits, `_`, not starting with a digit): they are used in binding paths.
- `Get(name)` returns `GetResult_t{Status, Value}`; `Set` and `Invoke` return a `Status_e`: `Ok`, `Unknown`, `ReadOnly`, `TypeMismatch`, `NotExecutable`, `Failed`.
- `Describe()` returns the members as JSON (`ViewModelRegistry_t::Describe()` for all the roots): the documentation for view designers and the source of the
  `ui_list_viewmodels` MCP tool.
- A ViewModel is neither copyable nor movable (its members point to the variables of its object).
- Lists and nested ViewModels: see the next sections.

## Lists and nested ViewModels

```cpp
std::vector<Item_t> _Items;
std::map<std::string, Player_t> _Players;
std::vector<std::string> _Lines;
Settings_t _Settings;

List("Items", &_Items,
     [](Item_t &item) { return std::make_unique<ItemViewModel_t>(item); },                 // the ViewModel of an element (a class whose members point into `item`)
     [](const Item_t &item) { return item.Id; });                                           // its stable key: an integer or a string
List("Players", &_Players, [](const std::string &key, Player_t &item) { return std::make_unique<PlayerViewModel_t>(item); });   // the key is the map's
List("Lines", &_Lines);                                                                      // scalars: the elements are the values; the key is the index
Child("Settings", &_Settings);                                                               // or a std::shared_ptr; Child("Selected", [this] { return _Selected; }) may be null
```

- The adapter gives, for an element, a ViewModel (`std::unique_ptr` / `std::shared_ptr`) or a scalar (a projection: `[](const Item_t &i) { return i.Name; }`). Lists and children are
  read-only properties (`Describe()` says `"List"` / `"ViewModel"`). A `List` over a host-implemented `IList_t` is also possible (`List(name, &list)`).
- **Stable key**: an `Int` or a `String` that identifies the element and survives insertions and removals (the id of a `std::vector` element, the key of a `std::map` element).
  `ItemsControl` and `ListBox` keep the instance of the template of an element, and its state, with the key; `ListKeyLess_t` orders keys for their `std::map` of instances.
- **Element ViewModels** are created by the list the first time an element is read (`At`) and kept: reading `Items[3].Title` every frame allocates nothing. The list makes a new
  one when the element is not the one it was made for (its address changed after a reallocation, or its key changed after an insertion or a removal before it) and drops those of
  the elements that are gone in `Count()`. So: the pointer `At()` gives is valid until the container is modified (re-read after any change, never store it), the destructor of an
  element ViewModel must not touch the element, and consumers call `Count()` before `At()`/`KeyAt()`.
- A `std::map` gives its element at an index by walking from the beginning (`At(i)` is O(i)); use a `std::vector` for a large collection.
- A list is read every frame, so an exception of an adapter (`create`, `key`) is reported the first time **for an element**, then not again until that element is read without failure
  (a projection over a `std::map`: once for the list). An exception of a list implemented by the host is reported once by the control that shows it (below), and once by `Path_t` for a binding to an
  element of such a list (`{Binding Host[1]}`): see "Paths".

## Paths

`Path_t::Parse("Items[3].Title")` analyzes once (result with `Ok`, `Path`, `Error` and a byte `Position`); `path.Resolve(root)` walks it every frame (UI queue only):

```cpp
const auto parsed = OverlayUi::Path_t::Parse("Settings.Profile.Name");   // once
const OverlayUi::PathResult_t result = parsed.Path.Resolve(viewModel);   // per frame: Status, Value, FailedSegment
```

- Grammar (no spaces): `name`, `[index]` (the root is a list), then `.name` or `[index]`; `""` and `"."` are the root. On a list the only member is `Count`.
- `PathStatus_e`: `UnknownMember`, `IndexOutOfRange`, `NotAnObject` (a segment applied to a scalar, image or command), `NullValue` (a null child or element in the middle), `Failed` (the
  host's code threw: reported through `ReportUiError`), and `NotAMember` (`ResolveTarget`/`Set` only: the path does not end with a member of a ViewModel).
  `FailedSegment` is the index of the segment; `DescribeFailure(status, segment)` builds a message (allocates: error path only).
- **Reported once**: an exception of a list of the host (`Count`, `At`) met by a resolution is reported (`ReportUiError`) the first time, then not again while that `Path_t` keeps meeting it, and again after
  a resolution that did not (it worked, or failed otherwise). The state is the `Path_t` object's (a copy keeps it); a getter of a ViewModel has its own (`ViewModel_t::Get`), as has a predicate (`Command_t::CanExecute`: once per
  command, whatever the parameter, until it answers without throwing). `Execute`, `Set` and the setters run on a user action, not on a frame, and report every time.
- `ResolveTarget(root)` gives the ViewModel that owns the last member and its name (a view into the `Path_t`: keep the path alive), `Set(root, value)` does both and writes.
- Resolution allocates nothing for a ViewModel, list, command, number or boolean result, nor for a String that fits the small string buffer; a longer String costs the copy
  that a `Value_t` makes. The first read of a list element creates its ViewModel.

## Bindings and converters

A property of a control is a literal or a binding. `Bound_t<T>` (T: `bool`, any integer, `float`, `double`, `std::string`, `ImageRef_t`, or `Value_t` for a list, a
command, a `DataContext`) is the member a control declares; the loader creates it, the control calls `Get` every frame and `Set` when the user edits a TwoWay value.

```cpp
OverlayUi::Bound_t<std::string> _Text;                       // a control's member: the literal "" until the loader replaces it
auto result = OverlayUi::Bound_t<std::string>::FromString("{Binding Items[3].Title, Mode=TwoWay}", &converters);   // !result.Ok: result.Error.Message / .Position
_Text = result.Bound;

OverlayUi::BindingContext_t context(Value_t::FromViewModel(&viewModel), &registry);   // Self = Root = the view's data context
_Text.Get(context);                    // each frame
_Text.Set(context, "edited");          // BoundSetStatus_e; only a TwoWay binding writes
auto child = context.WithSelf(item);   // a control that replaces its DataContext: Parent = the Self it replaced
```

- **Syntaxes**. Short form (a string): `{Binding Path, Mode=…, Source=…, Converter=…, ConverterParameter=…, Fallback=…}`; object form (JSON): `{"Binding": "Path", "Mode": …, "Source": …,
  "Converter": …, "ConverterParameter": …, "Fallback": …}`. Both give the same `BindingSpec_t`. `{{` at the start of a string escapes the brace (`"{{x}"` is the text `{x}`);
  any other string starting with `{` must be a well formed binding (`{Bnding X}` is an error, not a literal). Errors have a byte position.
- **Modes**: `OneWay` (default, read every `Get`), `TwoWay` (also `Set`), `OneTime` (read until the first success, then kept; a borrowed value, i.e. a list, ViewModel or command, is read again).
- **Sources**: `Self` (default), `Parent` (the data context that `Self` replaced: one level; null for the view itself, an error there), `Root` (the view's), `ViewModel=Name` (the registry; in the
  short form also written `{Binding Title, ViewModel=Inventory}`). The `shared_ptr` that `ViewModelRegistry_t::Find` gives is held for one `Get`/`Set` only: a destroyed ViewModel is seen as absent.
- **Reading**: `Ok`; `Unset` when there is nothing to read and that is not an error (a null ViewModel or element in the path, a null value: never reported, a converter is not called); `Failed`
  for the real errors (unknown member, index out of range, not an object, a host's getter that threw, no parent/root/registry, a ViewModel not registered, a value that does not convert to `T`,
  a converter that rejected or threw). `Unset` and `Failed` return the `Fallback` (converted to `T` when the `Bound_t` is created) or `T{}`.
- **Reported once**: a `Failed` read or write is reported with `ReportUiError` the first time, then not again while the *same* error stays (same kind, same failed segment); a different error is
  reported; after a successful (or `Unset`) read the binding is recovered and a new failure is reported again. Reading and writing are tracked separately; each `Bound_t` has its own state (a copy
  keeps what was reported; two `Bound_t` made from one `Binding_t` report separately). The message is `<origin>: <binding in short form>: <cause>`; `BindingSpec_t::Origin` is the JSON pointer the loader sets.
- **Writing**: TwoWay only (`NotTwoWay` otherwise, no error); the converter's inverse, then `Path_t::Set`. A read-only property, a type mismatch, an unknown member: `Failed`, reported once. A null
  ViewModel in the path: `Unset`. A TwoWay binding needs a path that ends with a member and, with a converter, a converter that has an inverse: refused when created.
- **No allocation** in the common read (a number, a bool, a string that fits the small buffer, a `Value_t`, a failure that keeps repeating); the converters `Format` and string results allocate.
- **Converters** (`ConverterRegistry_t`, owned by the host): `Register(name, convert, convertBack = {})` with `std::function<std::optional<Value_t>(const Value_t &value, const Value_t &parameter)>`; an empty
  optional rejects the value; an exception is caught by `Converter_t::Convert`. A binding looks its converter up when created and keeps it alive. Built-ins: `Not` (has an inverse), `ToString` (inverse),
  `Format` (`{0}`, `{0:F2}`, `{{`/`}}`), `IsEmpty`, `IsNotEmpty` (string, list, image), `Equals` (the parameter; types are compared with the strict conversions of `Value_t`). `UiHost_t` adds `Tr`
  (see "Localization") and gives the registry its localization, which the short form `{Tr Key, Path..., Plurals=Path}` needs.
- **For the JSON loader (done by `Details::PrepareBound` in `ControlRegistry.h`)**: a string property → `Bound_t<T>::FromString(text, &converters)`; another scalar → `FromLiteral(Value_t)`; an object → fill a `BindingSpec_t` with
  `ApplyBindingKey(spec, key, value, error)` for each member (`IsBindingKey(key)` tells an unknown member), set `spec.Origin`, then `FromSpec(spec, &converters)`. No nlohmann-json type crosses the header.

## Localization

The texts of the views can come from a language instead of being written in the view. A language is a JSON document; the keys are the paths of its
members, joined by dots:

```json
{
  "$Format": { "Date": "%d/%m/%Y", "Time": "%H:%M", "DecimalSeparator": "," },
  "Inventory": {
    "Title": "Inventaire",
    "Moved": "{1} reçoit {0}",
    "ItemCount": { "=0": "Aucun objet", "=1": "Un objet", "Other": "{0} objets" },
    "Slot": { "Weapon": "Arme", "Armor": "Armure" }
  }
}
```

A view names a key:

| In a view | Shows |
| --- | --- |
| `"{Tr Inventory.Title}"` | the text of the key |
| `"{Tr Inventory.Moved, Item.Name, Target}"` | `{0}`, `{1}`... are the paths that follow the key, read from the data context (at most 10) |
| `"{Tr Inventory.ItemCount, Count, Plurals=Count}"` | `Plurals=` names the value that chooses the variant (`=0`, `=1`... or `Other`); without it, `Other` |
| `"{Binding Slot, Converter=Tr, ConverterParameter='Inventory.Slot.{0}'}"` | the bound value chooses the key: an enumeration or a boolean as a text. The value must be one name (`Weapon`, `true`): it never reaches a key outside the prefix |

`UiHost_t::Localization()` holds two languages: the **reference**, which has every key (what the application ships), and the **selected** one, which may
translate only part of them. A key the selected language does not have shows the reference's text; a key no language has shows the key itself, reported
once. The views see a new language at their next frame.

```cpp
auto reference = OverlayUi::Language_t::Parse(englishJson);    // any thread; .Ok, .Error, .Warnings (members skipped, with their JSON pointer)
host.Localization().SetReference(std::move(reference.Language));
auto selected = OverlayUi::Language_t::Parse(userFileJson);
std::vector<std::string> reports = host.Localization().SetLanguage(std::move(selected.Language));   // the texts refused, to show to the user
host.Localization().Tr("Inventory.Moved", {item, target});      // the code of the application, in the UI queue
host.Localization().TrPlural("Inventory.ItemCount", count, {count});
host.Localization().FormatDate(tm);                              // "$Format": Date, Time, DecimalSeparator
```

A text of the selected language is checked against the reference: it may leave a parameter out, but not use one the reference does not have, and when the
reference has printf conversions (`%.2f`: the format of a slider, given to ImGui) it must have the same ones in the same order. A refused text, or a key the
reference does not know, is reported by `SetLanguage` and the reference's text is shown. The whole format is described in `OverlayUi/Localization.h`.

## Controls and views

```cpp
OverlayUi::ControlRegistry_t controls;                 // Window, StackPanel, Text... (UI queue: it registers the built-ins)
OverlayUi::ViewLoader_t loader(controls, &converters); // LoadOptions_t: limits, view-level properties, error cap
OverlayUi::ViewLoadResult_t result = loader.Load("Inventory", jsonText);
if (!result.Ok())
    log(result.ErrorText());                           // one "<JSON pointer>: <message>" per line, all the errors of the document
else
    view = std::move(result.View);

view->Draw(OverlayUi::Value_t::FromViewModel(viewModel.get()), &viewModels);   // every frame, inside an ImGui frame, in the UI queue
```

### Architecture

| Piece | Responsibility |
| --- | --- |
| `DocValue_t` (`Document.h`) | The description of a view **independent of the syntax**: null, bool, int, double, string, array, object (ordered members). The JSON front end (`ParseJsonDocument`: nlohmann SAX, no nlohmann DOM) builds it and enforces the limits (bytes, depth, values) while reading. Another syntax (XML) only has to produce the same tree: a control is an object with a `"Type"` member and one member per property. |
| Property table (`ControlRegistry.h`) | Declared by each control type in C++ with **pointers to its members** (`type.Property("Text", &Text_t::_Text)`): kind (value, content, children, template), type (`PropertyType_e`), bindable or not, required, default, description. The loader validates against it and fills the members from it; a control never sees the document, and a host declares its controls without nlohmann-json. It also feeds `ControlRegistry_t::Describe()` (`DescribeControls` for the tools). |
| `ControlType_t`, `ControlRegistry_t` | A type: name, factory, table (the base properties `Name`, `Class`, `Visible`, `DataContext` first). The registry maps names to types; a loaded view keeps its types alive. |
| `ControlDesc_t` (`ViewLoader.h`) | A **validated** control: its type, its prepared values (literals converted, bindings parsed and bound to their converters, defaults for the absent properties), its children with their slot, its `Name`, `Class` and JSON pointer. Immutable and shared. `Instantiate()` builds a `Control_t` subtree by copying the prepared values: it never parses and can only fail in the host's code. |
| `Control_t` (`Control.h`) | A node of the drawn tree. `Draw` (not virtual): data context, `Visible`, `PushID`, the virtual `OnDraw`, `LastRect`, `PopID`. An exception from `OnDraw` is caught, the ImGui stacks are restored (ImGui's error recovery) and it is reported once. Exposes type, name, class, origin (JSON pointer), children, `LastRect`/`LastDrawnFrame`, `Snapshot` (values read again: the base of `DumpViewTree`), `SaveState`/`RestoreState`. |
| `View_t` (`View.h`) | A root control, its description, an id (part of the ImGui names of its windows) and the view-level properties. Created, drawn and destroyed in the UI queue. |
| `ViewLoader_t` (`ViewLoader.h`) | `Compile(DocValue_t)` gives a `CompiledView_t` (every error, in document order, with its JSON pointer; all or nothing); `Instantiate(id, compiled)`; `Load(id, json)` does parse, compile and instantiate. |

- **Load pipeline**: text, then `ParseJsonDocument` (any thread) gives a `DocValue_t`, then `Compile` (UI queue: the registries are) gives a `ControlDesc_t` tree, then `Instantiate` (UI queue) gives the `Control_t` tree of a `View_t`.
- **Children and templates**: `Content` (one control) and `Children` (an array) are *content slots*: their controls are instantiated with the parent and stored in `Control_t::Children()`, each with its `Slot()` (the order of the content properties of the type). A `Template` property (`ItemTemplate`) is **not** a child: it is a `ControlDesc_t` that the control receives in a member (`std::shared_ptr<const ControlDesc_t>`) and instantiates itself, once per element, with `ControlDesc_t::Instantiate()`. It is validated with the document, and it is a name scope of its own.
- **Data context**: `BindingContext_t` (Binding.h) travels in `DrawContext_t`. A control without `DataContext` hands its parent's on unchanged (no copy); `DataContext` (evaluated in the parent's context) makes `WithSelf(value)`, so `Parent` is the previous `Self`. On the root control of a view the `DataContext` also becomes `Root`: `"DataContext": "{Binding ViewModel=Inventory}"` lets a view pick its ViewModel. A template instance gets `context.WithSelf(element)` from its owner (`DrawContext_t::WithSelf`).
- **ImGui identifiers**: `PushID(Name)` for a named control, `PushID(index in the parent)` otherwise, so two controls with the same label never collide. A window is `Title###<view id>/<Name or JSON pointer>`: its identity survives a title change, and two views can show windows of the same title. A template owner pushes the stable key of the element before drawing its instance.
- **Names and state**: `Name` is an identifier, unique in its name scope (the view; each template instance), checked at load. It is the key of `View_t::SaveState()`/`RestoreState()`, which carry what the user changed (`Control_t::SaveState`: the base saves a literal `Visible` the user changed, e.g. a window closed with its button) from a view to its replacement. Window position and size survive by themselves: ImGui keeps them under the window's identity. Unnamed controls start from scratch.
- **View-level properties**: `LoadOptions_t::ViewProperties` names root members that belong to the view, not to its root control (`"Styles"`, `"ShowWhen"`). They are returned as `DocValue_t` (`View_t::ViewProperties()`), and are unknown properties anywhere else. The one named `kViewStylesProperty` (`"Styles"`) is also read as the style sheet of the view (see Styles).
- **Errors**: `LoadErrorKind_e` (`Syntax`, `Limit`, `UnknownType`, `UnknownProperty`, `InvalidValue`, `NotBindable`, `MissingProperty`, `InvalidBinding`, `DuplicateName`, `Failed`) with a JSON pointer (`/Content/Children/2/Text`, down to the member of a binding object: `/Visible/Mode`). The bindings created by the loader carry their pointer as `Origin`, so the reports of a frame name it too.
- **Commands run after the view was drawn**. A control that runs a command because of the user (`Button`, `MenuItem`, the double click of a `ListBox`, the Enter of a `TextBox`) does not run it while it draws: it calls
  `context.Defer(action)` (`DrawContext_t`), and `View_t::Draw` runs the deferred actions, in order, when the whole view has been drawn, **in the same frame** (`DeferredActions_t`, `Control.h`). The reason: a command may
  change the model that the view is still reading (a `push_back` that reallocates the `std::vector` that an `ItemsControl` walks, the removal of the element whose template is being drawn), and the instances drawn
  after the click would read an element ViewModel that points into freed storage. The choice between *posting on the queue* and *a queue local to the view*: posting runs the command at the next pump, so one frame
  late (a click is felt as a lag, and the state of the next frame is built from the old model), and it runs in a task of the queue, which is also fine; but the model is just as safe at the end of the draw and the
  command keeps its frame. So the local queue; it also works for a view that is drawn by a host which never pumps. An exception of an action is caught and reported; the actions that follow still run.
  A `DrawContext_t` that `View_t::Draw` did not make (a test that draws a control by itself) has no queue: `Defer` then runs the action at once. The values a deferred command holds (the command, a ViewModel as
  parameter) are borrowed like any `Value_t`; they are valid because nothing changes the model between the click and the end of the draw, but the first command of a frame may invalidate those of the next one
  (two commands in one frame are not expected: one click, one key), so a command must not keep its parameter. What a control writes with `Set` (a `TwoWay` value) is not a command and still happens while it draws.
- **Lifecycle**: everything is created, drawn and destroyed in the UI queue (`View_t` asserts it). Host controls created before a failure (a constructor or `OnInitialized` that throws) are destroyed before `Load` returns the error.

### Adding a control

1. In the library: a file `src/controls/<Name>.cpp` with the class in an anonymous namespace and `void Register<Name>(ControlRegistry_t &)`; declare it in `src/controls/BuiltIns.h`, call it from `RegisterBuiltInControls` (`BuiltIns.cpp`) and add the file to `CMakeLists.txt`, each time in the section of your slice. A host does the same in its own code and calls `controls.Register<MyControl_t>("MyControl")`.
2. The class derives from `Control_t`, is default constructible, and declares its table in `static void Declare(ControlTypeBuilder_t<C> &type)`:

```cpp
class Gauge_t final : public OverlayUi::Control_t
{
  public:
    static void Declare(OverlayUi::ControlTypeBuilder_t<Gauge_t> &type)
    {
        type.Property("Value", &Gauge_t::_Value).Required().Describe("Between 0 and 1"); // Bound_t<T>: bindable
        type.Property("Label", &Gauge_t::_Label).Default(std::string("Gauge"));
        type.Property("Size", &Gauge_t::_Size).Default(ImVec2(100.0f, 20.0f));           // literal: bool, numbers, std::string, ImVec2
        type.Enum("Direction", &Gauge_t::_Direction, {{"Left", Direction_e::Left}, {"Right", Direction_e::Right}});
        type.Flags("Options", &Gauge_t::_Options, {{"Smooth", 1}, {"Ticks", 2}});
        type.Content("Content"); // or Children("Children"), or Template("ItemTemplate", &Gauge_t::_Template)
    }

  protected:
    void OnInitialized() override {} // optional: after the properties and the children are set (Description()->IsGiven("Size")...)

    void OnDraw(const OverlayUi::DrawContext_t &context) override
    {
        const double value = _Value.Get(context.Binding());
        // ImGui calls; the children: for (const auto &child : Children()) child->Draw(context);
    }

  private:
    OverlayUi::Bound_t<double> _Value;
    OverlayUi::Bound_t<std::string> _Label;
    ImVec2 _Size;
    Direction_e _Direction = Direction_e::Left;
    int _Options           = 0;
};
```

   A type can also take the members that its table does not declare (`type.FreeProperties(&Gauge_t::_Extra)`, a `FreeProperties_t` member: each one is a literal or a binding, read with `_Extra.Get("Name", context.Binding())`), and a literal string that names something the host registered (`type.Reference<T>("Renderer", &C::_Member, resolver)`, looked up once at load time). Both exist for `Custom`; see below.
3. Rules for `OnDraw`:
   - Read the bound values every frame (`_X.Get(context.Binding())`); write a TwoWay value with `_X.Set(context.Binding(), value)` when the user edits it.
   - Draw one ImGui item, or wrap several in `BeginGroup()`/`EndGroup()`, so that `LastRect` is right; a control that draws no item (or a window) calls `SetLastRect`.
   - Draw the children with `child->Draw(context)` (false for an invisible child). For a template: `std::unique_ptr<Control_t> instance = _Template->Instantiate()`, `Adopt(*instance)`, then every frame `ImGui::PushID(key)`, `instance->Draw(context.WithSelf(element))`, `ImGui::PopID()`; override `ForEachChild` to visit the instances (snapshots, tools).
   - Never keep a `Value_t` that holds a list, a ViewModel or a command beyond the frame.
   - A state the user changes that must survive a replacement of the view: override `SaveState`/`RestoreState` (call the base) with owned values.
   - Closing (a window, a popup): `WriteVisible(context, false)`.
   - A command the user triggers: `context.Defer([command, parameter]() { command->Execute(parameter); })` (the view runs it after the draw, in the same frame); never `Execute` while drawing.
   - The table is the reference for the defaults: they are applied to every instance, whatever the member initializers say.
4. Tests: drive ImGui with input events (`io.AddMousePosEvent`, `AddMouseButtonEvent`...) aimed at `LastRect()`, and check the ViewModel (see `tests/controls_core_test.cpp`; `tests/ControlTestSupport.h` has the fixture).

### Labels that come from data

Dear ImGui reads a label as `<text>##<more>` (only `<text>` is drawn) or `<text>###<id>` (`<id>` is the identifier): a name or a title that the user typed with `##` in it would be cut there. The controls whose text
goes to an ImGui label (`Button`, `CheckBox`, the items and the box of a `ComboBox`, `MenuItem`, the title of a `Window` and of a modal `Popup`, the header of a `TabItem`, the text of a `Separator` and the overlay text of a
`ProgressBar`) build `<text>###<id>`, with an identifier that does not depend on the text (a text that changes keeps the state of its widget: a button held while its label changes is still the same button), and write
`<text>` with `AppendDisplayText` / `DisplayText` (`src/DisplayText.h`, private): a carriage return `\r` goes between two consecutive `#`, and after a `#` that ends the text (so that it does not join the `###`). ImGui skips `\r`
when it draws a text and when it measures it, so the pair is drawn as `##` with the width of `##`, and `#\r#` is neither the end of the visible text nor a `###` for ImGui. No other character of the text changes.
A host control that gives a text of the user to an ImGui widget does the same (`Text`, `Group` and the tooltips use `TextUnformatted`, which shows `##` as it is and needs nothing). The tests count the `#` glyphs of the frame
(`CountDrawnGlyphs`, `tests/ControlTestSupport.h`).

### Lists and templates

`ItemsControl` and `ListBox` show the elements of a list with a template: `Items` (a binding to a list) and `ItemTemplate` (a control description, validated with the document, a name scope of its own).
They share `src/controls/ItemsHost.{h,cpp}` (private): copy that pattern for a control of the host that shows a list.

```json
{"Type": "ItemsControl", "Name": "Items", "Items": "{Binding Items}", "ItemHeight": 22,
 "ItemTemplate": {"Type": "StackPanel", "Orientation": "Horizontal", "Children": [
     {"Type": "Text", "Text": "{Binding Title}"},
     {"Type": "Text", "Text": "{Binding Prefix, Source=Parent}"}]}}
```

- **Instances**. One `Control_t` tree per element, made by `ControlDesc_t::Instantiate()`, adopted by the list control (`Adopt`), drawn with `context.WithSelf(element)`: its data context is the element, `Source=Parent` is the
  data context of the list control, `Source=Root` the view's. The instance is found by the **stable key** of its element (`IList_t::KeyAt`), never by the index: it survives an insertion or a removal around it, and so does what
  the user typed or toggled in it; the key is also its ImGui identifier (`PushID(key)`), so the state ImGui keeps for a widget follows the element too.
- **Every frame**: `Count()` (the list resynchronizes), then `KeyAt(i)` and `At(i)` of the elements drawn. Nothing but the key is kept between two frames (the pointer `At` gives is valid until the container changes). If a
  command or a setter changes the container while an element is drawn (the count differs afterwards), the pass of that frame stops; the next one starts again.
- **Destruction**: at the end of a pass, the instances of the elements that were not drawn are destroyed: an element that left the list takes its state with it; with a list clipped by `ItemHeight`, an off-screen element too. A list
  that is not there (a null value) shows nothing and drops its instances; a list that throws keeps them.
- **Clipping**: `ItemHeight` > 0 gives every element that many pixels, spacing included (an instance shorter than that is padded, so that elements stay where the index says). Above `ClipThreshold` elements (64 by default),
  only the visible ones (`ImGuiListClipper`) are drawn, so only their instances exist: a list of 10 000 elements instantiates a few dozen templates. Needs a vertical list; a `std::map` costs O(i) per element: use a
  `std::vector` for a long list.
  Without `ItemHeight`, a vertical list above `ClipThreshold` elements is clipped with the heights of the last frame: each instance remembers how far it moved
  the cursor when it was drawn, and an element that lies outside the clip rectangle is not drawn (nothing of it is read) but takes that space, so the
  scrollbar and the elements below keep their place. Its instance stays, with its state. New elements are drawn to be measured, and every frame a 16th of
  the hidden ones (at least 4) are drawn again in turn, so a height that changed out of sight is corrected within 16 frames. ImGui truncates positions toward zero, so with
  fractional sizes (a scaled theme) the same element takes a few pixels more or less depending on where it starts: a height that differs by less than
  half a line is not a change, and an element measured above a window scrolled past the top of the screen (a negative ordinate) only changes its height
  when it appears or disappears. The element then takes exactly the height it had, so that the list and its scrollbar do not shake. `"ClipThreshold": 0` clips
  any list of elements of different heights (a filtered list, wrapped texts).
- **Saved state** (`SaveState` / `RestoreState`): a **named** list control saves the state of the named controls of its instances under the key of the element, `"<key>/<control name>/<entry>"` (`i12` for the
  integer 12, `s…` for a string with `/` and `%` escaped). Restored on a new view before its first frame, the state waits for the instance of its element. The selection of a `ListBox` with nothing bound is saved as `SelectedKey`.
- **Errors**, reported once (`ReportUiError`, with the JSON pointer of the control) and again only after a frame without the error: the list threw (`Count`, `KeyAt`, `At`), a key that is not an `Int` or a `String`, two
  elements with the same key (the second is not drawn), `Items` that is not a list, a template that cannot be instantiated (a host control that throws).
- `ListBox` has a scrolling frame (`ImGui::BeginListBox`) and a selectable row under each instance; the widgets of the instance have priority over the row for the mouse. The click and the selection are handled
  after the row was drawn, and the command of a double click after the whole view was drawn (see "Commands run after the view was drawn").

### Built-in controls

| Control | Properties (besides `Name`, `Class`, `Visible`, `DataContext`) |
| --- | --- |
| `Window` | `Title` (bindable), `Closable` (default true: the close button writes `Visible`, so bind it TwoWay), `Size`, `Position` (initial literals, `[w, h]` and `[x, y]`, applied once), `X`, `Y`, `Width`, `Height` (bindable, applied whenever the value changes), `Flags` (ImGui window flags by name), `KeepBehind` (default false: send to the back every frame, for backdrops), `Content`. |
| `StackPanel` | `Orientation` (`Vertical`, `Horizontal`), `Spacing` (pixels between two visible children; negative: ImGui's item spacing; an invisible child takes no room), `Children`. |
| `Text` | `Text` (bindable), `Wrap`. |
| `Custom` | `Renderer` (required: the name of a draw function of the host), and any other member: a free property (literal or binding) given to the draw function. See "The Custom control". |
| `Grid` | `Columns` (required: `"120, 2*, *, Auto"`), `Borders`, `RowBackground`, `Children` (the cells, row by row). |
| `TabControl` | `SelectedIndex` (bindable, TwoWay follows the user), `Children` (`TabItem`s only). |
| `TabItem` | `Header` (bindable), `Closable` (writes `Visible`), `Content`. |
| `Group` | `Header` (bindable), `Width`, `Content`. |
| `ScrollViewer` | `Width`, `Height` (bindable), `Border`, `Horizontal`, `StickToBottom`, `Content`. |
| `Popup` | `IsOpen` (bindable, TwoWay), `Modal`, `Title`, `Closable`, `Flags`, `Content`. |
| `ContextMenu` | `Content` (the target, required), `Menu` (the entries). |
| `MenuItem` | `Header` (bindable), `Command`, `CommandParameter`, `Enabled`, `Checked` (bindable, TwoWay toggles), `Shortcut`. |
| `ItemsControl` | `Items` (bindable list, required), `ItemTemplate` (required), `Orientation` (`Vertical`, `Horizontal`), `ItemHeight` (pixels per element, 0: not fixed), `ClipThreshold` (default 64: above it, only the visible elements are drawn, by `ItemHeight` or by the heights of the last frame). |
| `ListBox` | `Items`, `ItemTemplate`, `ItemHeight`, `ClipThreshold` as above; `SelectedIndex` (bindable, -1 for none, written with TwoWay), `SelectedItem` (bindable: the selected element, written with TwoWay; used when `SelectedIndex` is not bound), `DoubleClickCommand` (bindable command), `CommandParameter` (read in the context of the element; the element itself when absent), `Width`, `Height` (0: available width, about 7 rows). With neither selection property bound the control keeps its selection by key, and a literal `SelectedIndex` is the initial selection. |

#### Simple controls

Common properties (`Enabled`, `Width`, `Tooltip`, besides the base ones): `Enabled` (bindable bool, default true: a disabled control is dimmed and ignores the user), `Width` (bindable pixels; 0 = the width ImGui gives; negative = pixels short of the right edge, `-1` fills), `Tooltip` (bindable text, shown when the mouse rests on the control, also when it is disabled). `CheckBox` has no `Width`; `Separator` and `Spacer` have none of the three.
A control that edits a value (`CheckBox`, `TextBox`, `MultilineTextBox`, `ComboBox`, `Slider`) reads it every frame and writes it with `Set` only when the user changes it: bind it `TwoWay` (`{"Binding": "Name", "Mode": "TwoWay"}`). Given as a literal, the control keeps the user's choice itself and `SaveState` / `RestoreState` carry it when the view is replaced (named controls). The text of a `Button`, `CheckBox`, an item of a `ComboBox`... comes from data (the name of a player, the title of an item) and is shown whole: see "Labels that come from data".

| Control | Properties (besides the common ones) |
| --- | --- |
| `Button` | `Text` (bindable), `Command` (binding to a command of a ViewModel: `{Binding Send}`), `CommandParameter` (bindable value given to the command and to `CanExecute`), `Icon` (literal name of an SVG source of the host, `UiHost_t::Svgs`: drawn at the font size before the label, its pixels multiplied by the text color, so a white icon takes the color of the label, disabled included; without `Text` the button is a square of the frame height; a missing source is reported once and the button is drawn without it). Disabled while the command cannot execute for that parameter (asked every frame), or has no command. The command runs when the click's frame has been drawn (see "Commands run after the view was drawn"). |
| `CheckBox` | `Text` (bindable), `IsChecked` (bindable bool). |
| `TextBox` | `Text` (bindable string), `Hint` (bindable, shown while empty), `ReadOnly` (bindable bool), `Password` (bool), `MaxLength` (bytes, 0 = no limit; cut on a character boundary). `SubmitCommand` (bindable command, run when Enter is pressed in the box, with the text as its parameter; see below), `ClearOnSubmit` (bool, default false). The edit buffer belongs to the control: while the user types in it the ViewModel's value is not read, and every edit is written. |
| `RadioButton` | `Text`, `IsChecked` (TwoWay bool). Selecting writes true; selecting again keeps it selected. Bind the choices to mutually exclusive model properties. |
| `MultilineTextBox` | `Text`, `ReadOnly`, `MaxLength` as `TextBox`; `Height` (bindable pixels, 0 = eight lines), `WordWrap` (bool, default true). |
| `ComboBox` | `Items` (binding to a list: scalars, or ViewModels with `DisplayMember`), `Options` (`"Low\|Medium\|High"`, used when `Items` is absent; bindable, a translated text included: split again when it changes), `DisplayMember` (path read in an item for its text), `SelectedIndex` (bindable int, -1 = none), `SelectedItem` (bindable value; when bound it decides the selection and `SelectedIndex` is only written). Long lists are clipped. |
| `Slider` | `Value` (bindable number), `Minimum` (default 0) and `Maximum` (default 1) (bindable), `Integer` (bool: whole numbers), `Format` (printf format with one numeric conversion, `"%.2f"`; any other is refused with a report and the default used; bindable, a translated text included: checked again each time it changes). |
| `ProgressBar` | `Value`, `Minimum` (0), `Maximum` (1), `IsIndeterminate` (bindable: a moving block), `Text` (over the bar; absent = the percentage, empty = none), `Height` (bindable pixels). `Width` 0 fills the window. |
| `Image` | `Source` (bindable `ImageRef_t`), `Height` (bindable pixels). `Width` and `Height` both 0 = the size of the image; one of them keeps its aspect ratio. A null image leaves an empty space of that size. |
| `Svg` | `Source` (literal: the name of a source of `UiHost_t::Svgs()`), `Height` (bindable pixels), `Elements` (`SvgElement` children). `Width` and `Height` both 0 = the intrinsic size of the document; one of them keeps its aspect ratio; both fit the document inside, centered. Negative = the space left in the container (`-1` fills it, `-N` leaves N-1 pixels): with both at -1 the SVG follows the size of its window. Rasterized at the framebuffer scale. See "SVG artwork". |
| `SvgElement` | Only in the `Elements` of an `Svg`: `Id` (literal, required), `Fill`, `Stroke` (bindable colors), `TranslateX`, `TranslateY`, `ScaleX`, `ScaleY`, `Rotate` (bindable numbers), and the base `Visible` (false hides the element). Draws nothing itself. |
| `Separator` | `Text` (bindable; empty = a plain line). |
| `Spacer` | `Width` (default 0), `Height` (default 8), bindable pixels. |

**`TextBox` and Enter** (`SubmitCommand`, for a chat line, a search box, a rename). When the user presses Enter (or the keypad's) in a `TextBox` that has the focus, the command bound to `SubmitCommand` runs, **after the view was drawn**
(see "Commands run after the view was drawn"), with the text of the box as its parameter (`Value_t` string, what was typed up to that frame, written to the ViewModel first when `Text` is `TwoWay`).
- It runs only if `Command_t::CanExecute(text)` is true. Otherwise Enter does nothing: the text stays and nothing is reported (the predicate is the host's way to refuse an empty line). The box itself stays editable: only the submission is "disabled",
  not the typing (a disabled `Button` does not look like a box the user can no longer type in).
- `ClearOnSubmit: true` empties the box when the command runs (a `TwoWay` binding writes `""`, a literal `Text` is reset): **before** the command, so the command reads its parameter, not the property.
- A `TextBox` that has a `SubmitCommand` keeps the keyboard focus after Enter (ImGui would release it), so that the next line is typed at once; it does so whether or not the command ran. Without a `SubmitCommand` nothing changes: Enter only releases the focus.
- A read only box, a `MultilineTextBox` (Enter is a new line) and Enter pressed in another widget submit nothing. A `SubmitCommand` that is not a command is reported once, with the pointer of the control; a missing one is the binding's report.
- It does not change `Text`: bind it `TwoWay` as before. `Enabled`, `Width`, `Tooltip` and `MaxLength` apply as usual.

#### Layout and popups

- **`Window` placement**. The literals `Position` and `Size` are applied once (`ImGuiCond_FirstUseEver`): the user then moves and resizes the window. To place a window from a ViewModel
  (the notifications of the host), bind `X`, `Y`, `Width` and `Height`: one bindable number per axis, not a bound pair (`Bound_t` has no pair type and a new one would be a change of the
  core; an axis can also be bound alone, and `{Binding Y}` alone keeps the `X` the user gave). A bound value is applied (`ImGuiCond_Always`) in the frames where it differs from the last
  one applied (the first read counts), so the user can drag the window between two changes of the property. A binding that is `Unset` or `Failed` applies nothing. A bound axis wins over
  the literal on its axis.
- **`Grid`**: the ImGui tables. `Columns` is a string (a literal property has no array type) of comma separated widths: pixels (`"120"`, the content width of the cell), a weight (`"*"`, `"2*"`)
  or `"Auto"` (the widest cell; it takes two or three frames to settle). The children fill the cells row by row, as many per row as columns; an invisible child keeps its cell. A malformed
  list refuses the view when it is instantiated (`creating the controls failed: /Content/Columns: invalid column "abc"...`: there is no validation hook for a literal, so the error has the pointer in its text and
  not as a field).
- **`TabControl`/`TabItem`** (one file, `TabControl.cpp`: the two classes share a private protocol). `SelectedIndex` is the index among the children. A change of the property selects the tab (ImGui
  applies a selection one frame late: it is asked again until the tab is shown, so two changes in a row are fine); a click of the user writes the index back. A literal only chooses the first tab. A `TabControl` with a child that is not a
  `TabItem` is refused; a `TabItem` outside a `TabControl` draws nothing and reports it once. The identity of a tab does not depend on its `Header`. `SaveState`/`RestoreState` keep the selected tab of a named `TabControl`.
- **`Group`**: a titled frame drawn with lines on the window's draw list (no child window: no scroll, no clipping). `Width` is a minimum (0: the content), or the space left minus a number when negative.
- **`ScrollViewer`**: an ImGui child window. `StickToBottom` keeps the end of the content in view while it grows (a log, a chat) until the user scrolls up, and follows again when the user is back at the bottom.
- **`Popup`**: `IsOpen` opens and closes it; when ImGui closes it (a click outside, Escape, another popup, the close button of a modal) `false` is written. A modal popup is centered on the display. The control is an item
  of its parent (a `StackPanel` spaces it): put it last.
- **`ContextMenu`** attaches to a control by **wrapping** it (`Content` is the target, `Menu` the entries) and not by a property of every control: a base property would be a change of the core (declared, drawn and saved for
  every type), and the menu needs the area of its target, which only an enclosing control sees. The target is drawn as an ImGui group, so a right click anywhere on its area opens the menu, over its interactive children too
  (`ImGui::BeginPopupContextItem` would only see the last item). The menu opens at the mouse; a second right click moves it. `MenuItem` runs its `Command` with its `CommandParameter`, is disabled when the command cannot run,
  and closes the popup that holds it. No submenus for now.

### The Custom control

The way out for what the view language does not cover (a graph, a gamepad diagram, a level meter, a coloured log): the node names a C++ function that the host registered, and gives it free properties.

```json
{"Type": "Custom", "Name": "FpsGraph", "Renderer": "Graph", "Color": "#00ff00", "Values": "{Binding FpsHistory}", "Selected": {"Binding": "Selected", "Mode": "TwoWay"}}
```

```cpp
OverlayUi::CustomRendererRegistry_t renderers;                                  // UI queue; UiHost_t owns the host's one
renderers.Register("Graph", [](const OverlayUi::CustomDrawContext_t &draw)
{
    const OverlayUi::IList_t *values = draw.Get("Values").AsList();              // bound list: borrowed, valid for this call
    const std::string color          = draw.GetString("Color", "#ffffff");       // literal or bound, read at every call
    auto *model                      = draw.DataContext().AsViewModel();          // the data context of the node
    ImGui::PlotLines("##graph", ...);                                             // ImGui as usual
    draw.Set("Selected", OverlayUi::Value_t(int64_t(2)));                        // TwoWay free property written back
});

OverlayUi::LoadOptions_t options;
options.CustomRenderers = &renderers;                                           // not owned: must outlive the loader
OverlayUi::ViewLoader_t loader(controls, &converters, options);
```

- **Registry** (`CustomRendererRegistry_t`, `CustomRenderer.h`): name (an identifier) to `CustomDraw_t` (`std::function<void(const CustomDrawContext_t &)>`). `Register` refuses an invalid or taken name and an empty function (false, logged). It lives next to the `ControlRegistry_t` and `ConverterRegistry_t`, owned by the host and given to the loader through `LoadOptions_t::CustomRenderers` (null: no renderer exists, every `Custom` is refused). `Names()`, `Find`, `Unregister`.
- **Lookup at load time**: an unknown `Renderer` is an `InvalidValue` error at `<pointer>/Renderer` ("unknown renderer \"Nope\""), a missing one `MissingProperty`, a binding there `NotBindable`. The draw function is resolved once and the view keeps it alive (a `std::shared_ptr<const CustomRenderer_t>`, like a view keeps its control types): unregistering it later does not break a loaded view, and a new view cannot name it.
- **What the function receives** (`CustomDrawContext_t`, valid for the call): `DataContext()` (`Self`), `Binding()`/`Context()` (the whole binding context, the view id), `Control()` (`Name()`, `Origin()`...), `Renderer()`, the free properties (`Has`, `Get`, `GetBool/Int/Double/String` with a fallback, `Set` for a TwoWay binding, `Properties()`).
- **Drawing**: called once per frame while the node is visible, inside one ImGui group (so `LastRect` is everything the function drew, and the layout sees one item), under the ImGui identifier of the node. The function draws with ImGui; it never calls `BeginGroup`/`EndGroup` for the node.
- **An exception** in the function is caught by the control: the ImGui stacks are restored (the unbalanced pushes of the function included), the frame goes on, and it is reported once with the pointer of the node, the type and the renderer (`/Content/Children/0 (Custom): drawing failed: renderer "Graph": ...`), until the function draws without throwing again.
- **Free properties** (core mechanism, `ControlTypeBuilder_t::FreeProperties`): a type that declares it accepts the members that its table does not declare (the base properties `Name`, `Class`, `Visible`, `DataContext` and `Type` are never free). Each is prepared at load time as a `Bound_t<Value_t>`: a literal (boolean, number, string; `{{` escapes a brace) or a binding in either syntax, so a scalar, a list, a ViewModel or a command can be bound; the errors have their JSON pointer (`/Content/Values`, `/Content/Selected/Mode`). A literal array or object is refused: bind a list for a series, write a colour or a size as a string. The price of free names: a misspelt property of the node is not caught by the loader. A host type opts in with `type.FreeProperties(&C::_Free)` (a `FreeProperties_t` member: `Find`, `Get(name, context)`, `Set(name, context, value)`, `Entries()`), and the other types still refuse unknown members. The free properties come after the declared ones in `Control_t::Snapshot`, and `Describe()` says `"FreeProperties"` for such a type.

## Styles

Style sheets in the manner of CSS, written in JSON (`Style.h` has the full description). A sheet is an object of rules, `"selector": {declarations}`:

```json
{
  "*":             {"Text": "#e6e6e6", "FrameRounding": 3},
  "Button":        {"Button": "#2d4f8a", "ButtonHovered": "#3a63a8", "FramePadding": [10, 5]},
  "Button.danger": {"Button": "#8a2d2d", "ButtonHovered": "#a83a3a"},
  "Text, .muted":  {"Text": "rgba(200, 200, 200, 0.6)", "Font": "Small"},
  "#Send":         {"Opacity": 0.8}
}
```

- **Selectors**: `*` (0), `Button` (type, 1), `.danger` (class, 10), `Button.danger` (type and class, 11), `#Send` (the `Name`, 100); several separated by commas share one block. No descendant selectors, no pseudo classes
  (refused with a message). The `Class` property of a control is a list of classes separated by spaces (`"Class": "danger big"`); `.danger` matches one of them.
- **Declarations**: the names of ImGui without the prefix. Every `ImGuiCol_` is a color (`Text`, `WindowBg`, `Button`, `ButtonHovered`, `FrameBg`, `Border`...). Every `ImGuiStyleVar_` except `Alpha` is a number, or `[x, y]` for a pair (a single number gives both axes):
  `WindowPadding`, `FramePadding`, `ItemSpacing`, `WindowRounding`, `FrameRounding`, `FrameBorderSize`... Sizes, paddings and roundings are pixels and cannot be negative; the alignments are between 0 and 1. Besides: `Opacity` (0 to 1,
  *multiplied* with the opacity of the enclosing styles: it sets `ImGuiStyleVar_Alpha` to `current alpha * opacity`), `Font` (a name registered by the host) and `FontSize` (pixels, greater than 0, the unscaled base size). A
  value is always a literal (no binding). `DescribeStyleProperties()` lists every name with its type and limits for the tools. Colors: `#rgb`, `#rgba`, `#rrggbb`, `#rrggbbaa`, `rgb(r, g, b)` (0 to 255), `rgba(r, g, b, a)` (a from 0 to 1), `transparent`.
- **Errors** are `LoadError_t` with the JSON pointer of the value (`/Styles/Button/Text`, `/Content/Children/2/Style/FramePadding/1`, `/Button/Font`): unknown property, wrong kind, invalid color, a number out of range, an unknown font, an invalid selector (pointer of the rule). All the
  errors are collected; a sheet is all or nothing.

### The three layers and the cascade

| Layer (low to high) | Where | When it is resolved |
| --- | --- | --- |
| global sheet | `UiHost_t::SetGlobalStyles(json)` (the content of a `Styles.json`, which DiskViewSource_t hot reloads) | the first time a control description is drawn with a given sheet |
| `Styles` of the view | a member of the root object, next to `Type` and `ShowWhen` | when the view is compiled |
| `Style` of the control | the **inline style**: a block of declarations on a node, `{"Type": "Button", "Style": {"Button": "#8a2d2d"}}` | when the view is compiled |

- A layer overrides the layer below it **declaration by declaration**, whatever the specificity: a `Button` rule of the view beats a `#Send` rule of the global sheet for the properties it declares, and the others still come from the global sheet.
  Inside a layer, the more specific selector wins (name over class over type over `*`), and for the same specificity the later rule of the document.
- "The properties of the control" in the cascade means the inline `Style`, a base property of every control (like `Name`, `Class`, `Visible`, `DataContext`; literal only, declared in the table of every type, listed by `Describe()`). The other
  properties of a control (`Text`, `Width`...) are not styles.
- The `Styles` of a view are read before its controls (every control resolves the rules when it is compiled): their errors come first in the list, then those of the controls in document order. A loader reads them only when `"Styles"` is in
  `LoadOptions_t::ViewProperties` (`UiHost_t` does it); `LoadOptions_t::Fonts` is where a `Font` is looked up.

### Application

`Control_t::Draw` resolves the style of the control, then (inside its ImGui identifier) pushes it with a `StyleScope_t` (`PushStyleColor` / `PushStyleVar` / `PushFont`) and pops exactly what was pushed whatever way `Draw` is left. The
state of the stacks that ImGui's error recovery restores after an exception of `OnDraw` is stored *after* the push, so a control that throws is popped by the scope, once. An invisible control returns before the push: it and its children push
nothing. The style is **inherited**: the descendants of a control are drawn inside its pushes (a `Text` color on a `Window` colors its content; a `Window` rule is pushed before `Begin`, so `WindowPadding`, `WindowRounding` and `WindowBg` apply to the
window itself). A host control that draws its own children gets this for free; one that wants to push a style of its own uses `StyleScope_t`.

### The global sheet changes

`UiHost_t::SetGlobalStyles(json)` is all or nothing (a sheet in error is returned with its pointers and the previous one stays); `ClearGlobalStyles()` removes it. The frame hands the sheet in use to each view it draws
(`View_t::SetGlobalStyles`), and every `ControlDesc_t` keeps the resolution of the last sheet it saw (`ControlDesc_t::EffectiveStyle`, keyed by `StyleSheet_t::Id()`, which is unique per sheet). So a **loaded view sees a new sheet at its next frame,
without being reloaded**: each control description resolves the new sheet once (all the instances of a template share it), and a frame with an unchanged sheet matches no rule (`StyleSheet_t::ResolveCount()` is how the tests check it).
What the user changed in the views (window positions, typed text) is untouched, since no control is rebuilt. When the host replaces a *view* (ViewStore_t) the new view takes the sheet at its first frame like any other.

### Fonts

Fonts are provided by the host (the views only name them): `UiHost_t::Fonts().Set("Small", font)` registers an `ImFont*` under a name (letters, digits, `_`); a style says `"Font": "Small"`. A style keeps the *slot* of the name, not the font: when the
host rebuilds its atlas (the renderer was reset) it calls `Set` again with the new font and every loaded style follows at the next frame. `Remove(name)` (before the font is destroyed) makes the styles stop pushing a font; a later `Set` brings them back.
A sheet or a view that names an unregistered (or removed) font is refused at load time, so fonts are registered before the sheets are set. The fonts belong to the host's atlas and must be valid when a frame runs.

Not done: named variables (`"Primary": "#2d4f8a"` reused by several rules), pseudo classes (`:hover`), bound style values (an opacity that follows a ViewModel: bind the `Opacity`/`Alpha` property of the control that needs it, e.g. a notification window).

## UiHost_t

One `UiHost_t` ties together what an application needs to show views: it owns the `ViewModelRegistry_t`, the `ControlRegistry_t`, the `ConverterRegistry_t`, the views and the "overlay is open" state, and it
has the frame. The application creates one per life of its queue.

```cpp
OverlayUi::UiQueue_t queue;                         // the host's, it outlives the UiHost_t
OverlayUi::UiHostOptions_t options;
options.Platform = &platform;                       // an IHostPlatform_t of the application (null: NullHostPlatform_t)
// in the queue (a task, or a frame held):
OverlayUi::UiHost_t host(queue, options);           // borrows the queue and the platform
host.ViewModels().Register("Inventory", viewModel);
host.Controls().Register<MyControl_t>("MyControl");
host.Converters().Register("Shout", convert);
auto added = host.AddView("Inventory", json);    // !added.Ok(): added.ErrorText(), added.Errors (pointer + message), nothing was added
host.RemoveView("Inventory");  host.FindView("Inventory");  host.GetShowWhen("Inventory");

// any thread (a hotkey, an application callback): record a request
host.RequestToggle();  host.RequestOpen(true);

// the render thread, once per rendered frame, inside an ImGui frame (between NewFrame and Render):
OverlayUi::FrameStats_t stats = host.Frame();       // takes the execution lock itself
```

- **Lifetime.** The queue and the platform are borrowed and must outlive the host. The host is created and destroyed in the queue (asserted). Destroying it destroys the views, then the registries, and never calls
  the platform (the renderer may be gone). A new life of the UI (a new queue) makes a new host: nothing of the old one is kept.
- **`Frame()`** is the only way the host draws. It takes the execution lock (`EnterFrame`, recursive), runs the pending handlers (`RunPending(PendingBudget)`, 2 ms by default), loads the ImGui settings if this is a new
  ImGui context, applies the requested open state, then draws the visible views in the order they were added. A handler posted *during* a frame (by a control, a command) runs in the next frame. It draws nothing, and
  says so in `FrameStats_t::Drawn`, when the queue is stopped, when called from inside a frame, or without an ImGui context (the handlers still ran).
- **Open.** The overlay "open" state belongs to the host. `RequestOpen(bool)` / `RequestToggle()` (any thread) only record a request; the frame applies it: after the handlers, before the views. `IsOpen()` is the applied state,
  `IsOpenRequested()` the asked one. `IHostPlatform_t::OnOverlayOpenChanged(bool)` is called once per *effective* change, in the frame (a request that changes nothing, or two toggles between two frames, call nothing).
  `Close(notifyPlatform)` closes at once without a frame, for the adapter that loses its renderer while the overlay is open.
- **`ShowWhen`.** A view-level property: a member of the root object of the JSON, next to `Type`, not a property of the root control. `"Always"`: drawn every frame (notifications, FPS counter). `"OverlayOpen"`: drawn only
  while the overlay is open. It is the default: a view that says nothing never covers the game unasked. Any other value is a load error at `/ShowWhen`.
- **Data context.** The host gives the views no data context: the root control picks its ViewModel in the host's registry with `"DataContext": "{Binding ViewModel=Name}"`.
- **Adding a view.** `AddView(id, json)` (or `AddView(id, DocValue_t)` for a document parsed elsewhere) parses, compiles, checks `ShowWhen`, then creates the controls; all or nothing, the host's controls are only created
  when the whole document is valid. It refuses an empty id and an id that exists (`AddViewStatus_e`). `AddView` and `RemoveView` may be called while the views are being drawn (a command of a view): a view added there is
  first drawn in the next frame; a view removed there is gone for `FindView` at once and destroyed when the loop is over.
- **`IHostPlatform_t`** (`HostPlatform.h`), called in the queue only: `OnOverlayOpenChanged(bool)` (capture or release the game's input), `GetSettingsPath()` (the ImGui settings file; empty: none) and `Now()` (the clock,
  read by the ViewModels through `UiHost_t::Now()` so that a test can drive time). The host loads the settings file the first time it runs with a given ImGui context (it sets `IniFilename` to null so that ImGui does not
  write it) and saves it when the overlay closes and on `SaveSettings()`; `OnImGuiContextChanged()` makes the next frame load it again (a new context is also noticed by its address and its frame count). An exception from the
  platform is reported (`ReportUiError`) and ignored.
- **Custom renderers**: the host owns a `CustomRendererRegistry_t` (`CustomRenderers()`) and gives it to its loader.
- **Styles.** `Fonts()` (names to `ImFont*`), `SetGlobalStyles(json)` / `ClearGlobalStyles()` / `GlobalStyles()`, and `"Styles"` as a view-level property next to `ShowWhen`: see Styles above.
- **Runtime loading.** `ViewStore()` replaces a view by layer and `DiskViewSource_t` watches a folder: see "Runtime loading".

## Runtime loading

A view can be replaced while the application runs, without restarting it and without touching its models. Each view id has up to three **layers**,
the highest present one is displayed:

| Layer | Who sets it | Typical source |
| --- | --- | --- |
| `Embedded` | `UiHost_t::AddView`, `ViewStore_t::SetView(id, ViewLayer_e::Embedded, json)` | the views compiled into the binary (`overlay_ui_embed_views`) |
| `Disk` | `DiskViewSource_t` (a watched folder), or `SetView(id, ViewLayer_e::Disk, json)` | `<folder>/<Id>.json`, edited by a designer or a user |
| `Runtime` | `SetView(id, ViewLayer_e::Runtime, json)` | a document built or received by the application (an editor, a tool, an MCP client) |

```cpp
OverlayUi::ViewStore_t &store = host.ViewStore();                       // any thread; serialized with the frame
OverlayUi::SetViewResult_t r = store.SetView("Inventory", OverlayUi::ViewLayer_e::Runtime, json);
if (!r.Ok)
    log(r.Message, r.Errors);                                            // every error with its JSON pointer; nothing changed on screen
store.ClearView("Inventory", OverlayUi::ViewLayer_e::Runtime);          // the Disk or Embedded layer is displayed again
store.GetViewSource("Inventory");                                       // the displayed layer, its text and its revision

OverlayUi::DiskViewSource_t watcher(host, queue, "ui");                 // outside the queue; Stop() before destroying the host
```

- **Atomic.** `SetView` parses outside the UI queue (on a worker when called from a command), then compiles and creates the controls under the
  execution lock. An invalid document (syntax, unknown control, bad binding, refused style) leaves every layer and the displayed view unchanged.
  Setting a layer that is not the highest one stores it without changing what is displayed.
- **State kept.** The new controls take the state of the old ones by `Name` (`View_t::SaveState` / `RestoreState`): what the user typed, the selected
  tab, a closed window. Window positions and sizes are ImGui's and follow the window name. The models are the application's: they are not touched.
- **Watched folder.** `DiskViewSource_t` scans the folder about once a second (or once, with `hotReload = false`): `<Id>.json` is the Disk layer of
  the view `<Id>`, `Styles.json` the global style sheet. A file that disappears clears its layer (or the sheet). A file that is refused (a save
  half way, a mistake) is logged and the last good version stays displayed. Names are compared exactly, on every system (two files that differ
  only by their case are two files on Linux): `overlay.json` is the view `overlay`, not `Overlay`. Because Windows does not tell them apart, a
  file whose name differs from a view only by its case, a `styles.json` and an extension `.JSON` (which is not read) are logged once.
- **Trust.** A ViewModel property exists to be displayed, so a Disk or Runtime view has the same rights as an embedded one: read, write and
  commands on every registered member, and the MCP tools see and read every registered member. An agent could read anything displayed through the
  `overlay_*` / `imgui_*` tools anyway. A secret must not be a readable property: a sensitive input field uses a getter that returns an empty
  value while the setter keeps the value. Whether the views on disk are trusted is the host's choice: it runs a `DiskViewSource_t` on the override
  folder or not (`OverrideLoaded` reports it to the tools).
- **Diagnostics.** Every refusal and every binding error is journaled by view in `UiHost_t::Diagnostics()` (`Entries()`, `LastErrors()`);
  `DescribeViews()` gives each view's layers, displayed layer and last error. `DiagnosticsViewModel_t` with `views/Diagnostics.json` shows them in the
  overlay.
- **Styles at runtime.** `SetGlobalStyles` replaces the theme of every loaded view at their next frame, without rebuilding a control; a refused sheet
  keeps the current one. The `Styles` of a view and the inline `Style` of its controls are part of its document: they change with it.

## Tools (MCP)

`RegisterUiTools(host, registry, options)` (`OverlayUi/Tools.h`) fills a `ToolRegistry_t` with tools that inspect and change the UI while the
application runs. The registry is transport independent: `McpBinding_t` (`OverlayUi/InGameOverlay/McpBinding.h`) publishes it through the MCP server
of InGameOverlay, next to its own `imgui_*` tools (the drawn ImGui windows and items, clicks and text input). The tools run on the UI queue; their
arguments and results are JSON, and an error is returned as text (for a refused document: `{"message", "errors":[{"pointer","message"}]}`).

| Tool | Needs | Does |
| --- | --- | --- |
| `ui_list_views` | | The views, their layers, the displayed layer, their status and last error. |
| `ui_get_view` | | The JSON of a view and its `revision`: the displayed layer, or `layer` (`Embedded`, `Disk`, `Runtime`). A part only with `pointer` (a JSON pointer) or `name` (the control with that `Name`): the `node` and its `pointer`. `depth` outlines it: the controls more than `depth` levels below become `{Type, Name, $pointer}` stubs. |
| `ui_view_tree` | | The control tree of a view, with the resolved values of the properties, the rectangles and the last drawn frame. |
| `ui_list_controls` | | The control types and their properties (what a document may use). |
| `ui_list_viewmodels`, `ui_read_viewmodel` | | The members of the models, and their values (`path` into lists and children). |
| `ui_diagnostics` | | The journal of load and binding errors. |
| `ui_get_styles` | | The global style sheet, members in their order (`{"sheet": null}` when there is none), or one rule with `selector` (its `index` among the rules). |
| `ui_list_style_properties` | | The style declarations (name, type, limits) and the registered font names. |
| `ui_get_paths` | | The override folder: its path, whether it exists, whether the host loads it and hot reloads it, whether the save tools may write it, and the files of a view (`id`) and of the theme. For an agent that writes the files itself. |
| `ui_set_view` | `AllowWrite` | Creates or replaces a view in the Runtime layer, atomically. Answers the new `revision`; with `revision`, refused unless the displayed document is still that one. |
| `ui_patch_view` | `AllowWrite` | Applies a JSON Patch (RFC 6902) to the displayed document and sets the result as the Runtime layer. With `pointer` or `name`, the paths of the operations are relative to that node; with `revision`, as `ui_set_view`. |
| `ui_remove_view` | `AllowWrite` | Removes the Runtime layer: the layer under it is displayed again. |
| `ui_set_overlay_open` | `AllowWrite` | Asks the host to open or close the overlay. |
| `ui_set_styles` | `AllowWrite` | Replaces the global style sheet, atomically: a refused sheet keeps the current one. |
| `ui_patch_styles` | `AllowWrite` | Applies a JSON Patch to the global sheet (paths `/<selector>/<declaration>`; an added rule goes last), atomically like `ui_set_styles`. |
| `ui_clear_styles` | `AllowWrite` | Removes the global style sheet. |
| `ui_save_view` | `AllowSave` | Writes the Runtime document of a view to `<OverrideDirectory>/<id>.json` (the Disk layer). Asynchronous: call it again with the same id for the outcome. |
| `ui_save_styles` | `AllowSave` | Writes the global sheet to `<OverrideDirectory>/Styles.json`. Asynchronous: call it again for the outcome. |

- **Members.** The tools see and read every registered member of the models, like a view does (see "Runtime loading", "Trust").
- **Order.** The members of the documents keep their order through the tools (the rules of a sheet cascade by document order).
- **Parts and revisions.** An agent reads only the part of a view it changes (`ui_get_view` with `pointer`, `name`, `depth`) and patches it
  relative to that node (`ui_patch_view` with `pointer` or `name`). The revision read with it (unique per layer document, so a reloaded Disk
  layer has a new one) makes the write refuse a document that changed since, instead of patching the wrong control. A part is a convenience
  for the caller: every write still compiles the whole document, all or nothing.
- **Limits.** `MaxResponseBytes` (64 KB) and `MaxPageSize` (100, with `offset` / `limit`) bound the answers.
- **Override folder.** `OverrideDirectory` is where the saves go, usually the folder a `DiskViewSource_t` of the host reads, so that a save
  survives a restart. The host says what it does with it in `OverrideLoaded` (a `DiskViewSource_t` reads it) and `OverrideHotReload` (that source
  follows its changes): `ui_get_paths` reports both, so that an agent knows whether a file it writes there is picked up at once, at the next
  start, or not at all.

## Embedded views

The views an application ships are JSON files of its source tree, compiled into its binary: `overlay_ui_embed_views` (a CMake function of the library, `cmake/OverlayUiEmbedViews.cmake`, defined by
`add_subdirectory` or `find_package(OverlayUI)`) turns them into a C++ source, and `EmbeddedViews_t` reads the table. They are the `Embedded` layer of
the store (see "Runtime loading"), which the files of a watched folder and the documents given by code override.

```cmake
# overlay_ui_embed_views(<target> [NAME <identifier>] [<file.json>...])
file(GLOB view_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/overlay/views/*.json")
overlay_ui_embed_views(my_target ${view_files})
```

```cpp
#include <OverlayUi/EmbeddedViews.h>
OVERLAYUI_DECLARE_EMBEDDED_VIEWS(Default)               // global scope: declares OverlayUi::GetEmbeddedViews_Default()

// in the queue, the loop that loads them:
for (const OverlayUi::EmbeddedView_t &view : OverlayUi::GetEmbeddedViews_Default().Views())
    host.AddView(view.Name, view.Content);              // the name is the file name without its extension
```

- **What the function does.** It adds one generated source to `<target>` (`<binary dir>/overlay_ui_embedded_views/<target>_<NAME>.cpp`), links `<target>` with `Nemirtingas::OverlayUi`, and registers a build step
  that runs `overlay_ui_embed_views_tool` on the files. The source holds one `static const unsigned char` array per file (16 bytes per line, so no string literal and no limit of the compiler on the size of a view:
  C2026 stops MSVC at 16 380 bytes) and a table of `EmbeddedViewData_t` (`Name`, `Data`, `Size`: plain data, constant-initialised, nothing runs at start-up), and defines
  `OverlayUi::EmbeddedViews_t OverlayUi::GetEmbeddedViews_<NAME>()` (`NAME` defaults to `Default`; give two calls of one binary two names). The step depends on the files and on the tool: editing a view, or the list of
  files, regenerates the source and recompiles only that file.
- **Names.** The name of a view is the name of its file without the last extension (`views/Overlay.json` is `Overlay`): letters, digits, `_`, `-` and `.`. Files must be `.json`; a relative path is relative to the current
  source directory. Two files with the same name are a *configuration* error that shows both paths, and so are two names that differ only by their case (the same file on Windows and macOS, which the disk override
  has to treat as one). The table keeps the order of the files of the call: it is the order a host adds them in, which is their drawing order.
- **An empty list is fine**: the table is empty (`Count() == 0`). This is how an application prepares the call before it has any view. With `file(GLOB ... CONFIGURE_DEPENDS)` a view
  added to the folder later is embedded without touching the call.
- **Validation, at build time.** The tool parses every file with nlohmann-json, strictly and with the same flags as `ParseJsonDocument` (nothing after the value, no comment, no trailing comma, valid UTF-8), and, like
  the loader, refuses a repeated key in an object. It reports *every* bad file, writes nothing, and the build stops. A message is in the format of the compiler, so that an IDE makes it clickable:
  `views/Inventory.json(12,5): error: invalid JSON: syntax error while parsing object key - unexpected '}'; expected string literal` (MSVC), `.../Inventory.json:12:5: error: ...` (others);
  a repeated key has no position (the parser does not give one) but its JSON pointer: `error: invalid JSON: the key "Name" is repeated (at /Content/Children/0/Name)`. What only the host knows (the controls, the
  properties, the bindings, `LoadLimits_t`) is not checked there: it is `UiHost_t::AddView` that refuses such a view when it is loaded, with the JSON pointer of each error.
- **Why a tool and not CMake alone.** `string(JSON)` of CMake accepts comments, a trailing comma and garbage after the value, all of which the loader refuses: the build would pass and the view would fail at run time. A
  tool also generates the byte arrays at the speed of a compiler (a `file(READ ... HEX)` and a regular expression do not scale to a large view). The tool is `tools/embed_views.cpp`, standalone (it needs nlohmann-json
  only: no ImGui, no renderer), built by the build as an `EXCLUDE_FROM_ALL` target when a target embeds views, and runs on the machine that builds: it is not built when cross-compiling. A cross build gives a tool built
  for the build machine instead: `tools/CMakeLists.txt` builds it alone (with the host compiler and nlohmann-json, whose package of any architecture works), and
  `-DOVERLAYUI_EMBED_VIEWS_TOOL=<path>` makes it an imported target used by the function (a cross build script builds the tool once for the build machine, then passes
  its path to every cross build).
- **`EmbeddedViews_t`** (any thread: a table is immutable and has static storage duration, so the names and contents stay valid for the life of the program): `Count()`, `Empty()`, `Views()` (a vector of `EmbeddedView_t`:
  `Name` and `Content` as `std::string_view`), `Names()`, `Has(name)`, `Find(name)` (the content, or nothing; names are case sensitive). It does not depend on `UiHost_t`: the loop above is the application's. A table built by hand, from an array of `EmbeddedViewData_t` of static storage, is read the same way.

## Images and the InGameOverlay adapter

### `ImageStore_t` (`OverlayUi/ImageStore.h`, always built)

The application gives pixels and gets an `Image_t`; the image gives the `ImageRef_t` (texture id and size) that an `Image` control binds to.

```cpp
OverlayUi::ImageStore_t images;                                          // in the queue, one per life of the queue
auto pixels = std::make_shared<std::vector<uint8_t>>(rgba);             // RGBA, 4 bytes per pixel
std::shared_ptr<OverlayUi::Image_t> avatar = images.Add(pixels->data(), 64, 64, pixels);   // the last argument keeps the pixels alive
viewModel.Property("Avatar", [avatar]() { return avatar->Ref(); });     // read by the frame
```

- **Creation is deferred to the frame.** `Add` only records the pixels. `Image_t::Ref()` creates the renderer resource the first time a frame asks for it (an image that is never displayed costs no texture) and gives the texture of the resource: `0` (an invalid `ImageRef_t`, with the size of the pixels) until the renderer has loaded it, a few frames later. A control must draw "no texture yet". Outside a frame `Ref()` gives the last texture and creates nothing.
- **A frame** is `ImageStoreFrame_t frame(images)` (or `BeginFrame` / `EndFrame`): the adapter opens it around `UiHost_t::Frame()`; a test opens it itself.
- **Reset.** `ReleaseResources()` deletes every resource and keeps the images; the next frame that asks makes them again. The adapter calls it in the frame that follows `Ready` or `Reset`.
- **The last reference** (`shared_ptr<Image_t>`, dropped by any thread) hands the resource over to the next frame, which deletes it (`BeginFrame`): a resource is only deleted from the render thread, or by `Detach()` while it holds the frame. The pixels are released **after** the resource: the image keeps `owner` alive until then, because a `RendererResource_t` does not own what it was given.
- **The factory** (`IImageResourceFactory_t::Create(pixels, w, h)`, `IImageResource_t::TextureId()`) is all the store knows of the renderer. It is set by `SetFactory` (the adapter does it at `Attach` and takes it back at `Detach`, deleting every resource first: the renderer must still exist) and is borrowed. A test gives a fake one: `tests/image_store_test.cpp`.
- A creation that fails (a null resource, or an exception, which is reported) is not retried until the next `ReleaseResources()` (`Image_t::CreateFailed()`).
- **Replacing an image: `ImageSlot_t`.** A new image has no texture for a frame or more (later still with an asynchronous upload or a busy batch), so
  dropping the old image for the new one blinks. A ViewModel whose image changes holds an `ImageSlot_t` instead of a `shared_ptr<Image_t>`:

  ```cpp
  OverlayUi::ImageSlot_t Avatar;                                 // in the ViewModel
  Property("Avatar", [this] { return Avatar.Ref(); });
  Avatar = images.Add(pixels->data(), 64, 64, pixels);           // the old avatar stays on screen until this one is loaded
  ```

  `Ref()` gives the old image until the new one has its texture, then the new one, and drops the old one at that moment: its resource is deleted by
  the next `BeginFrame` (the renderer defers the GPU release past the frames in flight), its pixels after it. Keeping the last texture id elsewhere
  is not safe: the resource behind it is deleted with its image. The first image of an empty slot is shown at once (no texture until loaded); a
  replacement of a replacement still loading (A, B, C) drops B and keeps A until C is loaded; a new image whose creation failed replaces the old
  one at once (no stale image); a texture the renderer never delivers keeps the old image as long as the new one is pending; after
  `ReleaseResources()` or `SetFactory()` the new image is shown at once and the old one is not made again; `nullptr` empties the slot.

### SVG artwork (`OverlayUi/Svg.h`, the `Svg` and `SvgElement` controls)

The host registers SVG documents under a name; views show them with the `Svg` control and bind the fill, the stroke, the visibility and a transform
of the elements that have an `id`. The bytes are copied and validated by `Register`: the library never reads a file, a URL or a data URI, and a view
names a source, never a path.

```cpp
OverlayUi::UiHostOptions_t options;
options.Images = &images;                                   // the ImageStore_t that makes the textures (the adapter's)
OverlayUi::UiHost_t host(queue, options);
const OverlayUi::SvgResult_t registered = host.Svgs().Register("machine", bytesReadByTheApplication);
if (!registered.Ok())
    log(registered.Message);                                // "SVG source 'machine': line 3, column 5: element <image> is not supported"
```

```json
{ "Type": "Svg", "Source": "machine", "Width": 320, "Elements": [
    { "Type": "SvgElement", "Id": "lamp", "Fill": "{Binding LampColor}", "Visible": "{Binding LampOn}" },
    { "Type": "SvgElement", "Id": "needle", "Rotate": "{Binding Angle}" } ] }
```

- **Registration** is all or nothing: a refused document (malformed, outside the subset, duplicate ids, a limit) leaves the previous source of that
  name in place, and the message gives the line and column. A replacement or an `Unregister` is seen by the controls at their next frame; a source
  may be registered after the views that use it.
- **The accepted subset** (anything else is refused, never approximated). XML: UTF-8, optional `<?xml?>`, comments, the five predefined entities and
  character references; no DOCTYPE (so no entity declaration), no processing instruction, CDATA only in `<style>`. Elements: `svg` (root only), `g`,
  `defs`, `path`, `rect`, `circle`, `ellipse`, `line`, `polyline`, `polygon`, `linearGradient`, `radialGradient`, `stop`, `clipPath`, `style`, and
  `title` / `desc` (ignored); no `text`, `image`, `use`, `symbol`, `marker`, `pattern`, `mask`, `filter`, `script`, animation or foreign element.
  Attributes: the geometry of each element (`d`, `points`, `x`, `cx`, `r`, ...), `id`, `class`, `style`, `transform` (not on the root), `viewBox`,
  `preserveAspectRatio`, `version`, the SVG and XLink namespace declarations, gradient attributes with `href` / `xlink:href` to `#id` only, and the
  presentation properties `fill`, `fill-opacity`, `fill-rule`, `stroke`, `stroke-width`, `stroke-opacity`, `stroke-linecap`, `stroke-linejoin`,
  `stroke-miterlimit`, `opacity`, `display`, `visibility`, `clip-path`, `clip-rule`, `color`, `stop-color`, `stop-opacity` (no dashes: plutovg can
  loop without end on long dashed paths). Every number is within ±1e6 (LunaSVG computes in float); an element has at most 64 attributes. Every value is parsed with its grammar (numbers, lengths in `px`/`pt`/`pc`/`mm`/`cm`/`in`/`%`, opacities as numbers, colors `#hex`,
  `rgb()`, `rgba()`, CSS names, paints `none` / `currentColor` / color / `url(#id)` with an optional fallback, path data, transform lists). Style
  sheets (`<style>` and `style=""`): rules whose selectors are a type or `*`, `#id` and `.class`, joined by a space or `>`, in comma lists;
  declarations of the properties above with an optional `!important` (in `<style>` only: LunaSVG misreads it in a `style` attribute); no at-rule,
  escape, string, pseudo-class or attribute selector. An empty rule is dropped (LunaSVG would stop reading the sheet there). Ids are unique
  and match `[A-Za-z_][A-Za-z0-9_-]*`.
- **Security boundary.** LunaSVG 3.5.0 (the vcpkg port) has no switch to disable its file loading (`<image>`, fonts for `<text>`). The validator is a
  strict XML and CSS parser written for the subset above, not a substring filter, and LunaSVG only receives the canonical text re-serialized from
  what was validated: no element, attribute or value that loads a resource can reach it.
- **Overrides** (`SvgElement`, or `SvgElementOverride_t` with `SvgInstance_t`) belong to one instance: two `Svg` of the same source never see each
  other's. `Fill` / `Stroke` take a color of the OverlayUI syntax (`TryParseColor`: `#rgb`, `#rrggbbaa`, `rgb()`, `rgba()`; not CSS names); the color
  replaces the paint and its alpha replaces `fill-opacity` / `stroke-opacity`, over every rule of the document, `!important` included; descendants
  inherit it unless they have their own. `Visible` false is `display: none` (the descendants are hidden too); true keeps the document's visibility
  (a hidden ancestor stays hidden). The transform is applied in the coordinates of the element's parent, after the element's own transform:
  `M = Translate(TranslateX, TranslateY) * Rotate(Rotate degrees) * Scale(ScaleX, ScaleY) * M_element` (column vectors; rotation and scale around the
  origin of the parent coordinates); ancestors still apply. Only `g` and the shapes can be transformed. A component that is not finite or beyond
  ±1e6, or a binding that does not convert, ignores the whole transform. Every raster is made from the registered source: removing an override gives the document back,
  nothing accumulates.
- **Diagnostics.** An unknown id, an invalid color, an invalid transform, a child that is not an `SvgElement`, a missing source, a refused size or an
  exhausted budget are reported through the queue (`ReportUiError`) once, until they change; a frame without problem resets that, so a later one is
  reported again. The override concerned is ignored; for a missing source, a refused size or the budget the control draws an empty space of its size,
  never the previous image. A view refuses an `Svg` without `Source`, a bound `Source` and an `SvgElement` without `Id`.
- **Rasterization.** The size of the control times `ImGuiIO::DisplayFramebufferScale`, in physical pixels; the document (its `viewBox`) is scaled
  uniformly to fit and centered. Pixels are straight (not premultiplied) RGBA without row padding, what `ImageStore_t` gives the renderer; the
  conversion from LunaSVG's premultiplied ARGB keeps the color of anti-aliased edges. A raster is made again only when the source, the overrides or
  the size change; otherwise the same `Image_t` is drawn, without upload.
- **Limits** (`UiHostOptions_t::SvgLimits`, defaults): 1 MiB per source, 64 sources and 8 MiB of sources per host, 4096 elements and 64 levels of
  nesting per source (never more than 256), 2048 pixels per axis and 4194304 pixels per raster, and 64 MiB of rasters per host. A raster counts 8
  bytes per pixel (its RGBA pixels and the texture made from them) from its rasterization until the store releases its pixels, after the texture was
  deleted by the next frame: a resized or destroyed instance keeps counting until then, and a raster refused by the budget is retried at the next frame.
  The memory LunaSVG needs while it renders (its own bitmap, and a layer per group with an opacity or a clip, up to the raster size each) is transient
  and **not** counted: keep the nesting of such groups shallow in large rasters.
- **Lifetime.** Each instance keeps one raster and its image in an `ImageSlot_t`: while the renderer loads the texture of a new raster (a few
  frames), the previous image stays on screen, so a change of the overrides or of the size never draws an empty frame. The store makes the texture in the frame, makes it again after
  `ReleaseResources()` (renderer reset) without rasterizing again, and deletes it in the frame after the image is dropped. Without an `ImageStore_t`
  (`UiHostOptions_t::Images` null) the control draws an empty space and says so once.
- `tests/svg_source_test.cpp` and `tests/svg_control_test.cpp` cover all of this; `examples/runtime_reload` shows it (window "SVG bindings").

### `InGameOverlayPlatform_t` (`OverlayUi/InGameOverlay/Adapter.h`, `OVERLAYUI_WITH_INGAMEOVERLAY`)

The platform of a `UiHost_t` in a game, and the plug between the host and a `RendererHook_t`. It is the only part of the library that includes the headers of InGameOverlay. It calls the hook it is given and nothing of the InGameOverlay library: a host that has no `Nemirtingas::InGameOverlay` target can pass the directory of the headers in `OVERLAYUI_INGAMEOVERLAY_INCLUDE_DIR`, as the tests do. The option defaults to ON when the target exists or the bundled ImGui is used, and to OFF otherwise.

```cpp
// In the queue, in this order:
OverlayUi::ImageStore_t images;
OverlayUi::InGameOverlayOptions_t options;
options.SettingsPath  = iniPath;                       // ImGui settings (window positions); empty: none
options.Images        = &images;                       // gets the factory of the hook while attached
options.OnOpenChanged = [](bool open) { /* push GameOverlayActivated_t */ };
OverlayUi::InGameOverlayPlatform_t platform(queue, options);
OverlayUi::UiHostOptions_t hostOptions;
hostOptions.Platform = &platform;
OverlayUi::UiHost_t host(queue, hostOptions);

// A thread that is not in the queue (the renderer detection), with the hook found by InGameOverlay:
platform.Attach(host, hook, {{InGameOverlay::ToggleKey::SHIFT, InGameOverlay::ToggleKey::F2}, fontAtlas});   // false: nothing is attached, the hook is still yours

// Any thread (a hotkey, an application callback). Dropped when no renderer is ready:
platform.RequestToggle();  platform.RequestOpen(true);

// Shutdown, from a thread that is not in the queue, no lock held:
platform.Detach();            // waits for the frame, gives everything back
hook->Release();              // the application's, after Detach, with no lock
// then, in the queue: destroy the host, the platform, the images.
```

- **`Attach(host, hook, options)`**: with the frame held, records the host and the hook and gives the `ImageStore_t` its factory; then sets `hook->OverlayProc` and `hook->OverlayHookReady` (the hook is not started yet) and calls `hook->StartHook` with the key combination (`RequestToggle`), the keys (Shift + F2 by default: InGameOverlay refuses to start without any) and the font atlas. If `StartHook` fails it undoes the first step and returns `false`; the hook is **not** released by the adapter. Not from the queue (asserted in Debug).
- **`OverlayProc`** (render thread): takes the frame (`EnterFrame`), then, when attached and ready, opens the `ImageStore_t` frame (after deleting the textures if `Ready` or `Reset` came) and calls `UiHost_t::Frame()`. When detached, or when the renderer is not ready, it only runs the pending handlers (2 ms), so that they are not starved.
- **`OverlayHookReady`** (render thread, or the thread that calls `Release()`): takes the frame and **only records the state**. `Ready` and `Reset`: `UiHost_t::OnImGuiContextChanged()`, and "the textures are made again by the next frame". `Removing` (before InGameOverlay destroys the ImGui context): `SaveSettings()`, `Close(true)` (the platform gives the inputs back), then every texture is deleted, all while the hook exists. Once detached it does nothing.
- **`Detach()`**: takes the frame (so it waits for the frame in progress; afterwards `OverlayProc` does nothing and no handler reaches the hook), then, while the hook exists: `SaveSettings()`, `Close(true)`, deletes every texture, takes the factory back. It returns. The application then calls `hook->Release()` with no lock held (`Release` does not wait for a frame; the `Removing` it sends is ignored by a detached platform), and only then destroys the host and the platform: the callbacks of the hook are bound to the platform until the hook is released. Not from the queue and not from the frame (asserted in Debug).
- **The settings are saved only if a frame has run since `Ready`** (that frame loaded the file): a `Removing` right after `Ready` does not overwrite the settings with an empty file.
- **Requests.** `RequestOpen` / `RequestToggle` go to `UiHost_t::RequestOpen` / `RequestToggle` while an attached renderer is ready, and are **dropped** otherwise (an overlay cannot open without a renderer, and the request must not wait to open at a surprising moment). `Detach()` and `Removing` close the host, which also cancels a request that was waiting for a frame.
- **`OnOverlayOpenChanged(open)`** (the `IHostPlatform_t` of the host): `HideAppInputs(open)` and `HideOverlayInputs(!open)` on the hook, `ImGuiIO::MouseDrawCursor` and `NoMouseCursorChange` (when an ImGui context exists), then `options.OnOpenChanged(open)` (an exception is reported and ignored).
- What the adapter does **not** do, and the application keeps: release the hook, create the font atlas, set the screenshot callback (before `Attach`; clear it after `Detach`).
- **Not fixable from here**: InGameOverlay does not synchronise `Release()` (nor the deletion of a `RendererResource_t`, which pushes into a vector of the hook that the render thread reads in `Present`) with a `Present` running on another thread. The adapter keeps a strict discipline (resources deleted in the frame, or by `Detach` with the frame held) and cannot close that window.
- Tests: `tests/adapter_test.cpp` drives the adapter with a fake `RendererHook_t` (the abstract class of the public header: no InGameOverlay library, no renderer). Nothing of this has run against a real renderer.

## Examples

| Example | Shows |
| --- | --- |
| `examples/standalone` | A consumer without renderer: a view, an application model, the value a control would draw. Builds against the installed package when configured on its own. |
| `examples/runtime_reload` | A Win32 / Direct3D 11 window: views embedded in the binary, themes switched at runtime, a view edited and applied while the application runs, a watched folder hot reloading views and styles, the diagnostics view, and two instances of an SVG with bound element overrides (with a Direct3D 11 `IImageResourceFactory_t`). See its `README.md`. |

Build them with `-DOVERLAYUI_BUILD_EXAMPLES=ON`.

## Tests

See `tests/README.md`.

## Third-party licenses

| Component | License | Where |
| --- | --- | --- |
| [Dear ImGui](https://github.com/ocornut/imgui) | MIT | Through InGameOverlay or the application. |
| [nlohmann-json](https://github.com/nlohmann/json) | MIT | vcpkg (`share/nlohmann-json/copyright`). |
| [LunaSVG](https://github.com/sammycage/lunasvg) 3.5.0 | MIT | vcpkg (`share/lunasvg/copyright`). |
| [plutovg](https://github.com/sammycage/plutovg) 1.3.3 | MIT | vcpkg (`share/plutovg/copyright`), a dependency of LunaSVG. |

An application that ships OverlayUI ships these notices with it.

### Additional design controls

- `Card`: padded rounded child surface; bindable `Header`, `Width` (default -1: available width), `Height` (0: automatic).
- `Toggle`: switch with the CheckBox contract (`Text`, `IsChecked`, TwoWay editing, Enabled, Tooltip); named literal state survives view replacement.
- `Avatar`: `Source` image or `Text` initial fallback, `Size` (48 by default), optional `Online` dot; image ownership stays with the host.
- `Transition`: container fading its children on appearance over `Duration` seconds (default 0.18), optionally moving from `OffsetY`; uses the ImGui frame clock.
- `SearchBox`: alias of TextBox with the same binding/edit contract.
- `Button.IsSelected`: persistent selected appearance for navigation.
- `Window.ConstrainToViewport`: optional size/position limits. `RememberPlacement=false` lets responsive bound geometry take precedence over saved pixel placement.

A command that empties the bound text (a Send button) needs nothing else: once the user is out of the box, it shows the model again. While
the user types in the box, the buffer stays the truth; to empty a box when Enter submits it, use `ClearOnSubmit`.

`TextBox`, `SearchBox` and `MultilineTextBox` also implement the public interface in `<OverlayUi/TextInput.h>`, for host code that holds the
control (not for ViewModels): `Clear()`, in the UI queue, empties the editor and its writable TwoWay text binding on the next draw, including
while it is focused or just deactivated.

```cpp
if (auto *text = dynamic_cast<OverlayUi::TextInput_t *>(view.FindByName("Message")))
    text->Clear();
```

Resolve controls again after replacing a view; do not retain their pointers across reloads.
