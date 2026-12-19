if(NOT DEFINED LUCY_EXECUTABLE OR NOT DEFINED INPUT_FILE)
  message(FATAL_ERROR "LUCY_EXECUTABLE and INPUT_FILE are required")
endif()
execute_process(
  COMMAND "${LUCY_EXECUTABLE}" --interactive
  INPUT_FILE "${INPUT_FILE}"
  RESULT_VARIABLE result
  OUTPUT_VARIABLE output
  ERROR_VARIABLE error
  TIMEOUT 20)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "Lucy REPL exited with ${result}: ${output}${error}")
endif()
if(NOT output MATCHES "REPL_LUCY_CONTROLLER_OK")
  message(FATAL_ERROR "Lucy-authored REPL controller did not evaluate input: ${output}${error}")
endif()
if(NOT output MATCHES "REPL_LUCY_MULTILINE_OK")
  message(FATAL_ERROR "Lucy-authored REPL did not preserve multiline input: ${output}${error}")
endif()
if(NOT output MATCHES "2.1.0")
  message(FATAL_ERROR "Lucy-authored REPL version command failed: ${output}${error}")
endif()
