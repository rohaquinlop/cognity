if(NOT DEFINED COGNITY)
  message(FATAL_ERROR "COGNITY executable path is required")
endif()

set(work_dir "${CMAKE_CURRENT_BINARY_DIR}/cognity_cli_parse_error")
file(REMOVE_RECURSE "${work_dir}")
file(MAKE_DIRECTORY "${work_dir}")

file(WRITE "${work_dir}/bad.py" "def f(:\n    pass\n")
file(WRITE "${work_dir}/ok.py" "def g(x):\n    if x:\n        return 1\n")

execute_process(
  COMMAND "${COGNITY}" "${work_dir}/bad.py" "${work_dir}/ok.py" -json
  RESULT_VARIABLE rc
  OUTPUT_VARIABLE out
  ERROR_VARIABLE err
)
if(NOT rc EQUAL 1)
  message(FATAL_ERROR "Expected exit 1 for parse failure, got ${rc}\n${err}")
endif()
if(NOT err MATCHES "Failed to process .*bad\\.py")
  message(FATAL_ERROR "Expected file failure on stderr, got: ${err}")
endif()
if(NOT out MATCHES "\"function\": \"g@1\"")
  message(FATAL_ERROR "Expected surviving file row in output, got: ${out}")
endif()
if(out MATCHES "\"function\": \"f@1\"")
  message(FATAL_ERROR "Failed file row leaked into output: ${out}")
endif()

execute_process(
  COMMAND "${COGNITY}" "${work_dir}/bad.py" "${work_dir}/ok.py" -mx 0 -json
  RESULT_VARIABLE rc2
  OUTPUT_VARIABLE out2
  ERROR_VARIABLE err2
)
if(NOT rc2 EQUAL 1)
  message(FATAL_ERROR "Parse failure must keep exit 1 over threshold, got ${rc2}\n${err2}")
endif()
if(NOT out2 MATCHES "\"function\": \"g@1\"")
  message(FATAL_ERROR "Expected surviving row with threshold, got: ${out2}")
endif()
