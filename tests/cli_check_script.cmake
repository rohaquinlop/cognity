cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED COGNITY)
  message(FATAL_ERROR "COGNITY executable path is required")
endif()

set(work_dir "${CMAKE_CURRENT_BINARY_DIR}/cognity_cli_check_script")
file(REMOVE_RECURSE "${work_dir}")
file(MAKE_DIRECTORY "${work_dir}")

file(WRITE "${work_dir}/module.py"
  "if a:\n    pass\n\ndef f(k=(x if a else b)):\n    if k:\n        return 1\n"
)

execute_process(
  COMMAND "${COGNITY}" "${work_dir}/module.py" -json
  RESULT_VARIABLE rc_plain
  OUTPUT_VARIABLE out_plain
  ERROR_VARIABLE err_plain
)
if(NOT rc_plain EQUAL 0)
  message(FATAL_ERROR "Expected exit 0 without --check-script, got ${rc_plain}\n${err_plain}")
endif()
if(NOT out_plain MATCHES "\"function_name\": \"f\"")
  message(FATAL_ERROR "Missing function row without --check-script: ${out_plain}")
endif()
if(out_plain MATCHES "<module>")
  message(FATAL_ERROR "Unexpected <module> row without --check-script: ${out_plain}")
endif()

execute_process(
  COMMAND "${COGNITY}" "${work_dir}/module.py" --check-script -json
  RESULT_VARIABLE rc_flag
  OUTPUT_VARIABLE out_flag
  ERROR_VARIABLE err_flag
)
if(NOT rc_flag EQUAL 0)
  message(FATAL_ERROR "Expected exit 0 with --check-script, got ${rc_flag}\n${err_flag}")
endif()
if(NOT out_flag MATCHES "\"function_name\": \"<module>\"")
  message(FATAL_ERROR "Missing <module> row with --check-script: ${out_flag}")
endif()
if(NOT out_flag MATCHES "\"complexity\": 2")
  message(FATAL_ERROR "Wrong <module> complexity with --check-script: ${out_flag}")
endif()

file(WRITE "${work_dir}/cognity.toml"
  "paths = [\"${work_dir}/module.py\"]\ncheck_script = true\n"
)
execute_process(
  COMMAND "${COGNITY}" -json
  WORKING_DIRECTORY "${work_dir}"
  RESULT_VARIABLE rc_cfg
  OUTPUT_VARIABLE out_cfg
  ERROR_VARIABLE err_cfg
)
if(NOT rc_cfg EQUAL 0)
  message(FATAL_ERROR "Expected exit 0 with check_script config, got ${rc_cfg}\n${err_cfg}")
endif()
if(NOT out_cfg MATCHES "\"function_name\": \"<module>\"")
  message(FATAL_ERROR "Missing <module> row from config: ${out_cfg}")
endif()

file(WRITE "${work_dir}/cognity.toml"
  "paths = [\"${work_dir}/module.py\"]\ncheck_script = false\n"
)
execute_process(
  COMMAND "${COGNITY}" --check-script -json
  WORKING_DIRECTORY "${work_dir}"
  RESULT_VARIABLE rc_override
  OUTPUT_VARIABLE out_override
  ERROR_VARIABLE err_override
)
if(NOT rc_override EQUAL 0)
  message(FATAL_ERROR "Expected exit 0 with CLI override, got ${rc_override}\n${err_override}")
endif()
if(NOT out_override MATCHES "\"function_name\": \"<module>\"")
  message(FATAL_ERROR "CLI --check-script did not override config: ${out_override}")
endif()

file(WRITE "${work_dir}/decorated.py"
  "@deco\ndef f(x):\n    if x:\n        return 1\n    return 0\n"
)
execute_process(
  COMMAND "${COGNITY}" "${work_dir}/decorated.py" -json
  RESULT_VARIABLE rc_decorated
  OUTPUT_VARIABLE out_decorated
  ERROR_VARIABLE err_decorated
)
if(NOT rc_decorated EQUAL 0)
  message(FATAL_ERROR "Expected exit 0 for decorated function, got ${rc_decorated}\n${err_decorated}")
endif()
if(NOT out_decorated MATCHES "\"function_name\": \"f\"")
  message(FATAL_ERROR "Missing decorated function row: ${out_decorated}")
endif()
if(NOT out_decorated MATCHES "\"line_start\": 1,")
  message(FATAL_ERROR "Decorated function line_start mismatch: ${out_decorated}")
endif()
if(NOT out_decorated MATCHES "\"line_end\": 5,")
  message(FATAL_ERROR "Decorated function line_end mismatch: ${out_decorated}")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/cli_parity.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/cli_workflows.cmake")
