# === test.cmake =======================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# Meta test initialization code

# By default, we run tests in random order to prevent the introduction of implicit test dependencies.
option(SEN_CTEST_RANDOMIZE_TESTS "Randomize test execution" On)

if(NOT SEN_BUILD_TESTS)
  set(BUILD_TESTING OFF) # Signal to ctest that no tests should be build
endif()

# Not on a sanitizer build: those lanes exist to report what is wrong, and
# stopping early hides it.
set(CMAKE_COMMON_CTEST_ARGUMENTS)
if(SEN_USE_SANITIZER STREQUAL None)
  list(APPEND CMAKE_COMMON_CTEST_ARGUMENTS "--stop-on-failure")
endif()

# Sanitizer builds are slower per test.
set(SEN_CTEST_TIMEOUT 20)
if(SEN_USE_SANITIZER
   AND NOT
       SEN_USE_SANITIZER
       STREQUAL
       None
)
  set(SEN_CTEST_TIMEOUT 60)
endif()

list(
  APPEND
  CMAKE_COMMON_CTEST_ARGUMENTS
  "--output-on-failure"
  "--timeout"
  "${SEN_CTEST_TIMEOUT}"
)
if(${SEN_CTEST_RANDOMIZE_TESTS})
  list(APPEND CMAKE_COMMON_CTEST_ARGUMENTS "--schedule-random")
endif()

# One per processor. A runner reports 4 available with 15.6 GiB [run 37926016582], and 4 rather
# than 0 because 0 needs cmake 3.31 or newer and older ones read it as serial, which would leave
# the suite running one at a time while reading as changed.
#
# What this costs is the per-test budget. The --timeout above was sized when each test had the
# machine to itself, and the slowest single test measures 19.52 seconds against it -- half a
# second of headroom before contention turns the tail into timeouts. The suites that already
# needed longer carry a TIMEOUT of their own, as jsonrpc and mcp_gateway do, and the ones that
# cannot share a machine carry RUN_SERIAL or a RESOURCE_LOCK; together those are 61.6 seconds of
# the 785 the suite spends, so they bound the floor rather than set it.
#
# The tail is what a run at this count has to confirm before any of it merges: which tests breach
# 20 seconds with three others beside them, and by how much. That measurement belongs on a runner
# and cannot be taken on an arm64 developer machine, where the CI image runs emulated.
set(SEN_CTEST_JOBS
    4
    CACHE STRING "Tests to run at once. 0 means every processor and needs cmake 3.31."
)
set(CTEST_PARALLEL_ARGS "--parallel" ${SEN_CTEST_JOBS})

# Where the container-based suites mount the repository. run.py reads it from
# the environment and both sides default to the same path, so the mount point
# is written down once.
set(SEN_INTEGRATION_TEST_MOUNT
    "/home/builder/sen"
    CACHE STRING "Path the container-based integration tests mount the repository at"
)

# An empty main selection is a mistake, not a pass: without --no-tests=error a
# dropped suite or a filter typo leaves ctest reporting success over zero tests.
set(CMAKE_CTEST_ARGUMENTS
    ${CTEST_PARALLEL_ARGS}
    "--output-junit"
    "ctestParallelReport.xml"
    "--no-tests=error"
    ${CMAKE_COMMON_CTEST_ARGUMENTS}
)

# The flaky pass may legitimately select nothing: a build configuration is
# allowed to carry no flaky tests at all.
set(CMAKE_FLAKY_CTEST_ARGUMENTS
    "--repeat"
    "until-pass:5"
    "--output-junit"
    "ctestFlakyReport.xml"
    "--no-tests=ignore"
    ${CMAKE_COMMON_CTEST_ARGUMENTS}
)

# Appended to every sanitizer's options below, so findings can be collected.
set(SEN_SANITIZER_LOG_OPTION "")
if(SEN_SANITIZER_LOG_DIR)
  file(MAKE_DIRECTORY "${SEN_SANITIZER_LOG_DIR}")
  set(SEN_SANITIZER_LOG_OPTION ":log_path=${SEN_SANITIZER_LOG_DIR}/report")
endif()

# Compiled into each test binary rather than passed as a test property; see
# sanitizer_default_options.cpp for why, and why it cannot come from a library.
add_library(sen_sanitizer_options INTERFACE)
target_sources(sen_sanitizer_options INTERFACE ${CMAKE_CURRENT_LIST_DIR}/sanitizer_default_options.cpp)

