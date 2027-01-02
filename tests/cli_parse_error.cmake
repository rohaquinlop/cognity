cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED COGNITY)
  message(FATAL_ERROR "COGNITY executable path is required")
endif()

set(work_dir "${CMAKE_CURRENT_BINARY_DIR}/cognity_cli_parse_error")
file(REMOVE_RECURSE "${work_dir}")
file(MAKE_DIRECTORY "${work_dir}")

file(WRITE "${work_dir}/bad.py" "def f(:\n    pass\n")
string(ASCII 255 invalid_byte)
file(WRITE "${work_dir}/bad_encoding.py" "def h():\n    x = \"${invalid_byte}\"\n")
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
if(NOT out MATCHES "\"function_name\": \"g\"")
  message(FATAL_ERROR "Expected surviving file row in output, got: ${out}")
endif()
if(out MATCHES "\"function_name\": \"f\"")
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
if(NOT out2 MATCHES "\"function_name\": \"g\"")
  message(FATAL_ERROR "Expected surviving row with threshold, got: ${out2}")
endif()

execute_process(
  COMMAND "${COGNITY}" "${work_dir}/bad_encoding.py" "${work_dir}/ok.py" -json
  RESULT_VARIABLE rc3
  OUTPUT_VARIABLE out3
  ERROR_VARIABLE err3
)
if(NOT rc3 EQUAL 1)
  message(FATAL_ERROR "Expected exit 1 for encoding failure, got ${rc3}\n${err3}")
endif()
if(NOT err3 MATCHES "Failed to process .*bad_encoding\.py")
  message(FATAL_ERROR "Expected encoding failure on stderr, got: ${err3}")
endif()
if(NOT out3 MATCHES "\"function_name\": \"g\"")
  message(FATAL_ERROR "Expected surviving row after encoding failure, got: ${out3}")
endif()
