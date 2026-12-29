---
name: overlayui-dev
description: Build, test and change the OverlayUI C++ library (sources, CMake, tests, examples, the ui_* MCP tools' code). Use for any change under include/, src/, tools/, cmake/, tests/ or examples/ of the OverlayUI repository, or to run its tests and examples. Not for designing views or themes of a running host (overlayui-design).
metadata:
  version: "2"
---

# Working on the OverlayUI library

OverlayUI is a generic declarative UI library for Dear ImGui. It never names a host application: examples and tests use neutral domains
(inventory, players, settings). Reference: `README.md` (formats, classes, tools) and `tests/README.md` (what each suite covers); keep
both, and the skills, up to date with the code.

To add a control, a tool or a test suite, or before committing, read [references/changes.md](references/changes.md).

## Layout

| Path | What |
| --- | --- |
| `include/OverlayUi/` | public headers (table "Headers" of `README.md`) |
| `src/`, `src/controls/` | implementation; one file per built-in control, registered in `src/controls/BuiltIns.cpp` |
| `src/Tools.cpp` | the `ui_*` tools (`RegisterUiTools`), transport independent |
| `src/InGameOverlay/` | the optional InGameOverlay adapter and MCP binding (`OVERLAYUI_WITH_INGAMEOVERLAY`) |
| `tools/embed_views.cpp` | the build tool behind `overlay_ui_embed_views` |
| `cmake/`, `tests/`, `examples/` | package config and embedding; one executable per suite; `standalone` and `runtime_reload` |
| `deps/ingame_overlay` | submodule: InGameOverlay, whose ImGui the tests and examples compile |

## Build and test

Packages come from vcpkg (`vcpkg.json`: `lunasvg`, `nlohmann-json`), with a static-CRT triplet; ImGui from the submodule.

```sh
git submodule update --init --recursive
cmake -S . -B build/tests -DOVERLAYUI_BUILD_TESTS=ON -DOVERLAYUI_BUILD_EXAMPLES=ON \
      -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows-static
cmake --build build/tests --config Release --parallel
ctest --test-dir build/tests -C Release --output-on-failure --no-tests=error -j6
ctest --test-dir build/tests -C Release -R style_test -V     # one suite; or run its .exe: [ ok ] / [FAIL] per case
```

The example:
`build/tests/examples/runtime_reload/Release/overlay_ui_runtime_reload.exe [watched folder] [themes folder]` (see its `README.md`).

## Rules of the code

- C++17, standard library and ImGui only in public headers; nlohmann-json only in `src/`, LunaSVG only in `src/SvgRaster.cpp`. Every SVG
  goes through `src/SvgValidate.cpp` first: extend its subset with a grammar, never by passing text through.
- No exception reaches the host: return statuses or error lists, report through `ReportUiError`.
- UI state is touched only inside a `UiQueue_t` frame or task (asserted); tests hold one (`QueueFixture_t`).
- Document errors carry their JSON pointer; a refused document or sheet changes nothing.
- JSON members keep their order (rules cascade by order): `nlohmann::ordered_json`.
- Every registered ViewModel member is reachable by views and tools; a secret is never a readable property. No per-member access control.
- Animations follow the ImGui frame clock (no timers); image ownership stays with the host.
- Format with `.clang-format`, LF endings, static MSVC runtime, `/MP` (set by the top-level CMake).
