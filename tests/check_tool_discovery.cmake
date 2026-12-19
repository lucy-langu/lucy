if(NOT DEFINED LUCY_EXECUTABLE OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "LUCY_EXECUTABLE and WORK_DIR are required")
endif()
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY
  "${WORK_DIR}/home/.lucy/tools/greet"
  "${WORK_DIR}/home/.lucy/tools/hello"
  "${WORK_DIR}/project/.lucy/tools/greet")
file(WRITE "${WORK_DIR}/project/lucy.toml" "[project]\nname = \"tool_discovery_test\"\nversion = \"0.1.0\"\n")
file(WRITE "${WORK_DIR}/home/.lucy/tools/greet/main.lucy" "println \"global:\" + ARGV[2]\n")
file(WRITE "${WORK_DIR}/home/.lucy/tools/hello/main.lucy" "println \"hello-from-home\"\n")
file(WRITE "${WORK_DIR}/project/.lucy/tools/greet/main.lucy" "println \"project:\" + ARGV[2]\n")

if(WIN32)
  set(ENV_PREFIX "USERPROFILE=${WORK_DIR}/home")
else()
  set(ENV_PREFIX "HOME=${WORK_DIR}/home")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "${ENV_PREFIX}" "${LUCY_EXECUTABLE}" tools
  WORKING_DIRECTORY "${WORK_DIR}/project"
  RESULT_VARIABLE list_result OUTPUT_VARIABLE list_output ERROR_VARIABLE list_error)
if(NOT list_result EQUAL 0 OR NOT list_output MATCHES "greet" OR NOT list_output MATCHES "hello")
  message(FATAL_ERROR "Lucy did not discover home/project tools: ${list_output}${list_error}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "${ENV_PREFIX}" "${LUCY_EXECUTABLE}" greet world
  WORKING_DIRECTORY "${WORK_DIR}/project"
  RESULT_VARIABLE local_result OUTPUT_VARIABLE local_output ERROR_VARIABLE local_error)
if(NOT local_result EQUAL 0 OR NOT local_output MATCHES "project:world")
  message(FATAL_ERROR "Project tool did not override the global tool: ${local_output}${local_error}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "${ENV_PREFIX}" "${LUCY_EXECUTABLE}" greet world
  WORKING_DIRECTORY "${WORK_DIR}"
  RESULT_VARIABLE global_result OUTPUT_VARIABLE global_output ERROR_VARIABLE global_error)
if(NOT global_result EQUAL 0 OR NOT global_output MATCHES "global:world")
  message(FATAL_ERROR "Home tool was not available outside a project: ${global_output}${global_error}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "${ENV_PREFIX}" "${LUCY_EXECUTABLE}" hello
  WORKING_DIRECTORY "${WORK_DIR}/project"
  RESULT_VARIABLE home_result OUTPUT_VARIABLE home_output ERROR_VARIABLE home_error)
if(NOT home_result EQUAL 0 OR NOT home_output MATCHES "hello-from-home")
  message(FATAL_ERROR "A home-only tool was not executable: ${home_output}${home_error}")
endif()
file(REMOVE_RECURSE "${WORK_DIR}")
