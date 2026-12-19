if(NOT DEFINED LUCY_EXECUTABLE OR NOT DEFINED SOURCE_DIR OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "LUCY_EXECUTABLE, SOURCE_DIR, and WORK_DIR are required")
endif()
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}/home/custom_stdlib" "${WORK_DIR}/wrong_stdlib")
file(WRITE "${WORK_DIR}/home/.lucyrc" "[paths]\nstdlib = \"custom_stdlib\"\n")
file(WRITE "${WORK_DIR}/.lucyrc" "[paths]\nstdlib = \"wrong_stdlib\"\n")
file(WRITE "${WORK_DIR}/home/custom_stdlib/config_only.lucy" "const origin = \"resolved-through-home-lucyrc\"\n")
file(WRITE "${WORK_DIR}/wrong_stdlib/config_only.lucy" "const origin = \"resolved-through-project-lucyrc\"\n")
file(WRITE "${WORK_DIR}/main.lucy" "import config_only\nprintln config_only.origin\n")
if(WIN32)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env "USERPROFILE=${WORK_DIR}/home" "HOME=${WORK_DIR}/home"
      "${LUCY_EXECUTABLE}" "${WORK_DIR}/main.lucy"
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
else()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env "HOME=${WORK_DIR}/home" "XDG_CONFIG_HOME=${WORK_DIR}/ignore-xdg"
      "${LUCY_EXECUTABLE}" "${WORK_DIR}/main.lucy"
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
endif()
if(NOT result EQUAL 0 OR NOT output MATCHES "resolved-through-home-lucyrc")
  message(FATAL_ERROR "Lucy must read only ~/.lucyrc: ${output}${error}")
endif()
if(output MATCHES "resolved-through-project-lucyrc")
  message(FATAL_ERROR "Lucy incorrectly loaded a project-local .lucyrc")
endif()
file(REMOVE_RECURSE "${WORK_DIR}")
