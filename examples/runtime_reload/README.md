# runtime_reload

OverlayUI in a plain Win32 / Direct3D 11 window (Windows only), built with the bundled Dear ImGui and its Win32 and Direct3D 11 backends.

```sh
cmake -S . -B build/dev -DOVERLAYUI_BUILD_EXAMPLES=ON -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows-static
cmake --build build/dev --config Release --target overlay_ui_runtime_reload
build/dev/examples/runtime_reload/Release/overlay_ui_runtime_reload.exe [watched folder] [themes folder]
```

Without arguments the example uses `live/` and `themes/` of this source folder, so editing a file of the checkout shows at once.

## What it shows

| Window | Model | Shows |
| --- | --- | --- |
| Demo | `DemoViewModel_t` | Bindings both ways (a text box, a slider, a progress bar), commands with a `CanExecute` (Reset is disabled at 0), a list and a `SubmitCommand` (Enter adds the text to the list), classes styled by the themes (`title`, `muted`, `danger`). Every member is `Public`: a view loaded from the disk or typed in the editor may use them. |
| Themes | `ThemesViewModel_t` | The style sheets of the themes folder applied as the global sheet: the views stay loaded and their controls take the new style at the next frame. Apply reads the file again, so a theme can be edited and re-applied. `Broken.json` shows a refused sheet: the errors are listed with their JSON pointer and the current theme stays. |
| View editor | `EditorViewModel_t` | A view replaced at runtime. Load copies the document of the displayed layer, Apply sets it as the Runtime layer (an invalid document is refused and listed, the view on screen does not change), Revert removes the Runtime layer, Save to disk writes `<View>.json` to the watched folder (the Disk layer, picked up by the watcher). |
| SVG bindings | `MachineViewModel_t` | Two `Svg` controls of the source `machine` (`svg/machine.svg`, read by the application and registered with `UiHost_t::Svgs().Register`). The first has no override and a width bound to a slider (its height follows the aspect ratio). The second (`Width` and `Height` -1) fills what is left of the window, so it follows the window when you resize it (the document stays fitted and centered), and binds the lamp's color (a `#rrggbbaa` text, empty for the document's) and visibility, and the needle's and the fan's rotation. The textures are made by a small Direct3D 11 `IImageResourceFactory_t` of `main.cpp` through the `ImageStore_t` of the host. |
| UI diagnostics | `DiagnosticsViewModel_t` (the library's) | The number of views and of journaled errors, and the last one. It has no `ShowWhen`: it is drawn while the overlay is open, which the example requests at start-up. |

## Things to try

1. Type in the Demo text box, then in the editor: Load, change a `Text` or move a control, Apply. The controls are replaced; the text you typed,
   the count and the list are kept.
2. Break the document (remove a brace, misspell a control type, bind an unknown member) and Apply: refused, with the pointer of each error.
3. Replace `{Binding Name, Mode=TwoWay}` by `{Binding Secret, Mode=TwoWay}` for a member the model does not expose: refused (`InvalidBinding`).
4. Copy `themes/Dark.json` to `live/Styles.json`, edit a color and save: the whole UI follows. Delete it: back to the theme of the Themes window.
5. Save to disk from the editor, then edit `live/Demo.json` in your editor and save: the window follows. Delete the file: the embedded view comes back.
6. In SVG bindings: resize the window (wider, taller, very narrow) and watch the second machine fit itself, centered; move the width slider of the
   first one. Type a color (`#ff000080`), clear it, untick the lamp, move the needle, start the fan: only the second machine changes. Type an invalid color: the lamp keeps the document's color and the console reports it once.
