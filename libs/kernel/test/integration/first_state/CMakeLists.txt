# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

add_sen_package(
  TARGET first_state
  STL_FILES stl/first_state.stl
  SOURCES src/first_state.cpp
  NO_SCHEMA
)
set_target_properties(first_state PROPERTIES FOLDER "test")

find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_sen_integration_test(
  kernel_first_state_test
  DESCRIPTION
  "Brings a value to another program that was changed in the cycle that published its object."
  COMMAND
  ${Python3_EXECUTABLE}
  ${CMAKE_CURRENT_SOURCE_DIR}/first_state_tester.py
  ${CMAKE_CURRENT_SOURCE_DIR}/config/writer.yaml
  ${CMAKE_CURRENT_SOURCE_DIR}/config/reader.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_COMPONENTS ether REQ_DEPS first_state
)
set_tests_properties(kernel_first_state_test PROPERTIES RUN_SERIAL TRUE)
