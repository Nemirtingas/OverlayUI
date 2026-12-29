# Making a change

## Adding things

- **A control**: `src/controls/<Name>.cpp` with `Register<Name>`, declared in `BuiltIns.h`, called from `BuiltIns.cpp`, listed in
  `CMakeLists.txt`. Derive from `SimpleControl_t` for an input widget (`Enabled`, `Width`, `Tooltip`). Document it in the "Built-in
  controls" table of `README.md` and in `.claude/skills/overlayui-design/references/views.md`; test it in the suite of its family
  (design controls: `design_controls_test`).
- **A tool**: name, argument whitelist, handler, schema and description in `src/Tools.cpp`; read tools always registered, write tools under
  `AllowWrite`, file writes under `AllowSave` (asynchronous, through `SaveFileAtomically`). Format its result like the other tools. Test it in
  `tests/tools_test.cpp` (it checks the number of tools per option). Document it in `README.md` ("Tools (MCP)") and in
  `.claude/skills/overlayui-design/references/tools.md`.
- **A test suite**: `tests/<name>_test.cpp` with `ControlTestSupport.h` (`CHECK`, `TEST_CASE`, `RunTests`) and `ImGuiTestContext_t` for
  drawing; one line in `tests/CMakeLists.txt`, one row in `tests/README.md`. Make a new test fail once without the fix before trusting it.

Compatibility to keep: `Toggle` follows the `CheckBox` contract (literal and TwoWay state), `SearchBox` is a `TextBox`, `Transition` runs on
the frame clock.

## Before committing

- Build without the adapter, in another build folder: `-DOVERLAYUI_WITH_INGAMEOVERLAY=OFF` (every suite but `adapter_test`).
- When CMake or public headers changed, check the installed package: configure the top level with the InGameOverlay package
  (`-DCMAKE_PREFIX_PATH=<InGameOverlay prefix>` and the vcpkg toolchain), `cmake --install`, then configure `examples/standalone` alone
  against it (it has its own `vcpkg.json`). An `add_subdirectory` parent provides lunasvg and nlohmann-json from its own manifest.
- Memory or threading changes: AddressSanitizer, `-DOVERLAYUI_ASAN=ON` in its own build folder. With MSVC, put the folder of
  `clang_rt.asan_dynamic-x86_64.dll` (`VC/Tools/MSVC/<version>/bin/Hostx64/x64`) on the `PATH` or the tests hang on a missing DLL.
- `clang-format -i` on the changed files; `README.md`, `tests/README.md` and the skills match the code.
