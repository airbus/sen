# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

add_sen_package(
  TARGET open_calls
  VERSION "0.0.1"
  DESCRIPTION "An object whose method is answered later, and one that calls it"
  SOURCES src/open_calls.cpp
  STL_FILES stl/open_calls.stl
  CODEGEN_SETTINGS src/codegen_settings.json
  PRIVATE_DEPS spdlog::spdlog
  NO_SCHEMA
)

set_target_properties(open_calls PROPERTIES FOLDER "test")

find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_sen_integration_test(
  kernel_open_calls_test
  DESCRIPTION
  "Ends the open calls to an object of another process when the object or the process goes."
  COMMAND
  ${Python3_EXECUTABLE}
  ${CMAKE_CURRENT_SOURCE_DIR}/../runner.py
  ${CMAKE_CURRENT_SOURCE_DIR}/config/office_1.yaml
  ${CMAKE_CURRENT_SOURCE_DIR}/config/office_2.yaml
  ${CMAKE_CURRENT_SOURCE_DIR}/config/caller.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_COMPONENTS ether REQ_DEPS open_calls
)

set_tests_properties(kernel_open_calls_test PROPERTIES RUN_SERIAL TRUE)
