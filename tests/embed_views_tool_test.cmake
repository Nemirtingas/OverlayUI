# Test of overlay_ui_embed_views_tool: what it refuses, and what it says. Run by CTest as
#   cmake -DTOOL=<tool> -DWORK_DIR=<scratch directory> -P embed_views_tool_test.cmake
# The invalid files are written here, into the scratch directory of the build, so that no invalid JSON lives in the source tree.

if(NOT DEFINED TOOL OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "usage: cmake -DTOOL=<tool> -DWORK_DIR=<directory> -P embed_views_tool_test.cmake")
endif()

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

# A failed check is a SEND_ERROR: the script goes on and exits with a failure at the end.
# `condition` is the text of an if() condition, evaluated here (it sees the variables of the caller).
function(check condition description)
  cmake_language(EVAL CODE "if(${condition})
 set(condition_holds TRUE)
else()
 set(condition_holds FALSE)
endif()")
  if(NOT condition_holds)
    message(SEND_ERROR "FAIL: ${description}")
  endif()
endfunction()

# Writes a file without anything added (file(WRITE) adds no newline), runs the tool on it and returns the result.
function(run_tool case_name content)
  set(view_path "${WORK_DIR}/${case_name}.json")
  set(output_path "${WORK_DIR}/${case_name}.cpp")
  file(WRITE "${view_path}" "${content}")
  execute_process(
    COMMAND "${TOOL}" --output "${output_path}" --function Test "${case_name}=${view_path}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE standard_output
    ERROR_VARIABLE standard_error
  )
  set(RESULT "${result}" PARENT_SCOPE)
  set(ERRORS "${standard_error}" PARENT_SCOPE)
  set(VIEW_PATH "${view_path}" PARENT_SCOPE)
  set(OUTPUT_PATH "${output_path}" PARENT_SCOPE)
endfunction()

# A refused file: exit code 1, the message names the file and the position (the format of the compiler: "<file>:<line>:<column>: error: ..." or
# "<file>(<line>,<column>): error: ..."), and nothing is written.
function(expect_refused case_name content line column reason)
  run_tool("${case_name}" "${content}")
  message(STATUS "${case_name}: ${ERRORS}")
  check("RESULT EQUAL 1" "${case_name}: exit code 1 (got ${RESULT})")
  check("NOT EXISTS \"${OUTPUT_PATH}\"" "${case_name}: nothing is written")
  string(FIND "${ERRORS}" "${VIEW_PATH}" path_position)
  check("NOT path_position EQUAL -1" "${case_name}: the message names the file")
  string(FIND "${ERRORS}" "error: invalid JSON" error_position)
  check("NOT error_position EQUAL -1" "${case_name}: the message says it is invalid JSON")
  if(NOT line STREQUAL "")
    string(REGEX MATCH "[:(]${line}[:,]${column}[):]" location "${ERRORS}")
    check("NOT location STREQUAL \"\"" "${case_name}: the message gives line ${line}, column ${column}")
  endif()
  if(NOT reason STREQUAL "")
    string(FIND "${ERRORS}" "${reason}" reason_position)
    check("NOT reason_position EQUAL -1" "${case_name}: the message says \"${reason}\"")
  endif()
endfunction()

# ----- What a lenient parser lets through (string(JSON) of CMake accepts every one of these) ---------------------------------------------------

expect_refused(trailing_comma "{\"Type\": \"Window\",}" 1 19 "")
expect_refused(comment "{\"Type\": \"Window\" /* the title */}" 1 19 "")
expect_refused(line_comment "{\"Type\": \"Window\"}\n// the end\n" 2 1 "")
expect_refused(garbage_after_the_value "{\"Type\": \"Window\"} oops" 1 20 "")
expect_refused(single_quotes "{'Type': 'Window'}" 1 2 "")
string(ASCII 255 invalid_byte)
expect_refused(invalid_utf8 "{\"Type\": \"Wi${invalid_byte}ndow\"}" 1 13 "ill-formed UTF-8")

# ----- Plain mistakes ---------------------------------------------------------------------------------------------------------------------------

expect_refused(missing_value "{\n  \"Type\": \"Window\",\n  \"Title\": \n}" 4 1 "")
expect_refused(truncated "{\n  \"Type\": \"Window\",\n  \"Content\": {" "" "" "")
expect_refused(empty "" "" "" "the file is empty")
expect_refused(not_json "Window" 1 1 "")

# A repeated key is refused like ParseJsonDocument does, with the JSON pointer instead of a position.
expect_refused(repeated_key "{\"Type\": \"Window\", \"Content\": {\"Children\": [{\"Name\": \"A\", \"Name\": \"B\"}]}}" "" "" "the key \"Name\" is repeated (at /Content/Children/0/Name)")
expect_refused(repeated_root_key "{\"A\": 1, \"A\": 2}" "" "" "the key \"A\" is repeated (at /A)")

# ----- Every error of every file is reported, then nothing is written -----------------------------------------------------------------------

file(WRITE "${WORK_DIR}/good.json" "{\"Type\": \"Window\"}")
file(WRITE "${WORK_DIR}/bad_one.json" "{,}")
file(WRITE "${WORK_DIR}/bad_two.json" "[1 2]")
execute_process(
  COMMAND "${TOOL}" --output "${WORK_DIR}/several.cpp" --function Test
    "good=${WORK_DIR}/good.json" "bad_one=${WORK_DIR}/bad_one.json" "bad_two=${WORK_DIR}/bad_two.json"
  RESULT_VARIABLE result
  ERROR_VARIABLE standard_error
)
check("result EQUAL 1" "several files: exit code 1 (got ${result})")
check("NOT EXISTS \"${WORK_DIR}/several.cpp\"" "several files: nothing is written")
string(FIND "${standard_error}" "bad_one.json" first_position)
string(FIND "${standard_error}" "bad_two.json" second_position)
string(FIND "${standard_error}" "good.json" good_position)
check("NOT first_position EQUAL -1 AND NOT second_position EQUAL -1" "several files: both errors are reported")
check("good_position EQUAL -1" "several files: the good file is not reported")

# ----- Other refusals -----------------------------------------------------------------------------------------------------------------------------

execute_process(COMMAND "${TOOL}" --output "${WORK_DIR}/missing.cpp" --function Test "missing=${WORK_DIR}/does_not_exist.json" RESULT_VARIABLE result ERROR_VARIABLE standard_error)
check("result EQUAL 1" "missing file: exit code 1")
string(FIND "${standard_error}" "cannot read the file" position)
check("NOT position EQUAL -1" "missing file: the message says it cannot read it (${standard_error})")

execute_process(
  COMMAND "${TOOL}" --output "${WORK_DIR}/same.cpp" --function Test "same=${WORK_DIR}/good.json" "same=${WORK_DIR}/good.json"
  RESULT_VARIABLE result ERROR_VARIABLE standard_error)
check("result EQUAL 1" "two files of the same name: exit code 1")
string(FIND "${standard_error}" "the view name \"same\" is used by another file" position)
check("NOT position EQUAL -1" "two files of the same name: the message says so (${standard_error})")

execute_process(
  COMMAND "${TOOL}" --output "${WORK_DIR}/space.cpp" --function Test "a view=${WORK_DIR}/good.json"
  RESULT_VARIABLE result ERROR_VARIABLE standard_error)
check("result EQUAL 1" "a name with a space: exit code 1")
string(FIND "${standard_error}" "is not a valid view name" position)
check("NOT position EQUAL -1" "a name with a space: the message says so (${standard_error})")

execute_process(COMMAND "${TOOL}" --output "${WORK_DIR}/function.cpp" --function "not valid" "good=${WORK_DIR}/good.json" RESULT_VARIABLE result ERROR_QUIET OUTPUT_QUIET)
check("result EQUAL 2" "a function that is not an identifier: usage error (got ${result})")

execute_process(COMMAND "${TOOL}" RESULT_VARIABLE result ERROR_QUIET OUTPUT_QUIET)
check("result EQUAL 2" "no argument: usage error (got ${result})")

# ----- What is accepted -----------------------------------------------------------------------------------------------------------------------------

# Strict does not mean picky: a byte order mark, any whitespace, a number, an escape and a non-ASCII character are fine, and so is a document that is not an object.
run_tool(whitespace "\n\t {\"Title\": \"caf\\u00e9 é \\n\", \"Size\": [1, -2.5e3, true, null]} \r\n")
check("RESULT EQUAL 0" "valid file with whitespace and escapes: exit code 0 (${ERRORS})")
check("EXISTS \"${OUTPUT_PATH}\"" "valid file: the source is written")
file(READ "${OUTPUT_PATH}" generated)
string(FIND "${generated}" "GetEmbeddedViews_Test()" position)
check("NOT position EQUAL -1" "valid file: the function is defined")
string(FIND "${generated}" "{\"whitespace\", View0, sizeof(View0)}" position)
check("NOT position EQUAL -1" "valid file: the table row is there")

# The empty list: a table without any row.
execute_process(COMMAND "${TOOL}" --output "${WORK_DIR}/none.cpp" --function None RESULT_VARIABLE result ERROR_VARIABLE standard_error)
check("result EQUAL 0" "no file: exit code 0 (${standard_error})")
file(READ "${WORK_DIR}/none.cpp" generated)
string(FIND "${generated}" "Table" position)
check("position EQUAL -1" "no file: no table")
string(FIND "${generated}" "GetEmbeddedViews_None()" position)
check("NOT position EQUAL -1" "no file: the function is defined")

# The output is made of byte arrays, not of string literals, so no limit on the size of a view.
string(REPEAT "x" 70000 long_title)
run_tool(long_view "{\"Title\": \"${long_title}\"}")
check("RESULT EQUAL 0" "a 70 KB view: exit code 0")
file(READ "${OUTPUT_PATH}" generated)
string(FIND "${generated}" "(70013 bytes)" position)
check("NOT position EQUAL -1" "a 70 KB view: its size is in the source")
string(FIND "${generated}" "\"xxxx" position)
check("position EQUAL -1" "a 70 KB view: no string literal")

message(STATUS "embed_views_tool_test: done")
