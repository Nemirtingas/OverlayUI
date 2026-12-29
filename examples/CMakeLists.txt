# The examples of OverlayUI, added by the top-level CMakeLists.txt with -DOVERLAYUI_BUILD_EXAMPLES=ON.
#
#   standalone       A consumer without renderer: loads a view, binds a model, reads what the controls would draw. Also configurable on its own
#                    against the installed package (find_package(OverlayUI)).
#   runtime_reload   A Win32 / Direct3D 11 window: views embedded in the binary, themes switched at runtime, a view edited and reloaded while the
#                    application runs, a watched folder for hot reload. Needs the bundled ImGui (its backends).

add_subdirectory(standalone)
add_subdirectory(runtime_reload)
