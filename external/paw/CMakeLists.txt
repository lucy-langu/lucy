cmake_minimum_required(VERSION 3.16)
project(Paw VERSION 0.4.0 LANGUAGES CXX)

# Paw is an independently built CLI. It links to the installed/source Lucy
# runtime, but it is not a target of Lucy's normal build or installation.
set(LUCY_SOURCE_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." CACHE PATH "Lucy source tree")
find_package(Threads REQUIRED)
add_subdirectory("${LUCY_SOURCE_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/lucy-core")

add_executable(paw launcher.cpp)
target_compile_features(paw PRIVATE cxx_std_17)
target_compile_definitions(paw PRIVATE
  LUCY_SOURCE_DIR="${LUCY_SOURCE_ROOT}"
  LUCY_VERSION_STRING="2.1.0"
  PAW_VERSION_STRING="${PROJECT_VERSION}")
target_link_libraries(paw PRIVATE lucy_runtime Threads::Threads)

add_custom_command(TARGET paw POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:lucy> $<TARGET_FILE_DIR:paw>
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:lucy_runtime> $<TARGET_FILE_DIR:paw>
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${LUCY_SOURCE_ROOT}/stdlib" "$<TARGET_FILE_DIR:paw>/stdlib"
  COMMENT "Staging Lucy runtime and standard library beside the standalone Paw executable")

if(UNIX AND NOT APPLE)
  set_target_properties(paw PROPERTIES INSTALL_RPATH "$ORIGIN/../lib" BUILD_RPATH "$ORIGIN")
elseif(APPLE)
  set_target_properties(paw PROPERTIES INSTALL_RPATH "@loader_path/../lib" BUILD_RPATH "@loader_path")
endif()
install(TARGETS paw RUNTIME DESTINATION bin)
install(DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/" DESTINATION share/paw
  FILES_MATCHING PATTERN "*.lucy")
