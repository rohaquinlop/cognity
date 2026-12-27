if(WIN32)
  message(STATUS "Skipping check.sh complexity test on Windows")
  return()
endif()

if(NOT DEFINED COGNITY)
  message(FATAL_ERROR "COGNITY executable path is required")
endif()

find_program(BASH_EXECUTABLE bash)
if(NOT BASH_EXECUTABLE)
  message(STATUS "Skipping check.sh complexity test: bash not found")
  return()
endif()

find_program(GIT_EXECUTABLE git)
if(NOT GIT_EXECUTABLE)
  message(FATAL_ERROR "git is required for check.sh complexity test")
endif()

get_filename_component(repo_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
get_filename_component(cognity_bin "${COGNITY}" ABSOLUTE)

set(work_dir "${CMAKE_CURRENT_BINARY_DIR}/cognity_cli_check_complexity")
file(REMOVE_RECURSE "${work_dir}")
file(MAKE_DIRECTORY "${work_dir}/src" "${work_dir}/include")
file(COPY "${repo_root}/scripts/check.sh" DESTINATION "${work_dir}/scripts")
file(COPY "${repo_root}/scripts/lib" DESTINATION "${work_dir}/scripts")

function(make_if_function name count out_var)
  set(content "def ${name}(x):\n")
  set(i 1)
  while(i LESS_EQUAL count)
    string(APPEND content "    if x == ${i}:\n        return ${i}\n")
    math(EXPR i "${i} + 1")
  endwhile()
  string(APPEND content "    return 0\n")
  set(${out_var} "${content}" PARENT_SCOPE)
endfunction()

function(run_git)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" ${ARGN}
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
  )
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "git ${ARGN} failed: ${out}${err}")
  endif()
endfunction()

function(run_complexity out_rc out_output)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env
      "COGNITY=${cognity_bin}"
      "CHECK_BASE=HEAD"
      "${BASH_EXECUTABLE}" "${work_dir}/scripts/check.sh" complexity
    WORKING_DIRECTORY "${work_dir}"
    RESULT_VARIABLE rc
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    OUTPUT_STRIP_TRAILING_WHITESPACE
  )
  set(${out_rc} "${rc}" PARENT_SCOPE)
  set(${out_output} "${out}\n${err}" PARENT_SCOPE)
endfunction()

run_git(init -q)
run_git(config user.email test@example.com)
run_git(config user.name Cognity Test)
run_git(config commit.gpgsign false)

set(sample "${work_dir}/src/sample.py")
make_if_function(baseline 17 baseline_src)
file(WRITE "${sample}" "${baseline_src}")
file(WRITE "${work_dir}/include/.keep" "")
run_git(add src/sample.py include/.keep)
run_git(commit -qm baseline)

# An unchanged baseline function above 15 reports but passes the gate.
run_complexity(rc out)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "Expected complexity gate pass on baseline: ${out}")
endif()
if(NOT out MATCHES "baseline")
  message(FATAL_ERROR "Missing report row for baseline function: ${out}")
endif()
if(NOT out MATCHES "No functions changed relative to")
  message(FATAL_ERROR "Missing unchanged gate message: ${out}")
endif()

# A new function at the limit of 15 passes.
make_if_function(at_limit 15 at_limit_src)
file(APPEND "${sample}" "\n${at_limit_src}")
run_complexity(rc out)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "Expected complexity gate pass at limit 15: ${out}")
endif()

# A new function over 15 fails.
make_if_function(over_limit 16 over_limit_src)
file(APPEND "${sample}" "\n${over_limit_src}")
run_complexity(rc out)
if(rc EQUAL 0)
  message(FATAL_ERROR "Expected complexity gate failure for new function: ${out}")
endif()
if(NOT out MATCHES "over_limit")
  message(FATAL_ERROR "Missing failing new function in report: ${out}")
endif()
if(NOT out MATCHES "FAILS")
  message(FATAL_ERROR "Missing FAILS gate row for new function: ${out}")
endif()

# Commit the 15-limit function, then regress it over 15.
file(WRITE "${sample}" "${baseline_src}\n${at_limit_src}")
run_git(add src/sample.py)
run_git(commit -qm at-limit)
run_complexity(rc out)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "Expected complexity gate pass after committing limit function: ${out}")
endif()
make_if_function(at_limit 16 at_limit_regressed)
file(WRITE "${sample}" "${baseline_src}\n${at_limit_regressed}")
run_complexity(rc out)
if(rc EQUAL 0)
  message(FATAL_ERROR "Expected complexity gate failure for regressed function: ${out}")
endif()
if(NOT out MATCHES "REGRESSED")
  message(FATAL_ERROR "Missing REGRESSED gate row: ${out}")
endif()
if(NOT out MATCHES "at_limit")
  message(FATAL_ERROR "Missing regressed function in report: ${out}")
endif()

execute_process(
  COMMAND "${BASH_EXECUTABLE}" "${work_dir}/scripts/check.sh" --help
  WORKING_DIRECTORY "${work_dir}"
  RESULT_VARIABLE help_rc
  OUTPUT_VARIABLE help_out
  ERROR_VARIABLE help_err
)
if(NOT help_rc EQUAL 0)
  message(FATAL_ERROR "check.sh --help failed: ${help_err}")
endif()
if(NOT help_out MATCHES "complexity")
  message(FATAL_ERROR "check.sh help does not list complexity: ${help_out}")
endif()
