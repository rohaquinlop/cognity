cmake_minimum_required(VERSION 3.20)

project(cognity VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(COGNITY_WERROR "Treat compiler warnings as errors" OFF)

function(cognity_set_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /utf-8)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    if(COGNITY_WERROR)
      target_compile_options(${target} PRIVATE /WX)
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
      # Designated initializers rely on default member initializers.
      target_compile_options(${target} PRIVATE -Wno-missing-field-initializers)
    endif()
    if(COGNITY_WERROR)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
  endif()
endfunction()

# Link the MSVC runtime statically so Windows binaries run without the
# VC++ redistributable.
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Grammars are always fetched from upstream (no vendored copies kept)

include(FetchContent)
find_package(Threads REQUIRED)

# Pinned tree-sitter core version
set(TS_CORE_TAG        "v0.27.3")

# Pinned grammar versions (tags). ts_populate_grammar clones shallowly; a commit
# SHA pin needs a full clone, so add a parameter to that helper and pass
# GIT_SHALLOW OFF for that repository. A tag bump needs a clean build directory
# or a fresh FETCHCONTENT_BASE_DIR: a disconnected configure keeps the checkout.
# To update, edit these values directly.
set(TS_PYTHON_TAG      "v0.25.0")
set(TS_JAVASCRIPT_TAG  "v0.23.0")
set(TS_TYPESCRIPT_TAG  "v0.23.0")
set(TS_C_TAG           "v0.23.0")
set(TS_CPP_TAG         "v0.23.0")
set(TS_RUST_TAG        "v0.24.2")

# Helper to add a Tree-sitter grammar as a static library
# Usage: ts_add_grammar(<lang> <path-to-grammar-root>)
# Ex:    ts_add_grammar(javascript "${CMAKE_SOURCE_DIR}/tree-sitter-javascript")
function(ts_add_grammar LANG GRAMMAR_DIR)
  set(srcs
    "${GRAMMAR_DIR}/src/parser.c"
  )

  # Many grammars have external scanner, it can be C or C++
  if(EXISTS "${GRAMMAR_DIR}/src/scanner.c")
    list(APPEND srcs "${GRAMMAR_DIR}/src/scanner.c")
  elseif(EXISTS "${GRAMMAR_DIR}/src/scanner.cc")
    list(APPEND srcs "${GRAMMAR_DIR}/src/scanner.cc")
    # Ensure CMake compiles it as C++
    set_source_files_properties("${GRAMMAR_DIR}/src/scanner.cc" PROPERTIES LANGUAGE CXX)
  endif()

  add_library(ts_${LANG} STATIC ${srcs})
  target_include_directories(ts_${LANG} SYSTEM PUBLIC
    ${GRAMMAR_DIR}/src
  )
  target_link_libraries(ts_${LANG} PUBLIC tree_sitter)
endfunction()

function(ts_populate_grammar FETCH_NAME REPO TAG)
  FetchContent_Declare(
    ${FETCH_NAME}
    GIT_REPOSITORY ${REPO}
    GIT_TAG        ${TAG}
    GIT_SHALLOW    TRUE
  )
  if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
  endif()
  FetchContent_Populate(${FETCH_NAME})
  set(${FETCH_NAME}_SOURCE_DIR "${${FETCH_NAME}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

function(ts_fetch_grammar LANG REPO TAG)
  # REPO should be full git URL, e.g. https://github.com/tree-sitter/tree-sitter-python
  string(TOLOWER "${LANG}" LANG_LOWER)
  set(FETCH_NAME ts_${LANG_LOWER}_repo)
  ts_populate_grammar(${FETCH_NAME} ${REPO} ${TAG})
  ts_add_grammar(${LANG_LOWER} ${${FETCH_NAME}_SOURCE_DIR})
endfunction()

# Populate tree-sitter core without adding its CMake project, so its install
# rules stay out of the Cognity install prefix.
ts_populate_grammar(ts_core_repo https://github.com/tree-sitter/tree-sitter ${TS_CORE_TAG})
add_library(tree_sitter STATIC
  "${ts_core_repo_SOURCE_DIR}/lib/src/lib.c"
)
target_include_directories(tree_sitter SYSTEM PUBLIC
  "${ts_core_repo_SOURCE_DIR}/lib/include"
  # Needed for vendored ICU unicode headers (unicode/*.h)
  "${ts_core_repo_SOURCE_DIR}/lib/src"
)

# Always fetch grammars from upstream
ts_fetch_grammar(PYTHON https://github.com/tree-sitter/tree-sitter-python ${TS_PYTHON_TAG})
ts_fetch_grammar(JAVASCRIPT https://github.com/tree-sitter/tree-sitter-javascript ${TS_JAVASCRIPT_TAG})
# tree-sitter-typescript holds both the TypeScript and TSX grammars. Populate
# the repository once and add both grammars from the same checkout.
ts_populate_grammar(ts_typescript_repo https://github.com/tree-sitter/tree-sitter-typescript ${TS_TYPESCRIPT_TAG})
ts_add_grammar(typescript "${ts_typescript_repo_SOURCE_DIR}/typescript")
ts_add_grammar(tsx "${ts_typescript_repo_SOURCE_DIR}/tsx")
ts_fetch_grammar(C https://github.com/tree-sitter/tree-sitter-c ${TS_C_TAG})
ts_fetch_grammar(CPP https://github.com/tree-sitter/tree-sitter-cpp ${TS_CPP_TAG})
ts_fetch_grammar(RUST https://github.com/tree-sitter/tree-sitter-rust ${TS_RUST_TAG})

# Grammar node-types.json files, read by the test coverage gate.
# Each row is lang:repo:subdir; repo names the ts_<repo>_repo FetchContent entry.
set(COGNITY_NODE_TYPES_DEFS)
foreach(PAIR python:python:src javascript:javascript:src typescript:typescript:typescript/src tsx:typescript:tsx/src c:c:src cpp:cpp:src rust:rust:src)
  string(REPLACE ":" ";" PAIR "${PAIR}")
  list(GET PAIR 0 NT_LANG)
  list(GET PAIR 1 NT_REPO)
  list(GET PAIR 2 NT_SUBDIR)
  FetchContent_GetProperties(ts_${NT_REPO}_repo SOURCE_DIR NT_DIR)
  file(TO_CMAKE_PATH "${NT_DIR}/${NT_SUBDIR}/node-types.json" NT_PATH)
  string(TOUPPER "${NT_LANG}" NT_UPPER)
  list(APPEND COGNITY_NODE_TYPES_DEFS "COGNITY_NODE_TYPES_${NT_UPPER}=\"${NT_PATH}\"")
endforeach()

# JSON reader for caches, snapshots, the language server, and the test gate
set(NLOHMANN_JSON_VERSION "v3.12.0")
set(JSON_SystemInclude ON CACHE BOOL "Include nlohmann/json as system headers")
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(
  nlohmann_json
  URL      https://github.com/nlohmann/json/releases/download/${NLOHMANN_JSON_VERSION}/json.tar.xz
  URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
)
FetchContent_MakeAvailable(nlohmann_json)


# Sources the three executables need, compiled once as an object library.
# Add a source needed by all three here once.
set(COGNITY_CORE_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/src/console.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/cli_arguments.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/config.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/config_toml.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/file_operations.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/cognitive_complexity.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/refactor_rules.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/rules/python_rules.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/rules/python_text.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/recursion.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/languages.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/builders/gsg_builder_base.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/builders/python_gsg_builder.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/builders/python_recursion.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/builders/javascript_gsg_builder.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/builders/javascript_recursion.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/builders/c_gsg_builder.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/builders/c_recursion.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/builders/rust_gsg_builder.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/builders/rust_recursion.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/gitignore.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/markers.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/output.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/sourcing.cpp"
)

# Sources the CLI and test executables need, compiled once as an object library.
set(COGNITY_RUNTIME_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/src/analysis_runner.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/cache.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/diff.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/diff_bodies.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/diff_format.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/diff_git.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/diff_process.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/fix_engine.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/snapshot.cpp"
)

set(COGNITY_CLI_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/main_fix.cpp"
)

# Source the CLI and the language server share, compiled once as an object library.
set(COGNITY_LSP_SERVER_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/src/lsp_server.cpp"
)

set(COGNITY_LSP_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/src/lsp_main.cpp"
)

set(COGNITY_TEST_SOURCES
  tests/test_cache.cpp
  tests/test_config.cpp
  tests/test_cli.cpp
  tests/test_complexity.cpp
  tests/test_fix.cpp
  tests/test_harness.cpp
  tests/test_misc.cpp
  tests/test_output.cpp
  tests/test_recursion.cpp
  tests/test_rules.cpp
  tests/test_sourcing.cpp
)

# A source in two lists compiles twice, and a file in no list never compiles.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/source_lists.cmake")
cognity_check_source_lists("${CMAKE_CURRENT_SOURCE_DIR}")

add_library(cognity_core OBJECT ${COGNITY_CORE_SOURCES})
cognity_set_warnings(cognity_core)
target_link_libraries(cognity_core PUBLIC
  ts_python
  ts_javascript
  ts_typescript
  ts_tsx
  ts_c
  ts_cpp
  ts_rust
  tree_sitter
  nlohmann_json::nlohmann_json
  Threads::Threads
)
# include/compatibility.h rejects a translation unit without COGNITY_VERSION, so
# the executables that compile their own sources define it as well.
target_compile_definitions(cognity_core PRIVATE COGNITY_VERSION="${PROJECT_VERSION}")

add_library(cognity_lsp_server OBJECT ${COGNITY_LSP_SERVER_SOURCES})
cognity_set_warnings(cognity_lsp_server)
target_link_libraries(cognity_lsp_server PUBLIC cognity_core)
target_compile_definitions(cognity_lsp_server PRIVATE COGNITY_VERSION="${PROJECT_VERSION}")

add_library(cognity_runtime OBJECT ${COGNITY_RUNTIME_SOURCES})
cognity_set_warnings(cognity_runtime)
target_link_libraries(cognity_runtime PUBLIC cognity_core)
target_compile_definitions(cognity_runtime PRIVATE COGNITY_VERSION="${PROJECT_VERSION}")

add_executable(cognity ${COGNITY_CLI_SOURCES})
cognity_set_warnings(cognity)
target_link_libraries(cognity PRIVATE cognity_core cognity_runtime cognity_lsp_server)

target_compile_definitions(cognity PRIVATE COGNITY_VERSION="${PROJECT_VERSION}")

add_executable(cognity_lsp ${COGNITY_LSP_SOURCES})
cognity_set_warnings(cognity_lsp)
target_link_libraries(cognity_lsp PRIVATE cognity_core cognity_lsp_server)
target_compile_definitions(cognity_lsp PRIVATE COGNITY_VERSION="${PROJECT_VERSION}")
set_target_properties(cognity_lsp PROPERTIES OUTPUT_NAME "cognity-lsp")

# Test runner for Python compatibility fixtures
add_executable(cognity_tests ${COGNITY_TEST_SOURCES})
cognity_set_warnings(cognity_tests)
target_link_libraries(cognity_tests PRIVATE cognity_core cognity_runtime)
target_compile_definitions(cognity_tests PRIVATE ${COGNITY_NODE_TYPES_DEFS}
  COGNITY_VERSION="${PROJECT_VERSION}")

enable_testing()
add_test(NAME cognity_complexity_tests COMMAND cognity_tests)
add_test(
  NAME cognity_cli_parse_error
  COMMAND ${CMAKE_COMMAND}
    -DCOGNITY=$<TARGET_FILE:cognity>
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_parse_error.cmake
)
add_test(
  NAME cognity_cli_check_script
  COMMAND ${CMAKE_COMMAND}
    -DCOGNITY=$<TARGET_FILE:cognity>
    -DPROJECT_VERSION=${PROJECT_VERSION}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_check_script.cmake
)
add_test(
  NAME cognity_cli_parity
  COMMAND ${CMAKE_COMMAND}
    -DCOGNITY=$<TARGET_FILE:cognity>
    -DPROJECT_VERSION=${PROJECT_VERSION}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_parity.cmake
)
add_test(
  NAME cognity_cli_workflows
  COMMAND ${CMAKE_COMMAND}
    -DCOGNITY=$<TARGET_FILE:cognity>
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_workflows.cmake
)
add_test(
  NAME cognity_cli_rules
  COMMAND ${CMAKE_COMMAND}
    -DCOGNITY=$<TARGET_FILE:cognity>
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_rules.cmake
)
add_test(
  NAME cognity_cli_lsp
  COMMAND ${CMAKE_COMMAND}
    -DCOGNITY=$<TARGET_FILE:cognity>
    -DCOGNITY_LSP=$<TARGET_FILE:cognity_lsp>
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_lsp.cmake
)
add_test(
  NAME cognity_cli_check_complexity
  COMMAND ${CMAKE_COMMAND}
    -DCOGNITY=$<TARGET_FILE:cognity>
    -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_check_complexity.cmake
)

foreach(CASE clean duplicate orphan)
  add_test(
    NAME cognity_source_lists_${CASE}
    COMMAND ${CMAKE_COMMAND}
      -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
      -DBASE_DIR=${CMAKE_CURRENT_BINARY_DIR}/source_list_${CASE}
      -DCASE=${CASE}
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/source_lists.cmake
  )
endforeach()
set_tests_properties(cognity_source_lists_duplicate
  cognity_source_lists_orphan PROPERTIES WILL_FAIL TRUE)

include(GNUInstallDirs)
install(
  TARGETS cognity cognity_lsp
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
