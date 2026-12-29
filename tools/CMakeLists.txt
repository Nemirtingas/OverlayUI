# Builds overlay_ui_embed_views_tool alone, for the machine that builds. A cross build of a host of overlay_ui cannot build it (it runs during the build):
# build it with this project and the compiler of the build machine, install it, and give its path to the cross build with OVERLAYUI_EMBED_VIEWS_TOOL.
#
#   cmake -S tools -B build/host_tools/overlay_ui -DCMAKE_PREFIX_PATH=<prefix with nlohmann_json> -DCMAKE_INSTALL_PREFIX=build/host_tools
#   cmake --build build/host_tools/overlay_ui
#   cmake --install build/host_tools/overlay_ui
#
# nlohmann-json is header-only: the prefix of any architecture works.
cmake_policy(SET CMP0091 NEW)
cmake_minimum_required(VERSION 3.15)
project(overlay_ui_tools LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  add_compile_options(/MP)
endif()

find_package(nlohmann_json CONFIG REQUIRED)

add_executable(overlay_ui_embed_views_tool embed_views.cpp)
set_target_properties(overlay_ui_embed_views_tool PROPERTIES
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
target_compile_options(overlay_ui_embed_views_tool
  PRIVATE
  $<$<CXX_COMPILER_ID:MSVC>:/utf-8>
  $<$<CXX_COMPILER_ID:MSVC>:/Zc:__cplusplus>
)
target_link_libraries(overlay_ui_embed_views_tool PRIVATE nlohmann_json::nlohmann_json)

install(TARGETS overlay_ui_embed_views_tool RUNTIME DESTINATION bin)
