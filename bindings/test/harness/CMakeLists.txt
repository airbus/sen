# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# The conformance harness: the run document, a producer and a consumer as Sen objects, and the checker, which the
# tests and the checker's program link.
add_sen_package(
  TARGET harness
  DESCRIPTION "The conformance harness of the bindings"
  STL_FILES stl/harness.stl
  SOURCES src/checker.h
          src/checker.cpp
          src/document.h
          src/document.cpp
          src/netn_values.h
          src/netn_values.cpp
          src/fleet.cpp
          src/watcher.cpp
  DEPS airfield
  NO_SCHEMA PUBLIC_SYMBOLS
)

add_sen_unit_test_suite(
  conformance_test
  checker_test.cpp
  conformance_test.cpp
  netn_values_test.cpp
  LINK_DEPS
  sen::core
  sen::kernel
  harness
  EXTRA_PROPERTIES
  TIMEOUT
  600
  RUN_SERIAL
  TRUE
)

# The kernel imports the two packages by path, so no search path is involved.
target_compile_definitions(
  conformance_test PRIVATE SEN_HARNESS_AIRFIELD="$<TARGET_FILE_DIR:airfield>/airfield"
                           SEN_HARNESS_LIB="$<TARGET_FILE_DIR:harness>/harness"
)

# The checker as a program, for the C# tests.
add_executable(harness_checker checker_main.cpp)
target_link_libraries(harness_checker PRIVATE sen::core harness)

set_target_properties(harness conformance_test harness_checker PROPERTIES FOLDER "test")
