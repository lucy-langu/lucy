cmake_minimum_required(VERSION 3.16)

project(lucy VERSION 2.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CTest)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)

option(LUCY_ENABLE_SQLITE "Enable built-in SQLite support" ON)
option(LUCY_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer (GCC/Clang)" OFF)

# -----------------------------------------------------------------------------
# Runtime and terminal adapter
# -----------------------------------------------------------------------------

add_library(lucy_terminal STATIC
  src/repl.cpp
)
target_include_directories(lucy_terminal PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)
set_target_properties(lucy_terminal PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(lucy_runtime SHARED
  src/lucy.cpp
  src/lexer.cpp
  src/parser.cpp
  src/runtime.cpp
  src/environment.cpp
  src/type_system.cpp
  src/value.cpp
  src/phase2.cpp
  src/stdlib_native.cpp
  src/extension.cpp
)

target_include_directories(lucy_runtime PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
)
target_link_libraries(lucy_runtime PRIVATE lucy_terminal)

if(WIN32)
  target_compile_definitions(lucy_runtime PRIVATE
    NOMINMAX
    _WIN32_WINNT=0x0601
    WINVER=0x0601
  )
  # stdlib_native.cpp uses Winsock directly; these libraries belong to the DLL.
  target_link_libraries(lucy_runtime PRIVATE ws2_32 advapi32)
elseif(UNIX AND NOT APPLE)
  target_link_libraries(lucy_runtime PRIVATE ${CMAKE_DL_LIBS})
endif()

find_package(Threads REQUIRED)
target_link_libraries(lucy_runtime PRIVATE Threads::Threads)

# -----------------------------------------------------------------------------
# Optional SQLite support
# -----------------------------------------------------------------------------

if(LUCY_ENABLE_SQLITE)
  set(LUCY_SQLITE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sqlite")

  if(EXISTS "${LUCY_SQLITE_DIR}/sqlite3.c" AND EXISTS "${LUCY_SQLITE_DIR}/sqlite3.h")
    enable_language(C)
    add_library(lucy_sqlite STATIC "${LUCY_SQLITE_DIR}/sqlite3.c")
    set_target_properties(lucy_sqlite PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(lucy_sqlite PUBLIC "${LUCY_SQLITE_DIR}")
    find_package(Threads REQUIRED)
    target_link_libraries(lucy_sqlite PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
    target_link_libraries(lucy_runtime PRIVATE lucy_sqlite)
    message(STATUS "SQLite support ENABLED (vendored)")
  else()
    find_package(SQLite3 QUIET)
    if(NOT SQLite3_FOUND)
      message(FATAL_ERROR
        "SQLite support was requested, but SQLite was not found. "
        "Install the SQLite development package, provide third_party/sqlite/sqlite3.c "
        "and sqlite3.h, or configure with -DLUCY_ENABLE_SQLITE=OFF."
      )
    endif()
    target_link_libraries(lucy_runtime PRIVATE SQLite::SQLite3)
    message(STATUS "SQLite support ENABLED (system)")
  endif()

  target_compile_definitions(lucy_runtime PUBLIC LUCY_HAS_SQLITE=1)
else()
  message(STATUS "SQLite support DISABLED (LUCY_ENABLE_SQLITE=OFF)")
endif()

# -----------------------------------------------------------------------------
# Lucy executable
# -----------------------------------------------------------------------------

add_executable(lucy src/main.cpp)
target_link_libraries(lucy PRIVATE lucy_runtime Threads::Threads)
target_compile_definitions(lucy PRIVATE
  LUCY_VERSION_STRING="${PROJECT_VERSION}"
  LUCY_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

if(WIN32)
  target_compile_definitions(lucy PRIVATE
    NOMINMAX
    _WIN32_WINNT=0x0601
    WINVER=0x0601
  )
  target_link_libraries(lucy PRIVATE advapi32 user32)

  # Embed the application icon. Resolve windres' preprocessor through PATH on MinGW.
  if(MINGW)
    set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} --preprocessor=cpp")
  endif()
  enable_language(RC)
  target_sources(lucy PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/assets/lucy.rc")
  target_include_directories(lucy PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/assets")
else()
  if(APPLE)
    set_target_properties(lucy PROPERTIES
      INSTALL_RPATH "@loader_path/../${CMAKE_INSTALL_LIBDIR}"
    )
  elseif(UNIX)
    set_target_properties(lucy PROPERTIES
      INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
    )
  endif()
endif()

# -----------------------------------------------------------------------------
# Installation
# -----------------------------------------------------------------------------

if(WIN32)
  # Preserve the existing Windows layout: lucy.exe and runtime DLL at the prefix.
  install(TARGETS lucy lucy_runtime
    RUNTIME DESTINATION .
    LIBRARY DESTINATION .
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  )
  install(DIRECTORY stdlib/ DESTINATION stdlib)
  install(DIRECTORY docs/ DESTINATION docs)
  install(DIRECTORY editors/ DESTINATION editors)
  install(DIRECTORY assets/ DESTINATION assets)
else()
  install(TARGETS lucy lucy_runtime
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  )
  install(DIRECTORY stdlib/ DESTINATION "${CMAKE_INSTALL_DATADIR}/lucy/stdlib")
  install(DIRECTORY docs/ DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/lucy")
  install(DIRECTORY editors/ DESTINATION "${CMAKE_INSTALL_DATADIR}/lucy/editors")
  install(DIRECTORY assets/ DESTINATION "${CMAKE_INSTALL_DATADIR}/lucy/assets")
endif()

install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(DIRECTORY extensions/ DESTINATION extensions OPTIONAL)

if(UNIX AND NOT APPLE)
  install(FILES assets/lucy.desktop
    DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
  )
  install(FILES assets/lucy.png
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps"
    RENAME lucy.png
  )
endif()

# -----------------------------------------------------------------------------
# Tests
# -----------------------------------------------------------------------------

if(BUILD_TESTING)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    file(GLOB LUCY_TESTS CONFIGURE_DEPENDS
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.lucy"
    )

    foreach(test_file IN LISTS LUCY_TESTS)
      get_filename_component(test_name "${test_file}" NAME_WE)

      if(test_name MATCHES "sqlite" AND NOT LUCY_ENABLE_SQLITE)
        continue()
      endif()

      add_test(NAME "${test_name}" COMMAND $<TARGET_FILE:lucy> "${test_file}")

      if(test_name MATCHES "^(04_type_errors|06_type_error_struct_field|08_invalid_hex_suffix|09_invalid_hex_separator|10_invalid_hex_trailing_separator|11_invalid_binary_digit|12_invalid_binary_separator|13_invalid_binary_trailing_separator|14_invalid_decimal_separator|23_invalid_csv_quotes|24_invalid_json_surrogate|25_invalid_csv_delimiter|39_invalid_json_escape|50_invalid_array_sort|51_invalid_map_fetch|52_invalid_number_even|53_invalid_array_reduce_arity)$")
        set_tests_properties("${test_name}" PROPERTIES WILL_FAIL TRUE)
      endif()
    endforeach()
  endif()

  add_test(NAME lucyrc_resource_resolution
    COMMAND ${CMAKE_COMMAND}
      -DLUCY_EXECUTABLE=$<TARGET_FILE:lucy>
      -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
      -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/lucyrc-config-test
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_lucyrc.cmake
  )

  add_test(NAME user_and_project_tool_discovery
    COMMAND ${CMAKE_COMMAND}
      -DLUCY_EXECUTABLE=$<TARGET_FILE:lucy>
      -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/tool-discovery-test
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_tool_discovery.cmake
  )

  add_test(NAME project_local_package_resolution
    COMMAND $<TARGET_FILE:lucy>
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/project_packages/main.lucy"
  )

  add_executable(lucy_repl_completion_test tests/repl_completion_test.cpp)
  target_link_libraries(lucy_repl_completion_test PRIVATE lucy_runtime)
  add_test(NAME repl_completion COMMAND lucy_repl_completion_test)

  add_test(NAME repl_lucy_controller
    COMMAND ${CMAKE_COMMAND}
      -DLUCY_EXECUTABLE=$<TARGET_FILE:lucy>
      -DINPUT_FILE=${CMAKE_CURRENT_SOURCE_DIR}/tests/repl_lucy_controller.in
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_repl_lucy_controller.cmake
  )

  add_test(NAME name_error_suggestion
    COMMAND ${CMAKE_COMMAND}
      -DLUCY_EXECUTABLE=$<TARGET_FILE:lucy>
      -DSOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/tests/name_error_suggestion.lucy.txt
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_name_error_suggestion.cmake
  )

  add_test(NAME runtime_source_location
    COMMAND ${CMAKE_COMMAND}
      -DLUCY_EXECUTABLE=$<TARGET_FILE:lucy>
      -DSOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/tests/32_runtime_source_location.lucy.txt
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_runtime_source_location.cmake
  )

  add_test(NAME integer_overflow_literal_diagnostic
    COMMAND ${CMAKE_COMMAND}
      -DLUCY_EXECUTABLE=$<TARGET_FILE:lucy>
      -DSOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/tests/integer_overflow_literal.lucy.txt
      -DEXPECTED_PATTERN=integer\ literal\ out\ of\ range
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_diagnostic.cmake
  )

  add_test(NAME deep_parentheses_diagnostic
    COMMAND ${CMAKE_COMMAND}
      -DLUCY_EXECUTABLE=$<TARGET_FILE:lucy>
      -DSOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/tests/deep_parentheses.lucy.txt
      -DEXPECTED_PATTERN=expression\ nesting\ exceeds
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_diagnostic.cmake
  )

  add_test(NAME cli_project_commands
    COMMAND ${CMAKE_COMMAND}
      -DLUCY_EXECUTABLE=$<TARGET_FILE:lucy>
      -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
      -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cli-command-fixture
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_cli_commands.cmake
  )

  add_test(NAME runtime_error_call_sites
    COMMAND ${CMAKE_COMMAND}
      -DLUCY_EXECUTABLE=$<TARGET_FILE:lucy>
      -DSOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/tests/error_call_sites.lucy.txt
      -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_error_call_sites.cmake
  )

  add_executable(lucy_runtime_core_test tests/runtime_core_test.cpp)
  target_link_libraries(lucy_runtime_core_test PRIVATE lucy_runtime)
  target_include_directories(lucy_runtime_core_test PRIVATE src)
  add_test(NAME runtime_core_contracts COMMAND lucy_runtime_core_test)

  add_executable(lucy_stack_guard_test tests/stack_guard_test.cpp)
  target_include_directories(lucy_stack_guard_test PRIVATE include)
  if(WIN32)
    target_compile_definitions(lucy_stack_guard_test PRIVATE NOMINMAX)
  endif()
  add_test(NAME stack_guard_stack_bounds COMMAND lucy_stack_guard_test)

  # Apply the working directory / environment only when the corresponding
  # test was discovered. This avoids configure-time errors if a test is absent.
  if(TEST 63_round2_regressions)
    set_tests_properties(63_round2_regressions PROPERTIES
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )
  endif()

  if(TEST 32_runtime_hardening)
    set_tests_properties(32_runtime_hardening PROPERTIES
      ENVIRONMENT "LUCY_MAX_CALL_DEPTH=8"
    )
  endif()
endif()

# -----------------------------------------------------------------------------
# Compiler diagnostics and sanitizers
# -----------------------------------------------------------------------------

set(LUCY_WARNING_TARGETS lucy_terminal lucy_runtime lucy)
if(TARGET lucy_repl_completion_test)
  list(APPEND LUCY_WARNING_TARGETS lucy_repl_completion_test)
endif()
if(TARGET lucy_runtime_core_test)
  list(APPEND LUCY_WARNING_TARGETS lucy_runtime_core_test)
endif()
if(TARGET lucy_stack_guard_test)
  list(APPEND LUCY_WARNING_TARGETS lucy_stack_guard_test)
endif()

foreach(target IN LISTS LUCY_WARNING_TARGETS)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endforeach()

if(LUCY_ENABLE_SANITIZERS)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
    foreach(target IN LISTS LUCY_WARNING_TARGETS)
      target_compile_options(${target} PRIVATE
        -fsanitize=address,undefined
        -fno-omit-frame-pointer
      )
      target_link_options(${target} PRIVATE -fsanitize=address,undefined)
    endforeach()
  else()
    message(FATAL_ERROR "LUCY_ENABLE_SANITIZERS requires GCC or Clang")
  endif()
endif()
