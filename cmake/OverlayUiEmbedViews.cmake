# overlay_ui_embed_views: compiles JSON views into a target.
#
#   overlay_ui_embed_views(<target> [NAME <identifier>] [<file.json>...])
#
# Generates (at build time, by overlay_ui_embed_views_tool) one C++ source in <binary dir>/overlay_ui_embedded_views/ with the bytes of the files and the
# table name -> content, adds it to <target> and links <target> with Nemirtingas::OverlayUi (EmbeddedViews_t is there). The source defines
#
#   OverlayUi::EmbeddedViews_t OverlayUi::GetEmbeddedViews_<NAME>();        // NAME defaults to "Default"
#
# declared by OVERLAYUI_DECLARE_EMBEDDED_VIEWS(<NAME>) (OverlayUi/EmbeddedViews.h). Use a NAME of your own when two calls end up in the same binary.
#
#  - The name of a view is the name of its file without the last extension: "views/Overlay.json" is "Overlay". Names are made of letters, digits, '_',
#    '-' and '.'. Files must have the .json extension. A relative path is relative to the current source directory.
#  - Two files with the same name are an error at configuration, and so are two names that differ only by their case (they are the same file on
#    Windows and macOS, which matters for the disk override of the views). The table keeps the order of the files of the call.
#  - Every file is checked as JSON when the source is generated, with the parser of the library (strict: no comment, no trailing comma, nothing after the
#    value, no repeated key). A bad file stops the build and every error is printed as "<file>(<line>,<column>): error: invalid JSON: <reason>" (MSVC) or
#    "<file>:<line>:<column>: error: ..." (others). Editing a file regenerates the source; so does a changed list of files.
#  - An empty list of files is fine: the table is empty. This is how a host prepares the call before it has views.
#    With file(GLOB ... CONFIGURE_DEPENDS) a view that is added later is picked up without touching the call.
#
# The tool is built by the build and runs on the machine that builds. A cross build gives a tool built for the build machine with
# OVERLAYUI_EMBED_VIEWS_TOOL (tools/CMakeLists.txt builds it alone).

include_guard(GLOBAL)

if(CMAKE_VERSION VERSION_LESS 3.14)
  message(FATAL_ERROR "overlay_ui_embed_views needs CMake 3.14 or later (this is ${CMAKE_VERSION})")
endif()

function(overlay_ui_embed_views target)
  cmake_parse_arguments(PARSE_ARGV 1 ARG "" "NAME" "")

  if(NOT TARGET ${target})
    message(FATAL_ERROR "overlay_ui_embed_views: ${target} is not a target (create it before the call)")
  endif()
  if(NOT TARGET overlay_ui_embed_views_tool)
    message(FATAL_ERROR "overlay_ui_embed_views: the tool overlay_ui_embed_views_tool does not exist (it is not built when cross-compiling: set OVERLAYUI_EMBED_VIEWS_TOOL to a tool built for the build machine)")
  endif()

  if(NOT DEFINED ARG_NAME)
    set(ARG_NAME "Default")
  endif()
  if(NOT ARG_NAME MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
    message(FATAL_ERROR "overlay_ui_embed_views: NAME \"${ARG_NAME}\" must be a C++ identifier")
  endif()

  set(table_id "${target}/${ARG_NAME}")
  get_property(already_embedded GLOBAL PROPERTY OVERLAYUI_EMBEDDED_VIEWS_TABLES)
  if(table_id IN_LIST already_embedded)
    message(FATAL_ERROR "overlay_ui_embed_views: ${target} already embeds a table named \"${ARG_NAME}\" (give the second call its own NAME)")
  endif()
  set_property(GLOBAL APPEND PROPERTY OVERLAYUI_EMBEDDED_VIEWS_TABLES "${table_id}")

  set(view_arguments "")
  set(view_files "")
  set(seen_names "")
  set(seen_paths "")
  foreach(file IN LISTS ARG_UNPARSED_ARGUMENTS)
    get_filename_component(path "${file}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT EXISTS "${path}" OR IS_DIRECTORY "${path}")
      message(FATAL_ERROR "overlay_ui_embed_views: ${file}: no such file (${path})")
    endif()

    get_filename_component(extension "${path}" LAST_EXT)
    string(TOLOWER "${extension}" extension)
    if(NOT extension STREQUAL ".json")
      message(FATAL_ERROR "overlay_ui_embed_views: ${path}: a view is a .json file")
    endif()

    get_filename_component(view_name "${path}" NAME_WLE)
    if(NOT view_name MATCHES "^[A-Za-z0-9_.-]+$")
      message(FATAL_ERROR "overlay_ui_embed_views: ${path}: \"${view_name}\" is not a valid view name (letters, digits, '_', '-' and '.')")
    endif()

    string(TOLOWER "${view_name}" lower_name)
    list(FIND seen_names "${lower_name}" duplicate_index)
    if(NOT duplicate_index EQUAL -1)
      list(GET seen_paths ${duplicate_index} other_path)
      message(FATAL_ERROR "overlay_ui_embed_views: two files give the view name \"${view_name}\" (names are compared without case):\n  ${other_path}\n  ${path}")
    endif()
    list(APPEND seen_names "${lower_name}")
    list(APPEND seen_paths "${path}")

    list(APPEND view_arguments "${view_name}=${path}")
    list(APPEND view_files "${path}")
  endforeach()

  list(LENGTH view_files view_count)
  set(output_directory "${CMAKE_CURRENT_BINARY_DIR}/overlay_ui_embedded_views")
  set(output "${output_directory}/${target}_${ARG_NAME}.cpp")
  file(MAKE_DIRECTORY "${output_directory}")

  # A prebuilt tool (OVERLAYUI_EMBED_VIEWS_TOOL) is an imported target: depend on its file so that a new tool regenerates the source.
  get_target_property(tool_is_imported overlay_ui_embed_views_tool IMPORTED)
  if(tool_is_imported)
    set(tool_dependency "$<TARGET_FILE:overlay_ui_embed_views_tool>")
  else()
    set(tool_dependency overlay_ui_embed_views_tool)
  endif()

  add_custom_command(
    OUTPUT "${output}"
    COMMAND overlay_ui_embed_views_tool --output "${output}" --function "${ARG_NAME}" ${view_arguments}
    DEPENDS ${tool_dependency} ${view_files}
    COMMENT "Embedding ${view_count} view(s) in ${target} (${ARG_NAME})"
    VERBATIM
  )

  target_sources(${target} PRIVATE "${output}")
  target_link_libraries(${target} PRIVATE Nemirtingas::OverlayUi)
endfunction()
