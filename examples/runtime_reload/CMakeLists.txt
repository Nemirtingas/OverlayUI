# runtime_reload: a Win32 / Direct3D 11 window that shows what OverlayUI does at runtime. See README.md next to this file.

if(NOT WIN32)
  message(STATUS "OverlayUI: example runtime_reload skipped (Windows only)")
  return()
endif()
if(NOT TARGET overlay_ui_bundled_imgui)
  message(STATUS "OverlayUI: example runtime_reload skipped (it needs the bundled ImGui: -DOVERLAYUI_BUNDLED_IMGUI=ON)")
  return()
endif()

add_executable(overlay_ui_runtime_reload
  main.cpp
  DemoViewModels.h
  "${OVERLAYUI_BUNDLED_IMGUI_DIR}/backends/imgui_impl_win32.cpp"
  "${OVERLAYUI_BUNDLED_IMGUI_DIR}/backends/imgui_impl_dx11.cpp"
  "${OVERLAYUI_BUNDLED_IMGUI_DIR}/backends/imgui_win_shader_blobs.cpp"
)
set_target_properties(overlay_ui_runtime_reload PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_include_directories(overlay_ui_runtime_reload PRIVATE "${OVERLAYUI_BUNDLED_IMGUI_DIR}/backends")
target_compile_options(overlay_ui_runtime_reload PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
target_link_libraries(overlay_ui_runtime_reload PRIVATE Nemirtingas::OverlayUi d3d11 dxgi)

# The views shipped in the binary, and the folders the application reads at runtime (the themes, the watched folder). The source folders are used so
# that editing a file of the checkout shows at once; the command line can give others.
file(GLOB overlay_ui_example_views CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/views/*.json")
overlay_ui_embed_views(overlay_ui_runtime_reload ${overlay_ui_example_views} "${PROJECT_SOURCE_DIR}/views/Diagnostics.json")
target_compile_definitions(overlay_ui_runtime_reload PRIVATE
  "OVERLAYUI_EXAMPLE_THEMES_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/themes\""
  "OVERLAYUI_EXAMPLE_WATCH_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/live\""
  "OVERLAYUI_EXAMPLE_SVG_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/svg\""
)