if(ASAN_SUPPRESSION_FILE)
  target_compile_definitions(
    sen_sanitizer_options
    INTERFACE
      SEN_ASAN_DEFAULT_OPTIONS="suppressions=${ASAN_SUPPRESSION_FILE}:fast_unwind_on_malloc=0:malloc_context_size=100${SEN_SANITIZER_LOG_OPTION}"
  )
endif()

if(LSAN_SUPPRESSION_FILE)
  target_compile_definitions(
    sen_sanitizer_options
    INTERFACE
      SEN_LSAN_DEFAULT_OPTIONS="suppressions=${LSAN_SUPPRESSION_FILE}:report_objects=1${SEN_SANITIZER_LOG_OPTION}"
  )
endif()

# Without print_stacktrace a finding is one line, often naming only a dependency. No
# suppressions= here: what UBSan ignores is decided at compile time, see sanitizers.cmake.
if(UBSAN_IGNORELIST_FILE)
  target_compile_definitions(
    sen_sanitizer_options INTERFACE SEN_UBSAN_DEFAULT_OPTIONS="print_stacktrace=1${SEN_SANITIZER_LOG_OPTION}"
  )
endif()

if(TSAN_SUPPRESSION_FILE)
  target_compile_definitions(
    sen_sanitizer_options
    INTERFACE SEN_TSAN_DEFAULT_OPTIONS="suppressions=${TSAN_SUPPRESSION_FILE}${SEN_SANITIZER_LOG_OPTION}"
  )
endif()

# Where a runner that is not ctest writes its own JUnit report. ctest registers such a suite as one
# test, so without this the whole suite is a single pass or fail; merging these in gives the report
# an entry per case.
set(SEN_TEST_REPORT_DIR "${CMAKE_BINARY_DIR}/test-reports")
file(MAKE_DIRECTORY "${SEN_TEST_REPORT_DIR}")

# A test registered here has no source file of its own to carry a description the way a test macro
# does, so the helpers below take one and it is collected while the build configures. Truncated on
# each configure, so a test that is no longer registered does not leave its line behind.
set(SEN_TEST_DESCRIPTIONS_FILE "${CMAKE_BINARY_DIR}/test-descriptions.tsv")
file(WRITE "${SEN_TEST_DESCRIPTIONS_FILE}" "")

# record_test_description(<test_name> <description>)
#
# One tab-separated line per test. A tab or a newline in the text would split the record, so both
# become spaces.
function(record_test_description test_name description)
  if(NOT description)
    return()
  endif()
  string(
    REPLACE "\t"
            " "
            description
            "${description}"
  )
  string(
    REPLACE "\n"
            " "
            description
            "${description}"
  )
  file(APPEND "${SEN_TEST_DESCRIPTIONS_FILE}" "${test_name}\t${description}\n")
endfunction()

enable_testing()

find_package(GTest QUIET)
option(INSTALL_GTEST "" OFF)
include(GoogleTest)

add_custom_target(run_tests)
add_custom_command(
  POST_BUILD TARGET run_tests
  COMMAND ${CMAKE_CTEST_COMMAND} ${CMAKE_CTEST_ARGUMENTS} -LE "flaky"
  VERBATIM
  COMMAND ${CMAKE_CTEST_COMMAND} ${CMAKE_FLAKY_CTEST_ARGUMENTS} -L "flaky"
  VERBATIM
  COMMAND junitparser merge "ctestParallelReport.xml" "ctestFlakyReport.xml" "ctestReport.xml"
  USES_TERMINAL
)

add_custom_target(run_unit_tests)
add_custom_command(
  POST_BUILD TARGET run_unit_tests
  COMMAND ${CMAKE_CTEST_COMMAND} ${CMAKE_CTEST_ARGUMENTS} -L "unit" -LE "flaky"
  VERBATIM
  COMMAND ${CMAKE_CTEST_COMMAND} ${CMAKE_FLAKY_CTEST_ARGUMENTS} -L "unit" -L "flaky"
  VERBATIM USES_TERMINAL
)

add_custom_target(run_integration_tests)
add_custom_command(
  POST_BUILD TARGET run_integration_tests
  COMMAND ${CMAKE_CTEST_COMMAND} ${CMAKE_CTEST_ARGUMENTS} -L "integration" -LE "flaky"
  VERBATIM USES_TERMINAL
)

