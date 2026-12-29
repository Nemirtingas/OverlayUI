cmake_minimum_required(VERSION 3.15)
cmake_policy(SET CMP0091 NEW)
project(overlay_ui_standalone LANGUAGES CXX)

# Configured on its own, the example is an application that consumes the installed package:
#   cmake -S examples/standalone -B build/standalone -DCMAKE_PREFIX_PATH="<OverlayUI prefix>;<InGameOverlay prefix>" #         -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows-static
# Its vcpkg.json gives the dependencies of the package (lunasvg, nlohmann-json) with the baseline of OverlayUI.
# Added by the OverlayUI build (-DOVERLAYUI_BUILD_EXAMPLES=ON), it uses the library target of that build.
if(NOT TARGET Nemirtingas::OverlayUi)
  find_package(OverlayUI CONFIG REQUIRED)
endif()

add_executable(overlay_ui_standalone main.cpp)
# The static MSVC runtime of the library and of InGameOverlay.
set_target_properties(overlay_ui_standalone PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_link_libraries(overlay_ui_standalone PRIVATE Nemirtingas::OverlayUi)

if(OVERLAYUI_BUILD_TESTS)
  add_test(NAME example_standalone COMMAND overlay_ui_standalone)
endif()
