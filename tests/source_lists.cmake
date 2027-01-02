# Runs cognity_check_source_lists on synthetic source lists.
# CASE selects the scenario: clean passes, duplicate and orphan fail.
cmake_minimum_required(VERSION 3.20)
if(NOT DEFINED SOURCE_DIR OR NOT DEFINED BASE_DIR OR NOT DEFINED CASE)
  message(FATAL_ERROR "SOURCE_DIR, BASE_DIR, and CASE are required")
endif()

file(MAKE_DIRECTORY "${BASE_DIR}/src")
file(WRITE "${BASE_DIR}/src/a.cpp" "")
file(WRITE "${BASE_DIR}/src/b.cpp" "")
file(WRITE "${BASE_DIR}/src/c.cpp" "")

set(COGNITY_CORE_SOURCES "src/a.cpp")
set(COGNITY_CLI_SOURCES "src/b.cpp")
set(COGNITY_TEST_SOURCES "src/c.cpp")

if(CASE STREQUAL "duplicate")
  set(COGNITY_CLI_SOURCES "./src/a.cpp")
elseif(CASE STREQUAL "orphan")
  file(WRITE "${BASE_DIR}/src/d.cpp" "")
elseif(NOT CASE STREQUAL "clean")
  message(FATAL_ERROR "Unknown CASE: ${CASE}")
endif()

include("${SOURCE_DIR}/cmake/source_lists.cmake")
cognity_check_source_lists("${BASE_DIR}")