add_custom_target(run_smoke_tests)
add_custom_command(
  POST_BUILD TARGET run_smoke_tests
  COMMAND ${CMAKE_CTEST_COMMAND} ${CMAKE_CTEST_ARGUMENTS} -L "smoke" -LE "flaky"
  VERBATIM USES_TERMINAL
)

add_custom_target(run_flaky_tests)
add_custom_command(
  POST_BUILD TARGET run_flaky_tests
  COMMAND ${CMAKE_CTEST_COMMAND} ${CMAKE_FLAKY_CTEST_ARGUMENTS} -L "flaky"
  VERBATIM USES_TERMINAL
)

# Each unit test binary run whole, in shuffled orders, which no other target here does: every test has
# its own ctest entry and its own process, so a test that passes only because another ran first cannot
# fail anything and is never reported. Not part of run_tests: an order-dependent test should be found
# deliberately rather than turn an unrelated build red.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_custom_target(run_shuffled_tests)
  add_custom_command(
    POST_BUILD TARGET run_shuffled_tests
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/run_shuffled_tests.py --build-dir
            ${PROJECT_BINARY_DIR}
    VERBATIM USES_TERMINAL
  )
endif()

# add_sen_unit_test_suite(
#   ... test_args ...
#   [LINK_DEPS <deps>]
#   [EXTRA_PROPERTIES <prop1> <val1> [<prop2> <val2> ...]]
# )
#
# EXTRA_PROPERTIES are forwarded to gtest_discover_tests' PROPERTIES list,
# applied to every discovered test in this suite. Use it for ctest properties
# like RESOURCE_LOCK, RUN_SERIAL, TIMEOUT.
function(add_sen_unit_test_suite test_name)
  set(_options FLAKY)
  set(_one_value_args)
  set(_multi_value_args LINK_DEPS EXTRA_PROPERTIES)

  cmake_parse_arguments(
    _arg
    "${_options}"
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )

  if(NOT TARGET GTest::gmock_main)
    message(FATAL_ERROR "add_sen_unit_test_suite() requires package GTest and it is not found.")
  endif()

  add_executable(${test_name} ${_arg_UNPARSED_ARGUMENTS})
  sen_configure_target(${test_name})

  # Disable warnings that conflict with intentional test logic or compiler limitations:
  # -Wno-self-move: Tests deliberately verify that self-move and self-assignment are safe.
  # -Wno-restrict: Suppresses latest GCC false positives caused by -O3 optimization
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(${test_name} PRIVATE -Wno-variadic-macro-arguments-omitted -Wno-self-move)
  elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(${test_name} PRIVATE -Wno-self-move -Wno-restrict)
  endif()

  # Tests must see the same char signedness as the code under test: the
  # production flags force -fsigned-char (sen_misc_utils.cmake). A test built
  # with the platform default poisons shared inline definitions on platforms
  # where char is unsigned by default (arm): in Debug nothing is inlined, one
  # copy is picked for the whole process, and values like
  # numeric_limits<char>::max() become wrong in the other translation units.
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(${test_name} PRIVATE -fsigned-char)
  endif()

  target_link_libraries(${test_name} PRIVATE GTest::gmock_main ${_arg_LINK_DEPS})

  if(TARGET sen_coverage_flags)
    target_link_libraries(${test_name} PRIVATE sen_coverage_flags)
  endif()

  target_link_libraries(${test_name} PRIVATE sen_sanitizer_options)

  set(labels "unit")
  if(${_arg_FLAKY})
    list(APPEND labels "flaky")
  endif()

  set(environment "")
  if(LSAN_SUPPRESSION_FILE)
    list(APPEND environment "LSAN_OPTIONS=suppressions=${LSAN_SUPPRESSION_FILE}${SEN_SANITIZER_LOG_OPTION}")
  endif()

  if(ASAN_SUPPRESSION_FILE)
    list(APPEND environment "ASAN_OPTIONS=suppressions=${ASAN_SUPPRESSION_FILE}${SEN_SANITIZER_LOG_OPTION}")
  endif()

  if(TSAN_SUPPRESSION_FILE)
    list(APPEND environment "TSAN_OPTIONS=suppressions=${TSAN_SUPPRESSION_FILE}${SEN_SANITIZER_LOG_OPTION}")
  endif()

  # gtest_discover_tests pairs PROPERTIES as key/value, so a value expanding to anything but
  # one item shifts everything after it. Hence the guard on empty, and the escaped semicolons
  # so a list arrives as one argument; `labels` is a list once a suite is FLAKY. CMake 3.31
  # to 4.3 splits the list once more inside, so there it needs a second escape. Before 3.31 only the
  # first item of a list arrives, with either form.
  set(_semicolon "\\;")
  if(CMAKE_VERSION VERSION_LESS 4.4)
    set(_semicolon "\\\\;")
  endif()
  string(
    REPLACE ";"
            "${_semicolon}"
            _labels
            "${labels}"
  )
  set(_test_props LABELS "${_labels}")
  if(environment)
    string(
      REPLACE ";"
              "${_semicolon}"
              _environment
              "${environment}"
    )
    list(
      APPEND
      _test_props
      ENVIRONMENT
      "${_environment}"
    )
  endif()
  if(_arg_EXTRA_PROPERTIES)
    list(APPEND _test_props ${_arg_EXTRA_PROPERTIES})
  endif()

  # Windows has no rpath. A package imported by name reaches LoadLibrary, which
  # searches the executable's directory and PATH; packages are built to bin/.
  if(WIN32)
    list(
      APPEND
      _test_props
      ENVIRONMENT_MODIFICATION
      # Components are opened by name rather than linked, so TARGET_RUNTIME_DLLS does not cover
      # them; this is what finds them.
      "PATH=path_list_append:$<TARGET_FILE_DIR:sen::cli_sen>"
    )
  endif()

  # Windows looks for DLLs beside the executable, not by rpath: without these the
  # binary cannot start, which gtest_discover_tests reports as 0xc0000135 while
  # enumerating. The IF makes it a no-op when a target links nothing shared.
  #
  # Driven by the DLLs rather than by POST_BUILD, which runs only when the test program
  # itself relinks. MSVC does not relink a program for a rebuilt DLL whose exports are
  # unchanged, so the copy beside the program stayed old and shadowed the rebuilt one in
  # bin, Windows searching the program's own directory first. Measured on the Windows box:
  # a test of a deliberately broken template passed, and one build left 21 stale copies.
  if(WIN32)
    set(_dll_stamp ${CMAKE_CURRENT_BINARY_DIR}/${test_name}_runtime_dlls.stamp)
    add_custom_command(
      OUTPUT ${_dll_stamp}
      COMMAND ${CMAKE_COMMAND} -E $<IF:$<BOOL:$<TARGET_RUNTIME_DLLS:${test_name}>>,copy_if_different,true>
              $<TARGET_RUNTIME_DLLS:${test_name}> $<TARGET_FILE_DIR:${test_name}>
      COMMAND ${CMAKE_COMMAND} -E touch ${_dll_stamp}
      DEPENDS $<TARGET_RUNTIME_DLLS:${test_name}>
      COMMAND_EXPAND_LISTS VERBATIM
      COMMENT "Refreshing the runtime DLLs beside ${test_name}"
    )
    add_custom_target(${test_name}_runtime_dlls DEPENDS ${_dll_stamp})
    add_dependencies(${test_name} ${test_name}_runtime_dlls)
  endif()

  # spdlog needs the same and the expression above cannot see it: conan's target carries a library
  # path rather than an imported dll with a location. Only when it differs: some test binaries sit
  # in the directory tps/spdlog.cmake copies into, and a copy here keeps conan's read-only bit.
  if(WIN32 AND SEN_SPDLOG_RUNTIME)
    add_custom_command(
      TARGET ${test_name}
      POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SEN_SPDLOG_RUNTIME} $<TARGET_FILE_DIR:${test_name}>
    )
  endif()

  # NO_PRETTY_VALUES drops gtest's "# GetParam() = ..." from the registered name. Without it a
  # parameter gtest cannot print reaches ctest as a hex dump of the object: 200 names carried one,
  # the longest 613 characters, and the bytes change between builds. The suites that want a readable
  # parameter give it a name generator, which this leaves alone.
  gtest_discover_tests(
    ${test_name}
    DISCOVERY_MODE
    PRE_TEST
    NO_PRETTY_VALUES
    PROPERTIES ${_test_props}
  )

  add_dependencies(run_unit_tests ${test_name})
  add_dependencies(run_tests ${test_name})

  sen_enable_static_analysis(${test_name})
