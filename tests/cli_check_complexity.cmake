cmake_minimum_required(VERSION 3.20)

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

function(run_complexity out_rc out_output)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env
      "COGNITY=${cognity_bin}"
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

set(sample "${work_dir}/src/sample.py")
file(WRITE "${work_dir}/include/.keep" "")

# A function at the limit of 15 passes.
make_if_function(at_limit 15 at_limit_src)
file(WRITE "${sample}" "${at_limit_src}")
run_complexity(rc out)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "Expected complexity gate pass at limit 15: ${out}")
endif()
if(NOT out MATCHES "No functions above complexity 15\\.")
  message(FATAL_ERROR "Missing clean report message: ${out}")
endif()

# A function over 15 fails.
make_if_function(over_limit 16 over_limit_src)
file(WRITE "${sample}" "${over_limit_src}")
run_complexity(rc out)
if(rc EQUAL 0)
  message(FATAL_ERROR "Expected complexity gate failure for function above 15: ${out}")
endif()
if(NOT out MATCHES "over_limit")
  message(FATAL_ERROR "Missing failing function in report: ${out}")
endif()
if(NOT out MATCHES "over_limit 16")
  message(FATAL_ERROR "Missing complexity value in report: ${out}")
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
