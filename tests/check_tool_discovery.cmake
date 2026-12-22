if(NOT DEFINED LUCY_EXECUTABLE OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "LUCY_EXECUTABLE and WORK_DIR are required")
endif()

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

# Manifest-based global packages: libraries are import-only, tools are executable.
file(MAKE_DIRECTORY
  "${WORK_DIR}/project"
  "${WORK_DIR}/home/.lucy/packages/colorkit/src"
  "${WORK_DIR}/home/.lucy/packages/hello_tool"
  "${WORK_DIR}/home/.lucy/packages/broken_tool")
file(WRITE "${WORK_DIR}/home/.lucy/packages/colorkit/lucy.package"
  "[package]\nname = \"colorkit\"\nversion = \"1.0.0\"\ntype = \"library\"\n")
file(WRITE "${WORK_DIR}/home/.lucy/packages/colorkit/src/init.lucy"
  "func answer() { return 42 }\n")
file(WRITE "${WORK_DIR}/home/.lucy/packages/hello_tool/lucy.package"
  "[package]\nname = \"hello_tool\"\nversion = \"1.0.0\"\ntype = \"tool\"\n[tool]\nentry = \"tool.lucy\"\ncommand = \"hello-tool\"\n")
file(WRITE "${WORK_DIR}/home/.lucy/packages/hello_tool/tool.lucy"
  "println(\"manifest-tool-ran\")\n")
file(WRITE "${WORK_DIR}/home/.lucy/packages/broken_tool/lucy.package"
  "[package]\nname = \"broken_tool\"\ntype = \"tool\"\n[tool]\ncommand = \"broken\"\n")

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "${ENV_PREFIX}" "${LUCY_EXECUTABLE}" tools
  WORKING_DIRECTORY "${WORK_DIR}/project"
  RESULT_VARIABLE manifest_list_result OUTPUT_VARIABLE manifest_list_output ERROR_VARIABLE manifest_list_error)
if(NOT manifest_list_result EQUAL 0 OR NOT manifest_list_output MATCHES "hello-tool" OR
   manifest_list_output MATCHES "colorkit" OR manifest_list_error MATCHES "colorkit")
  message(FATAL_ERROR "Library/tool discovery failed: ${manifest_list_output}${manifest_list_error}")
endif()
if(NOT manifest_list_error MATCHES "broken_tool" OR NOT manifest_list_error MATCHES "missing \\[tool\\].entry")
  message(FATAL_ERROR "Malformed tool manifest did not produce a useful diagnostic: ${manifest_list_error}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "${ENV_PREFIX}" "${LUCY_EXECUTABLE}" hello-tool
  WORKING_DIRECTORY "${WORK_DIR}/project"
  RESULT_VARIABLE manifest_run_result OUTPUT_VARIABLE manifest_run_output ERROR_VARIABLE manifest_run_error)
if(NOT manifest_run_result EQUAL 0 OR NOT manifest_run_output MATCHES "manifest-tool-ran")
  message(FATAL_ERROR "Tool did not execute with a library installed: ${manifest_run_output}${manifest_run_error}")
endif()

file(WRITE "${WORK_DIR}/project/import_library.lucy"
  "import colorkit\nassert colorkit.answer() == 42\nprintln(\"library-import-ok\")\n")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "${ENV_PREFIX}" "${LUCY_EXECUTABLE}" "${WORK_DIR}/project/import_library.lucy"
  WORKING_DIRECTORY "${WORK_DIR}/project"
  RESULT_VARIABLE import_result OUTPUT_VARIABLE import_output ERROR_VARIABLE import_error)
if(NOT import_result EQUAL 0 OR NOT import_output MATCHES "library-import-ok")
  message(FATAL_ERROR "Installed library import regressed: ${import_output}${import_error}")
endif()

# The direct shim must retain the same dispatch contract on both platforms.
set(SHIM_DIR "${WORK_DIR}/shim-bin")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env "${ENV_PREFIX}" "${LUCY_EXECUTABLE}" install-tool-shims "${SHIM_DIR}"
  WORKING_DIRECTORY "${WORK_DIR}/project"
  RESULT_VARIABLE shim_result OUTPUT_VARIABLE shim_output ERROR_VARIABLE shim_error)
if(NOT shim_result EQUAL 0)
  message(FATAL_ERROR "Tool shim generation failed: ${shim_output}${shim_error}")
endif()
if(WIN32)
  if(NOT EXISTS "${SHIM_DIR}/hello-tool.cmd")
    message(FATAL_ERROR "Windows command shim was not generated")
  endif()
else()
  if(NOT EXISTS "${SHIM_DIR}/hello-tool" OR NOT IS_EXECUTABLE "${SHIM_DIR}/hello-tool")
    message(FATAL_ERROR "Unix command shim was not generated or is not executable")
  endif()
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env "${ENV_PREFIX}" "${SHIM_DIR}/hello-tool"
    WORKING_DIRECTORY "${WORK_DIR}/project"
    RESULT_VARIABLE shim_run_result OUTPUT_VARIABLE shim_run_output ERROR_VARIABLE shim_run_error)
  if(NOT shim_run_result EQUAL 0 OR NOT shim_run_output MATCHES "manifest-tool-ran")
    message(FATAL_ERROR "Generated Unix shim failed: ${shim_run_output}${shim_run_error}")
  endif()
endif()
file(REMOVE_RECURSE "${WORK_DIR}")