endfunction()

# add_sen_integration_test(
#   ... test_args ...
#   [REQ_COMPONENTS <req_comp>]
#   [REQ_DEPS <deps>]
# )
function(add_sen_integration_test test_name)
  set(_options FLAKY USE_TESTCONTAINERS)
  set(_one_value_args DESCRIPTION)
  set(_multi_value_args REQ_COMPONENTS REQ_DEPS)

  cmake_parse_arguments(
    _arg
    "${_options}"
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )

  add_test(NAME ${test_name} ${_arg_UNPARSED_ARGUMENTS})
  record_test_description(${test_name} "${_arg_DESCRIPTION}")

  set(labels "integration")
  if(${_arg_FLAKY})
    list(APPEND labels "flaky")
  endif()
  set_tests_properties(${test_name} PROPERTIES LABELS "${labels}")

  # disable log buffering in integration tests that use python
  append_test_env_modification(${test_name} "PYTHONUNBUFFERED=set:1")

  set(_lsan_suppressions ${LSAN_SUPPRESSION_FILE})
  set(_asan_suppressions ${ASAN_SUPPRESSION_FILE})
  set(_tsan_suppressions ${TSAN_SUPPRESSION_FILE})
  set(_sanitizer_log_option ${SEN_SANITIZER_LOG_OPTION})
  set(_symbolizer_option "")

  # the USE_TESTCONTAINERS argument indicates that the integration test will use python testcontainers
  if(${_arg_USE_TESTCONTAINERS})
    # Hand the runtime image and the mount point to the python test driver
    # (see run.py). The sanitizer options are read inside the container, so
    # the suppression files are named by their path there, not on the host.
    append_test_env_modification(
      ${test_name} "SEN_INTEGRATION_TEST_IMAGE=set:${SEN_INTEGRATION_TEST_IMAGE}"
      "SEN_INTEGRATION_TEST_MOUNT=set:${SEN_INTEGRATION_TEST_MOUNT}"
    )
    set(_lsan_suppressions ${SEN_INTEGRATION_TEST_MOUNT}/cmake/util/lsan_ignorelist.txt)
    set(_asan_suppressions ${SEN_INTEGRATION_TEST_MOUNT}/cmake/util/asan_ignorelist.txt)
    set(_tsan_suppressions ${SEN_INTEGRATION_TEST_MOUNT}/cmake/util/tsan_ignorelist.txt)

    # The runtime image carries addr2line, not the llvm-symbolizer the sanitizers look for
    # by name on PATH. Without a symbolizer they print every frame as <null> and refuse to
    # fall back, and since suppressions match on function names, none of them can bite.
    set(_symbolizer_option ":external_symbolizer_path=/usr/bin/addr2line")

    # And where a finding is written, for the same reason. Left on the host's path the
    # sanitizer creates it inside the container and the container is deleted with it, and a
    # log path silences stderr, so nothing survives. run.py mounts the repository read-write
    # here, so a path under the mount comes back out. Per test; run.py adds the container.
    if(SEN_SANITIZER_LOG_DIR)
      file(
        RELATIVE_PATH
        _log_dir_from_root
        ${PROJECT_SOURCE_DIR}
        ${SEN_SANITIZER_LOG_DIR}
      )
      # Per test, because every container's process is pid 1 and the runtime names its
      # file report.<pid>: without this the whole container suite lands on report.1 and
      # truncates itself. run.py adds a directory per container, which is the other half
      # -- a test that starts two of them collides with itself otherwise.
      set(_sanitizer_log_option
          ":log_path=${SEN_INTEGRATION_TEST_MOUNT}/${_log_dir_from_root}/${test_name}/report"
      )
    endif()
  endif()

  if(LSAN_SUPPRESSION_FILE)
    append_test_env_modification(
      ${test_name}
      "LSAN_OPTIONS=set:suppressions=${_lsan_suppressions}:report_objects=1${_symbolizer_option}${_sanitizer_log_option}"
    )
  endif()

  if(ASAN_SUPPRESSION_FILE)
    append_test_env_modification(
      ${test_name}
      "ASAN_OPTIONS=set:suppressions=${_asan_suppressions}:fast_unwind_on_malloc=0:malloc_context_size=100${_symbolizer_option}${_sanitizer_log_option}"
    )
  endif()

  if(UBSAN_IGNORELIST_FILE)
    append_test_env_modification(${test_name} "UBSAN_OPTIONS=set:print_stacktrace=1${_symbolizer_option}")
  endif()

  if(TSAN_SUPPRESSION_FILE)
    append_test_env_modification(
      ${test_name}
      "TSAN_OPTIONS=set:suppressions=${_tsan_suppressions}${_symbolizer_option}${_sanitizer_log_option}"
    )
  endif()

  add_dependencies(run_integration_tests ${_arg_REQ_COMPONENTS} ${_arg_REQ_DEPS})
  add_dependencies(run_tests ${_arg_REQ_COMPONENTS} ${_arg_REQ_DEPS})
