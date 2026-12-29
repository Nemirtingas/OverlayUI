# Dear ImGui built from the sources of the deps/ingame_overlay submodule (OVERLAYUI_BUNDLED_IMGUI), with the configuration InGameOverlay uses. It serves
# the tests and the examples, which need neither an installed InGameOverlay nor a renderer hook.
#
# Defines:
#   overlay_ui_bundled_imgui              static library: the ImGui core, OVERLAYUI_IMGUI_HEADER=<imgui.h>, OVERLAYUI_IMGUI_INTERNAL_HEADER=<imgui_internal.h>
#   OVERLAYUI_BUNDLED_INGAMEOVERLAY_DIR   the submodule (its headers are used by the InGameOverlay adapter)
#   OVERLAYUI_BUNDLED_IMGUI_DIR           the ImGui sources (backends/ holds the platform and renderer backends an example adds to itself)

include_guard(GLOBAL)

get_filename_component(OVERLAYUI_BUNDLED_INGAMEOVERLAY_DIR "${CMAKE_CURRENT_LIST_DIR}/../deps/ingame_overlay" ABSOLUTE)
set(OVERLAYUI_BUNDLED_IMGUI_DIR "${OVERLAYUI_BUNDLED_INGAMEOVERLAY_DIR}/deps/ImGui")

if(NOT EXISTS "${OVERLAYUI_BUNDLED_IMGUI_DIR}/imgui.cpp")
  message(FATAL_ERROR "OverlayUI: the ImGui sources are not in ${OVERLAYUI_BUNDLED_IMGUI_DIR}, run: git submodule update --init --recursive")
endif()

add_library(overlay_ui_bundled_imgui STATIC
  "${OVERLAYUI_BUNDLED_IMGUI_DIR}/imgui.cpp"
  "${OVERLAYUI_BUNDLED_IMGUI_DIR}/imgui_draw.cpp"
  "${OVERLAYUI_BUNDLED_IMGUI_DIR}/imgui_tables.cpp"
  "${OVERLAYUI_BUNDLED_IMGUI_DIR}/imgui_widgets.cpp"
)
target_include_directories(overlay_ui_bundled_imgui SYSTEM PUBLIC "${OVERLAYUI_BUNDLED_IMGUI_DIR}")
target_compile_definitions(overlay_ui_bundled_imgui
  PUBLIC
  "IMGUI_USER_CONFIG=\"${CMAKE_CURRENT_LIST_DIR}/overlay_ui_imconfig.h\""
  "OVERLAYUI_IMGUI_HEADER=<imgui.h>"
  "OVERLAYUI_IMGUI_INTERNAL_HEADER=<imgui_internal.h>"
  IMGUI_DISABLE_OBSOLETE_KEYIO
  IMGUI_DISABLE_OBSOLETE_FUNCTIONS
  IMGUI_DISABLE_APPLE_GAMEPAD
  PRIVATE
  IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS
  IMGUI_DISABLE_DEMO_WINDOWS
)
set_target_properties(overlay_ui_bundled_imgui PROPERTIES
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
  POSITION_INDEPENDENT_CODE ON
)
target_compile_options(overlay_ui_bundled_imgui PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
