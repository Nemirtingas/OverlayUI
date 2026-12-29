# The tests of OverlayUI, added by the top-level CMakeLists.txt with -DOVERLAYUI_BUILD_TESTS=ON. They use the bundled Dear ImGui
# (OVERLAYUI_BUNDLED_IMGUI, built from the deps/ingame_overlay submodule) and need no renderer: ImGuiTestContext_t is a renderer-less context.
#
# Adding a test:  overlay_ui_add_test(my_test my_test.cpp)

if(NOT TARGET overlay_ui_bundled_imgui)
  message(FATAL_ERROR "OverlayUI tests: they need the bundled ImGui (-DOVERLAYUI_BUNDLED_IMGUI=ON)")
endif()

# Applies the options shared by every target of the test build, so that they all use the same runtime and sanitizer flags.
function(overlay_ui_apply_test_options target)
  if(MSVC)
    set_target_properties(${target} PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # Keep production assertions active when testing a Release build.
    target_compile_options(${target} PRIVATE /UNDEBUG /utf-8)
  else()
    target_compile_options(${target} PRIVATE -UNDEBUG)
  endif()

  if(OVERLAYUI_ASAN)
    if(MSVC)
      # Debug information gives readable ASan reports.
      target_compile_options(${target} PRIVATE /fsanitize=address /Zi)
      # The vcpkg packages (lunasvg) are not built with ASan: the container annotations of the STL must match theirs.
      target_compile_definitions(${target} PRIVATE _DISABLE_STRING_ANNOTATION _DISABLE_VECTOR_ANNOTATION _DISABLE_OPTIONAL_ANNOTATION)
    else()
      target_compile_options(${target} PRIVATE -fsanitize=address -fno-omit-frame-pointer)
      target_link_options(${target} PRIVATE -fsanitize=address)
    endif()
  endif()
endfunction()

overlay_ui_apply_test_options(overlay_ui_bundled_imgui)
overlay_ui_apply_test_options(overlay_ui)

# Renderer-less ImGui context shared by the tests.
add_library(overlay_ui_test_harness STATIC
  ImGuiTestContext.cpp
  ImGuiTestContext.h
)
target_include_directories(overlay_ui_test_harness PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(overlay_ui_test_harness PUBLIC Nemirtingas::OverlayUi)
overlay_ui_apply_test_options(overlay_ui_test_harness)

function(overlay_ui_add_test test_name)
  add_executable(${test_name} ${ARGN})
  target_link_libraries(${test_name} PRIVATE overlay_ui_test_harness)
  overlay_ui_apply_test_options(${test_name})
  if(OVERLAYUI_ASAN AND MSVC)
    target_link_options(${test_name} PRIVATE /DEBUG)
  endif()
  add_test(NAME ${test_name} COMMAND ${test_name})
  set_tests_properties(${test_name} PROPERTIES TIMEOUT 60)
endfunction()

overlay_ui_add_test(smoke_test smoke_test.cpp)
overlay_ui_add_test(ui_queue_test ui_queue_test.cpp)
overlay_ui_add_test(viewmodel_test viewmodel_test.cpp)
overlay_ui_add_test(tools_test tools_test.cpp)
overlay_ui_add_test(collection_test collection_test.cpp)
overlay_ui_add_test(path_test path_test.cpp)
overlay_ui_add_test(binding_test binding_test.cpp)
overlay_ui_add_test(localization_test localization_test.cpp)
overlay_ui_add_test(loader_test loader_test.cpp)
overlay_ui_add_test(controls_core_test controls_core_test.cpp)
# Custom.
overlay_ui_add_test(custom_test custom_test.cpp)
overlay_ui_add_test(host_test host_test.cpp)
# Layout and popups.
overlay_ui_add_test(layout_popups_test layout_popups_test.cpp)

# Simple controls.
overlay_ui_add_test(controls_simple_test controls_simple_test.cpp)

# Lists and templates.
overlay_ui_add_test(items_test items_test.cpp)

# Embedded views. Three tables in one binary: two views, one large generated view (a limit of the size of a string literal would show), none.
overlay_ui_add_test(embedded_views_test embedded_views_test.cpp)
set(overlay_ui_large_view "${CMAKE_CURRENT_BINARY_DIR}/embedded_views_generated/Large.json")
string(REPEAT "x" 100000 overlay_ui_large_title)
file(CONFIGURE OUTPUT "${overlay_ui_large_view}" CONTENT "{\"Type\": \"Window\", \"Name\": \"Large\", \"Title\": \"${overlay_ui_large_title}\", \"ShowWhen\": \"Always\", \"Content\": {\"Type\": \"Text\", \"Text\": \"big\"}}
" @ONLY)
overlay_ui_embed_views(embedded_views_test
  embedded_views/Greeting.json
  embedded_views/Counter.json
)
overlay_ui_embed_views(embedded_views_test NAME Large "${overlay_ui_large_view}")
overlay_ui_embed_views(embedded_views_test NAME Empty)
target_compile_definitions(embedded_views_test PRIVATE
  "OVERLAYUI_TEST_EMBEDDED_VIEWS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/embedded_views\""
  "OVERLAYUI_TEST_LARGE_VIEW=\"${overlay_ui_large_view}\""
)

# The build step behind it: what it refuses and what it says (the invalid files are written by the script, into the build directory).
add_test(NAME embed_views_tool_test
  COMMAND ${CMAKE_COMMAND} "-DTOOL=$<TARGET_FILE:overlay_ui_embed_views_tool>" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/embed_views_tool_test"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_views_tool_test.cmake")
set_tests_properties(embed_views_tool_test PROPERTIES TIMEOUT 60)

# Images, and the adapter (against a fake hook, when the adapter is built).
overlay_ui_add_test(image_store_test image_store_test.cpp)
if(OVERLAYUI_WITH_INGAMEOVERLAY)
  overlay_ui_add_test(adapter_test adapter_test.cpp)
endif()

# Styles.
overlay_ui_add_test(style_test style_test.cpp)

overlay_ui_add_test(view_store_test view_store_test.cpp)
overlay_ui_embed_views(view_store_test NAME Diagnostics "${PROJECT_SOURCE_DIR}/views/Diagnostics.json")

overlay_ui_add_test(disk_view_source_test disk_view_source_test.cpp)

# Runtime loading: the layers of a view (embedded, disk, runtime) drawn bound to the same ViewModels, replaced, refused and cleared while the
# application runs; and styles changed at runtime (the global sheet, the Styles of a view, inline styles, from code and from the disk).
overlay_ui_add_test(runtime_reload_test runtime_reload_test.cpp)
overlay_ui_embed_views(runtime_reload_test NAME Reload reload_views/Counter.json)
overlay_ui_add_test(runtime_styles_test runtime_styles_test.cpp)

# The themes of the runtime_reload example are valid sheets (except the one that shows a refusal).
overlay_ui_add_test(example_themes_test example_themes_test.cpp)
target_compile_definitions(example_themes_test PRIVATE "OVERLAYUI_EXAMPLE_THEMES_DIR=\"${PROJECT_SOURCE_DIR}/examples/runtime_reload/themes\"")

overlay_ui_add_test(design_controls_test design_controls_test.cpp)

# SVG: the internal header of the backend (SvgInternal.h) is used to count backend loads and to test the pixel conversion.
overlay_ui_add_test(svg_source_test svg_source_test.cpp)
target_include_directories(svg_source_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
overlay_ui_add_test(charconv_test charconv_test.cpp)
target_include_directories(charconv_test PRIVATE "${PROJECT_SOURCE_DIR}/src")
overlay_ui_add_test(svg_control_test svg_control_test.cpp)
target_compile_definitions(svg_control_test PRIVATE "OVERLAYUI_EXAMPLE_DIR=\"${PROJECT_SOURCE_DIR}/examples/runtime_reload\"")