endfunction()

# add_sen_run_smoke_test(
#   <name>
#   CONFIG_FILE <file>
#   [WORKING_DIRECTORY <target>]
#   [NO_START_STOP]
#   [WILL_FAIL]
# )
function(add_sen_run_smoke_test test_name)
  set(_options NO_START_STOP WILL_FAIL FLAKY)
  set(_one_value_args WORKING_DIRECTORY CONFIG_FILE DESCRIPTION)
  set(_multi_value_args)

  cmake_parse_arguments(
    _arg
    "${_options}"
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )

  if(NOT _arg_CONFIG_FILE)
    message(FATAL_ERROR "add_sen_run_smoke_test: no CONFIG_FILE set")
  endif()

  if(_arg_WORKING_DIRECTORY)
    set(_working_dir ${_arg_WORKING_DIRECTORY})
  elseif(DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(_working_dir ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
  else()
    # Only a multi-config generator writes binaries under a per-configuration directory.
    # Keyed on the generator's name, every single-config build that is not Ninja was sent
    # to one that does not exist, and ctest will not start a test there.
    get_property(_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(_multi_config)
      set(_working_dir ${PROJECT_BINARY_DIR}/bin/$<CONFIG>)
    else()
      set(_working_dir ${PROJECT_BINARY_DIR}/bin)
    endif()
  endif()

  get_filename_component(_abs_config ${_arg_CONFIG_FILE} ABSOLUTE)

  if(_arg_NO_START_STOP)
    set(_start_stop_flag)
  else()
    set(_start_stop_flag --start-stop)
  endif()

  # ctest calls a process killed by a signal a failure whatever WILL_FAIL says, and Sen ends an
  # unhandled exception by aborting. So a run expected to fail goes through a shell, which waits
  # for it and reports the signal as an ordinary exit code. Without `exec`: the shell must outlive
  # the run.
  if(_arg_WILL_FAIL AND NOT WIN32)
    add_test(
      NAME ${test_name}
      COMMAND sh -c "\"$<TARGET_FILE:sen::cli_sen>\" run \"${_abs_config}\" ${_start_stop_flag}"
      WORKING_DIRECTORY ${_working_dir} COMMAND_EXPAND_LISTS
    )
  else()
    add_test(
      NAME ${test_name}
      COMMAND sen::cli_sen run ${_abs_config} ${_start_stop_flag}
      WORKING_DIRECTORY ${_working_dir} COMMAND_EXPAND_LISTS
    )
  endif()
  record_test_description(${test_name} "${_arg_DESCRIPTION}")

  set(labels "smoke")
  if(${_arg_FLAKY})
    list(APPEND labels "flaky")
  endif()
  set_tests_properties(${test_name} PROPERTIES LABELS "${labels}")

  if(_arg_WILL_FAIL)
    set_tests_properties(${test_name} PROPERTIES WILL_FAIL TRUE)
  endif()

  if(NOT WIN32)
    # Shared objects are in the library directory, not the working directory. Named through a
    # target so the path follows the build layout, including a multi-config generator's
    # per-configuration subdirectory.
    set_tests_properties(
      ${test_name} PROPERTIES ENVIRONMENT "LD_LIBRARY_PATH=$<TARGET_FILE_DIR:sen::core>:${_working_dir}"
    )
    append_test_env_modification(
      ${test_name} "PATH=path_list_append:$<TARGET_FILE_DIR:sen::cli_sen>"
      "LD_LIBRARY_PATH=path_list_append:$<TARGET_FILE_DIR:sen::cli_sen>"
    )
  endif()

  if(LSAN_SUPPRESSION_FILE)
    append_test_env_modification(
      ${test_name} "LSAN_OPTIONS=set:suppressions=${LSAN_SUPPRESSION_FILE}${SEN_SANITIZER_LOG_OPTION}"
    )
  endif()

  if(ASAN_SUPPRESSION_FILE)
    append_test_env_modification(
      ${test_name} "ASAN_OPTIONS=set:suppressions=${ASAN_SUPPRESSION_FILE}${SEN_SANITIZER_LOG_OPTION}"
    )
  endif()

  if(TSAN_SUPPRESSION_FILE)
    append_test_env_modification(
      ${test_name} "TSAN_OPTIONS=set:suppressions=${TSAN_SUPPRESSION_FILE}${SEN_SANITIZER_LOG_OPTION}"
    )
  endif()

endfunction()

# add_sanitizer_options(<test_name>)
#
# Tells a test where its suppressions are and where to write a finding. Without it a
# test is instrumented and reports to nobody, which reads exactly like a clean run.
# The integration and run-smoke suites pass extra flags and still carry their own copies.
function(add_sanitizer_options test_name)
  if(LSAN_SUPPRESSION_FILE)
    append_test_env_modification(
      ${test_name} "LSAN_OPTIONS=set:suppressions=${LSAN_SUPPRESSION_FILE}${SEN_SANITIZER_LOG_OPTION}"
    )
  endif()

  if(ASAN_SUPPRESSION_FILE)
    append_test_env_modification(
      ${test_name} "ASAN_OPTIONS=set:suppressions=${ASAN_SUPPRESSION_FILE}${SEN_SANITIZER_LOG_OPTION}"
    )
  endif()

  if(UBSAN_IGNORELIST_FILE)
    append_test_env_modification(${test_name} "UBSAN_OPTIONS=set:print_stacktrace=1")
  endif()

  if(TSAN_SUPPRESSION_FILE)
    append_test_env_modification(
      ${test_name} "TSAN_OPTIONS=set:suppressions=${TSAN_SUPPRESSION_FILE}${SEN_SANITIZER_LOG_OPTION}"
    )
  endif()
endfunction()

# add_sen_smoke_test(
#   <name>
#   COMMAND <cmd>
#   [WORKING_DIRECTORY <target>]
#   [REQ_DEPS <deps>]
# )
function(add_sen_smoke_test test_name)
  set(_options FLAKY)
  set(_one_value_args WORKING_DIRECTORY DESCRIPTION)
  set(_multi_value_args COMMAND REQ_DEPS)

  cmake_parse_arguments(
    _arg
    "${_options}"
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )

  add_test(
    NAME ${test_name}
    COMMAND ${_arg_COMMAND}
    WORKING_DIRECTORY ${_arg_WORKING_DIRECTORY}
  )
  record_test_description(${test_name} "${_arg_DESCRIPTION}")

  set(labels "smoke")
  if(${_arg_FLAKY})
    list(APPEND labels "flaky")
  endif()
  set_tests_properties(${test_name} PROPERTIES LABELS "${labels}")

  add_sanitizer_options(${test_name})

  add_dependencies(run_smoke_tests ${_arg_REQ_DEPS})
  add_dependencies(run_tests ${_arg_REQ_DEPS})
endfunction()

# add_sen_cli_gen_smoke_test(
#   <name>
#   COMMAND <cmd>
#   [WORKING_DIRECTORY <target>]
#   [REQ_DEPS <deps>]
# )
function(add_sen_cli_gen_smoke_test test_name)
  set(_options)
  set(_one_value_args)
  set(_multi_value_args REQ_DEPS)

  cmake_parse_arguments(
    _arg
    "${_options}"
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )

  add_sen_smoke_test(
    ${test_name}
    ${_arg_UNPARSED_ARGUMENTS}
    REQ_DEPS
    cli_gen
    ${_arg_REQ_DEPS}
  )
endfunction()

# append_test_env_modification(
#   <test_target_name>
#   [list of modifications]
# )
function(append_test_env_modification test_target_name)
  set(new_modifications ${ARGN})

  if(NOT new_modifications)
    message(
      AUTHOR_WARNING
        "append_test_env_modification called for '${test_target_name}' but no modifications were provided!"
    )
    return()
  endif()

  get_test_property(${test_target_name} ENVIRONMENT_MODIFICATION current_modifications)

  if(current_modifications STREQUAL "NOTFOUND")
    set(current_modifications "")
  endif()

  list(APPEND current_modifications ${new_modifications})

  set_tests_properties(${test_target_name} PROPERTIES ENVIRONMENT_MODIFICATION "${current_modifications}")
endfunction()
