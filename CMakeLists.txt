cmake_minimum_required(VERSION 3.15)
cmake_policy(SET CMP0091 NEW)
project(OverlayUI VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MSVC: compile the sources of a target in parallel. Directory scoped: every target of OverlayUI (the library, the bundled ImGui, the tool, the tests,
# the examples), not the targets of a project that adds it with add_subdirectory.
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  add_compile_options(/MP)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(overlay_ui_is_top_level ON)
else()
  set(overlay_ui_is_top_level OFF)
endif()

option(OVERLAYUI_BUILD_TESTS "Build the tests (needs the deps/ingame_overlay submodule)" OFF)
option(OVERLAYUI_BUILD_EXAMPLES "Build the examples (needs the deps/ingame_overlay submodule)" OFF)
option(OVERLAYUI_ASAN "Build the library, the tests and the examples with AddressSanitizer" OFF)

if(OVERLAYUI_BUILD_TESTS OR OVERLAYUI_BUILD_EXAMPLES)
  set(overlay_ui_bundled_imgui_default ON)
else()
  set(overlay_ui_bundled_imgui_default OFF)
endif()
# The tests and the examples build Dear ImGui (and its backends) from the sources of the deps/ingame_overlay submodule: they need neither an installed
# InGameOverlay nor a renderer hook. An application uses the InGameOverlay package (the default) or its own ImGui target (OVERLAYUI_IMGUI_TARGET).
option(OVERLAYUI_BUNDLED_IMGUI "Build Dear ImGui from the deps/ingame_overlay submodule instead of using InGameOverlay" ${overlay_ui_bundled_imgui_default})

if(OVERLAYUI_ASAN AND MSVC)
  # /fsanitize=address is incompatible with the runtime checks and with incremental linking.
  foreach(overlay_ui_flags_var CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELWITHDEBINFO)
    string(REGEX REPLACE "/RTC[1csu]+" "" ${overlay_ui_flags_var} "${${overlay_ui_flags_var}}")
  endforeach()
  foreach(overlay_ui_linker_var CMAKE_EXE_LINKER_FLAGS_DEBUG CMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO)
    string(REGEX REPLACE "/INCREMENTAL(:[A-Za-z]+)?" "" ${overlay_ui_linker_var} "${${overlay_ui_linker_var}}")
    string(APPEND ${overlay_ui_linker_var} " /INCREMENTAL:NO")
  endforeach()
endif()

# Target that provides Dear ImGui (and the OverlayUi/ImGui.h default header path).
# Hosts without InGameOverlay set it to their own ImGui target and define OVERLAYUI_IMGUI_HEADER on it.
set(OVERLAYUI_IMGUI_TARGET "Nemirtingas::InGameOverlay" CACHE STRING "Target that provides Dear ImGui")
set(OVERLAYUI_INGAMEOVERLAY_INCLUDE_DIR "" CACHE PATH "Directory that holds InGameOverlay/RendererHook.h, for the adapter, when the target Nemirtingas::InGameOverlay does not exist")

if(OVERLAYUI_BUNDLED_IMGUI)
  # Defines overlay_ui_bundled_imgui and OVERLAYUI_BUNDLED_IMGUI_DIR.
  include("${CMAKE_CURRENT_LIST_DIR}/cmake/OverlayUiBundledImGui.cmake")
  set(OVERLAYUI_IMGUI_TARGET overlay_ui_bundled_imgui)
  if(NOT OVERLAYUI_INGAMEOVERLAY_INCLUDE_DIR)
    set(OVERLAYUI_INGAMEOVERLAY_INCLUDE_DIR "${OVERLAYUI_BUNDLED_INGAMEOVERLAY_DIR}/include")
  endif()
endif()

# Standalone consumers can use installed packages without first declaring their
# targets. An application providing its own ImGui target needs no InGameOverlay.
if(OVERLAYUI_IMGUI_TARGET STREQUAL "Nemirtingas::InGameOverlay" AND NOT TARGET Nemirtingas::InGameOverlay)
  find_package(InGameOverlay CONFIG REQUIRED)
endif()
if(NOT TARGET nlohmann_json::nlohmann_json)
  find_package(nlohmann_json CONFIG REQUIRED)
endif()
# The SVG control rasterizes with LunaSVG (vcpkg port `lunasvg`, which brings plutovg). Standalone: the manifest vcpkg.json and its baseline; an
# embedding project provides lunasvg::lunasvg itself (its own manifest or target).
if(NOT TARGET lunasvg::lunasvg)
  find_package(lunasvg CONFIG REQUIRED)
endif()

# Optional component: the adapter between a UiHost_t and an InGameOverlay RendererHook_t (OverlayUi/InGameOverlay/Adapter.h). Its default is ON when the host
# has InGameOverlay (an existing target or an installed package) or uses the bundled sources, OFF otherwise. The adapter only uses the headers of
# InGameOverlay: it calls the hook it is given and nothing of the library, so a host (or a test) that has no target can give the directory of the headers.
if(TARGET Nemirtingas::InGameOverlay OR OVERLAYUI_BUNDLED_IMGUI)
  set(overlay_ui_with_ingameoverlay_default ON)
else()
  set(overlay_ui_with_ingameoverlay_default OFF)
endif()
option(OVERLAYUI_WITH_INGAMEOVERLAY "Build the InGameOverlay adapter (OverlayUi/InGameOverlay/Adapter.h)" ${overlay_ui_with_ingameoverlay_default})

# The core needs ImGui and nlohmann-json (an implementation detail: it is only used by the sources, never by a public header).
foreach(overlay_ui_required_target IN ITEMS ${OVERLAYUI_IMGUI_TARGET} nlohmann_json::nlohmann_json lunasvg::lunasvg)
  if(NOT TARGET ${overlay_ui_required_target})
    message(FATAL_ERROR "OverlayUI: target ${overlay_ui_required_target} is required and was not found")
  endif()
endforeach()

add_library(overlay_ui STATIC
  include/OverlayUi/Binding.h
  include/OverlayUi/Collection.h
  include/OverlayUi/TextInput.h
  include/OverlayUi/Control.h
  include/OverlayUi/ControlRegistry.h
  include/OverlayUi/Converter.h
  include/OverlayUi/DiagnosticsViewModel.h
  include/OverlayUi/Diagnostics.h
  include/OverlayUi/DiskViewSource.h
  include/OverlayUi/Document.h
  include/OverlayUi/EmbeddedViews.h
  include/OverlayUi/HostPlatform.h
  include/OverlayUi/ImageStore.h
  include/OverlayUi/ImGui.h
  include/OverlayUi/Localization.h
  include/OverlayUi/Log.h
  include/OverlayUi/Path.h
  include/OverlayUi/Style.h
  include/OverlayUi/Svg.h
  include/OverlayUi/Tools.h
  include/OverlayUi/UiHost.h
  include/OverlayUi/UiQueue.h
  include/OverlayUi/Value.h
  include/OverlayUi/ViewStore.h
  include/OverlayUi/View.h
  include/OverlayUi/ViewLoader.h
  include/OverlayUi/ViewModel.h
  src/Binding.cpp
  src/CharConv.cpp
  src/CharConv.h
  src/Collection.cpp
  src/Control.cpp
  src/ControlRegistry.cpp
  src/Converter.cpp
  src/Diagnostics.cpp
  src/DiskViewSource.cpp
  src/Document.cpp
  src/EmbeddedViews.cpp
  src/ImageStore.cpp
  src/Localization.cpp
  src/DisplayText.h
  src/ImGuiInternal.h
  src/Json.h
  src/Log.cpp
  src/Names.h
  src/Path.cpp
  src/Style.cpp
  src/Svg.cpp
  src/SvgInternal.h
  src/SvgRaster.cpp
  src/SvgValidate.cpp
  src/Tools.cpp
  src/UiHost.cpp
  src/UiQueue.cpp
  src/Value.cpp
  src/ViewStore.cpp
  src/View.cpp
  src/ViewLoader.cpp
  src/ViewModel.cpp
)

# The controls of the library: one file per control, grouped by slice (see src/controls/BuiltIns.h).
target_sources(overlay_ui PRIVATE
  src/controls/BuiltIns.cpp
  src/controls/BuiltIns.h
  # core.
  src/controls/StackPanel.cpp
  src/controls/Text.cpp
  src/controls/Window.cpp
  # simple controls.
  src/controls/Button.cpp
  src/controls/CheckBox.cpp
  src/controls/ComboBox.cpp
  src/controls/Image.cpp
  src/controls/Svg.cpp
  src/controls/MultilineTextBox.cpp
  src/controls/ProgressBar.cpp
  src/controls/Separator.cpp
  src/controls/SimpleControl.cpp
  src/controls/Slider.cpp
  src/controls/Spacer.cpp
  src/controls/TextBox.cpp
  src/controls/TextInput.cpp
  src/controls/SimpleControl.h
  src/controls/TextInput.h

  # lists and templates.
  src/controls/ItemsControl.cpp
  src/controls/ItemsHost.cpp
  src/controls/ItemsHost.h
  src/controls/ListBox.cpp

  # layout and popups.
  src/controls/ContextMenu.cpp
  src/controls/Grid.cpp
  src/controls/Group.cpp
  src/controls/Card.cpp
  src/controls/Transition.cpp
  src/controls/Avatar.cpp
  src/controls/Toggle.cpp
  src/controls/Popup.cpp
  src/controls/ScrollViewer.cpp
  src/controls/TabControl.cpp

  # Custom.
  include/OverlayUi/CustomRenderer.h
  src/CustomRenderer.cpp
  src/controls/Custom.cpp

)

# The InGameOverlay adapter. It is the only part of the library that includes the headers of InGameOverlay.
if(OVERLAYUI_WITH_INGAMEOVERLAY)
  target_sources(overlay_ui PRIVATE
    include/OverlayUi/InGameOverlay/Adapter.h
    src/InGameOverlay/Adapter.cpp
    include/OverlayUi/InGameOverlay/McpBinding.h
    src/InGameOverlay/McpBinding.cpp
  )
  target_compile_definitions(overlay_ui PUBLIC OVERLAYUI_WITH_INGAMEOVERLAY=1)
  if(TARGET Nemirtingas::InGameOverlay)
    target_link_libraries(overlay_ui PUBLIC Nemirtingas::InGameOverlay)
  elseif(EXISTS "${OVERLAYUI_INGAMEOVERLAY_INCLUDE_DIR}/InGameOverlay/RendererHook.h")
    target_include_directories(overlay_ui SYSTEM PUBLIC "${OVERLAYUI_INGAMEOVERLAY_INCLUDE_DIR}")
  else()
    message(FATAL_ERROR "OverlayUI: OVERLAYUI_WITH_INGAMEOVERLAY is ON but the target Nemirtingas::InGameOverlay does not exist and OVERLAYUI_INGAMEOVERLAY_INCLUDE_DIR (\"${OVERLAYUI_INGAMEOVERLAY_INCLUDE_DIR}\") has no InGameOverlay/RendererHook.h")
  endif()
  message(STATUS "OverlayUI: InGameOverlay adapter ON")
else()
  message(STATUS "OverlayUI: InGameOverlay adapter OFF")
endif()

add_library(Nemirtingas::OverlayUi ALIAS overlay_ui)
target_compile_features(overlay_ui PUBLIC cxx_std_17)

set_target_properties(overlay_ui PROPERTIES
  EXPORT_NAME OverlayUi
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
  POSITION_INDEPENDENT_CODE ON
  C_VISIBILITY_PRESET hidden
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON
)

include(GNUInstallDirs)

target_include_directories(overlay_ui
  PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
  PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_options(overlay_ui
  PRIVATE
  $<$<CXX_COMPILER_ID:MSVC>:/utf-8>
  $<$<CXX_COMPILER_ID:MSVC>:/Zc:__cplusplus>
)

find_package(Threads REQUIRED)

# ImGui is part of the public interface; nlohmann-json is internal and never appears in a public header.
target_link_libraries(overlay_ui
  PUBLIC
  ${OVERLAYUI_IMGUI_TARGET}
  Threads::Threads
  PRIVATE
  nlohmann_json::nlohmann_json
  lunasvg::lunasvg
)

# Installing needs every dependency of the interface to be an installed package: InGameOverlay provides ImGui. A host that builds its own ImGui target,
# or the bundled sources of the tests, adds the library with add_subdirectory instead.
if(overlay_ui_is_top_level AND OVERLAYUI_IMGUI_TARGET STREQUAL "Nemirtingas::InGameOverlay")
  set(overlay_ui_install_default ON)
else()
  set(overlay_ui_install_default OFF)
endif()
option(OVERLAYUI_INSTALL "Generate the install rules and the OverlayUI CMake package" ${overlay_ui_install_default})
if(OVERLAYUI_INSTALL AND NOT OVERLAYUI_IMGUI_TARGET STREQUAL "Nemirtingas::InGameOverlay")
  message(FATAL_ERROR "OverlayUI: OVERLAYUI_INSTALL needs OVERLAYUI_IMGUI_TARGET=Nemirtingas::InGameOverlay (the installed package must find its ImGui)")
endif()

# The build step behind overlay_ui_embed_views (cmake/OverlayUiEmbedViews.cmake): checks the JSON views and generates the C++ source that embeds them. It only
# needs nlohmann-json and runs on the machine that builds, so it is not built when cross-compiling. EXCLUDE_FROM_ALL: it is built when a target embeds views
# (and always when it is installed). A cross build gives a tool built for the build machine instead (tools/CMakeLists.txt builds it alone):
# OVERLAYUI_EMBED_VIEWS_TOOL is its path.
set(OVERLAYUI_EMBED_VIEWS_TOOL "" CACHE FILEPATH "Prebuilt overlay_ui_embed_views_tool for the build machine (needed when cross-compiling)")
if(OVERLAYUI_EMBED_VIEWS_TOOL)
  if(NOT EXISTS "${OVERLAYUI_EMBED_VIEWS_TOOL}" OR IS_DIRECTORY "${OVERLAYUI_EMBED_VIEWS_TOOL}")
    message(FATAL_ERROR "OverlayUI: OVERLAYUI_EMBED_VIEWS_TOOL (\"${OVERLAYUI_EMBED_VIEWS_TOOL}\") is not a file")
  endif()
  add_executable(overlay_ui_embed_views_tool IMPORTED GLOBAL)
  set_target_properties(overlay_ui_embed_views_tool PROPERTIES IMPORTED_LOCATION "${OVERLAYUI_EMBED_VIEWS_TOOL}")
  message(STATUS "OverlayUI: embed views tool ${OVERLAYUI_EMBED_VIEWS_TOOL}")
elseif(NOT CMAKE_CROSSCOMPILING)
  if(OVERLAYUI_INSTALL)
    add_executable(overlay_ui_embed_views_tool tools/embed_views.cpp)
  else()
    add_executable(overlay_ui_embed_views_tool EXCLUDE_FROM_ALL tools/embed_views.cpp)
  endif()
  set_target_properties(overlay_ui_embed_views_tool PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
  )
  target_compile_options(overlay_ui_embed_views_tool
    PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/utf-8>
    $<$<CXX_COMPILER_ID:MSVC>:/Zc:__cplusplus>
  )
  target_link_libraries(overlay_ui_embed_views_tool PRIVATE nlohmann_json::nlohmann_json)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/cmake/OverlayUiEmbedViews.cmake")

if(OVERLAYUI_INSTALL)
  include(CMakePackageConfigHelpers)
  set(overlay_ui_cmake_dir "${CMAKE_INSTALL_LIBDIR}/cmake/OverlayUI")

  install(TARGETS overlay_ui EXPORT OverlayUITargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  )
  if(OVERLAYUI_WITH_INGAMEOVERLAY)
    install(DIRECTORY include/OverlayUi DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  else()
    install(DIRECTORY include/OverlayUi DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} PATTERN "InGameOverlay" EXCLUDE)
  endif()
  if(TARGET overlay_ui_embed_views_tool)
    get_target_property(overlay_ui_tool_imported overlay_ui_embed_views_tool IMPORTED)
    if(NOT overlay_ui_tool_imported)
      install(TARGETS overlay_ui_embed_views_tool RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
  endif()
  install(FILES views/Diagnostics.json DESTINATION ${CMAKE_INSTALL_DATADIR}/OverlayUI/views)
  install(FILES cmake/OverlayUiEmbedViews.cmake DESTINATION ${overlay_ui_cmake_dir})
  install(EXPORT OverlayUITargets NAMESPACE Nemirtingas:: DESTINATION ${overlay_ui_cmake_dir})

  configure_package_config_file(cmake/OverlayUIConfig.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/OverlayUIConfig.cmake"
    INSTALL_DESTINATION ${overlay_ui_cmake_dir}
    PATH_VARS CMAKE_INSTALL_BINDIR CMAKE_INSTALL_DATADIR
  )
  write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/OverlayUIConfigVersion.cmake" COMPATIBILITY SameMajorVersion)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/OverlayUIConfig.cmake" "${CMAKE_CURRENT_BINARY_DIR}/OverlayUIConfigVersion.cmake" DESTINATION ${overlay_ui_cmake_dir})
endif()

if(OVERLAYUI_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

if(OVERLAYUI_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()
