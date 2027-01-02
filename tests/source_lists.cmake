# Runs cognity_check_source_lists on synthetic source lists.
# CASE selects the scenario: clean passes, duplicate, orphan, and parent fail
# with the expected message.
cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED SOURCE_DIR OR NOT DEFINED BASE_DIR OR NOT DEFINED CASE)
  message(FATAL_ERROR "SOURCE_DIR, BASE_DIR, and CASE are required")
endif()
get_filename_component(source_abs "${SOURCE_DIR}" ABSOLUTE)
get_filename_component(base_abs "${BASE_DIR}" ABSOLUTE)
string(REGEX REPLACE "/+$" "" source_abs "${source_abs}")
string(REGEX REPLACE "/+$" "" base_abs "${base_abs}")
string(TOLOWER "${source_abs}" source_key)
string(TOLOWER "${base_abs}" base_key)
string(FIND "${source_key}/" "${base_key}/" base_prefix_index)
if(NOT IS_ABSOLUTE "${BASE_DIR}" OR base_key STREQUAL source_key OR
  base_prefix_index EQUAL 0)
  message(FATAL_ERROR "BASE_DIR must be an absolute path that is not SOURCE_DIR or a parent of it")
endif()
if(NOT CASE MATCHES "^(clean|duplicate|orphan|orphan_c|orphan_cc|orphan_cxx|parent)$")
  message(FATAL_ERROR "Unknown CASE: ${CASE}")
endif()

if(CASE STREQUAL "parent")
  execute_process(
    COMMAND "${CMAKE_COMMAND}"
      "-DSOURCE_DIR=${BASE_DIR}/tree" "-DBASE_DIR=${BASE_DIR}" "-DCASE=clean"
      -P "${CMAKE_CURRENT_LIST_FILE}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
  )
  if(rc EQUAL 0)
    message(FATAL_ERROR "Expected the parent BASE_DIR guard to fail")
  endif()
  if(NOT err MATCHES "not SOURCE_DIR or a parent of it")
    message(FATAL_ERROR "Expected parent guard message on stderr, got: ${err}")
  endif()
  return()
endif()

file(REMOVE_RECURSE "${BASE_DIR}")
file(MAKE_DIRECTORY "${BASE_DIR}/src/builders")
file(WRITE "${BASE_DIR}/src/a.cpp" "")
file(WRITE "${BASE_DIR}/src/builders/nested.cpp" "")
file(WRITE "${BASE_DIR}/src/builders/notes.txt" "")

set(fixture_sources "src/a.cpp")
set(second_sources "src/builders/nested.cpp")

if(CASE STREQUAL "duplicate")
  set(second_sources "./src/a.cpp" "src/builders/nested.cpp")
elseif(CASE STREQUAL "orphan")
  file(WRITE "${BASE_DIR}/src/builders/orphan.cpp" "")
elseif(CASE STREQUAL "orphan_c")
  file(WRITE "${BASE_DIR}/src/builders/stray.c" "")
elseif(CASE STREQUAL "orphan_cc")
  file(WRITE "${BASE_DIR}/src/builders/stray.cc" "")
elseif(CASE STREQUAL "orphan_cxx")
  file(WRITE "${BASE_DIR}/src/builders/stray.cxx" "")
endif()

set(driver "${BASE_DIR}/driver.cmake")
file(WRITE "${driver}" "include(\"${SOURCE_DIR}/cmake/source_lists.cmake\")\n")
foreach(source ${fixture_sources})
  file(APPEND "${driver}" "list(APPEND COGNITY_FIXTURE_SOURCES \"${source}\")\n")
endforeach()
foreach(source ${second_sources})
  file(APPEND "${driver}" "list(APPEND COGNITY_SECOND_SOURCES \"${source}\")\n")
endforeach()
file(APPEND "${driver}" "cognity_check_source_lists(\"${BASE_DIR}\")\n")

execute_process(
  COMMAND "${CMAKE_COMMAND}" -P "${driver}"
  RESULT_VARIABLE rc
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err
)

if(CASE STREQUAL "clean")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "Expected a passing check, got exit ${rc}\n${err}\n${out}")
  endif()
elseif(CASE STREQUAL "duplicate")
  if(rc EQUAL 0)
    message(FATAL_ERROR "Expected the duplicate check to fail")
  endif()
  if(NOT err MATCHES "a\\.cpp appears in more than one COGNITY_[*]_SOURCES list")
    message(FATAL_ERROR "Expected duplicate message on stderr, got: ${err}")
  endif()
elseif(CASE STREQUAL "orphan")
  if(rc EQUAL 0)
    message(FATAL_ERROR "Expected the orphan check to fail")
  endif()
  if(NOT err MATCHES "orphan\\.cpp is in no COGNITY_[*]_SOURCES list")
    message(FATAL_ERROR "Expected orphan message on stderr, got: ${err}")
  endif()
elseif(CASE STREQUAL "orphan_c")
  if(rc EQUAL 0)
    message(FATAL_ERROR "Expected the orphan check to fail")
  endif()
  if(NOT err MATCHES "stray\\.c is in no COGNITY_[*]_SOURCES list")
    message(FATAL_ERROR "Expected orphan message on stderr, got: ${err}")
  endif()
elseif(CASE STREQUAL "orphan_cc")
  if(rc EQUAL 0)
    message(FATAL_ERROR "Expected the orphan check to fail")
  endif()
  if(NOT err MATCHES "stray\\.cc is in no COGNITY_[*]_SOURCES list")
    message(FATAL_ERROR "Expected orphan message on stderr, got: ${err}")
  endif()
elseif(CASE STREQUAL "orphan_cxx")
  if(rc EQUAL 0)
    message(FATAL_ERROR "Expected the orphan check to fail")
  endif()
  if(NOT err MATCHES "stray\\.cxx is in no COGNITY_[*]_SOURCES list")
    message(FATAL_ERROR "Expected orphan message on stderr, got: ${err}")
  endif()
endif()
