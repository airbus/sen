# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

add_sen_package(
  TARGET py_test_package
  SOURCES src_cpp/test_object.cpp
  STL_FILES stl/py_test_package.stl
  NO_SCHEMA
)

add_sen_package(
  TARGET py_open_query
  STL_FILES stl/py_open_query.stl
  NO_SCHEMA
)

add_sen_integration_test(
  py_convert_types_test
  DESCRIPTION
  "Converts values between Python and Sen types in both directions."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/convert_types.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run
)

add_sen_integration_test(
  py_modify_objects_test
  DESCRIPTION
  "Modifies a published object from Python."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/modify_objects.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run
)

add_sen_integration_test(
  py_open_query_test
  DESCRIPTION
  "Opens a query from Python."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/open_query.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run
)

add_sen_integration_test(
  py_wait_until_test
  DESCRIPTION
  "Waits from Python until a condition on an object holds."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/wait_until.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run
)

add_sen_integration_test(
  py_object_errors_test
  DESCRIPTION
  "Refuses an unknown member, an unwritable property, a callback registration with the wrong number of arguments, and a method given too few arguments."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/object_errors.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run
)

add_sen_integration_test(
  py_test_event_test
  DESCRIPTION
  "Sends and receives an event from Python."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/event.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run
)

add_sen_integration_test(
  py_stop_raises_test
  DESCRIPTION
  "Reports an exception raised by a module's stop() and exits normally, rather than crashing."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/stop_raises.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run
)

add_sen_integration_test(
  py_missing_module_test
  DESCRIPTION
  "Reports an error when the configured Python module cannot be imported and exits cleanly without crashing."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/missing_module.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_test_package
)

add_sen_integration_test(
  py_run_raises_test
  DESCRIPTION
  "Reports an exception raised by a module's run() and exits cleanly without crashing."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/run_raises.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_test_package
)

set_tests_properties(py_missing_module_test PROPERTIES WILL_FAIL TRUE)
set_tests_properties(py_run_raises_test PROPERTIES WILL_FAIL TRUE)

append_test_env_modification(
  py_modify_objects_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(
  py_convert_types_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(py_open_query_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(py_wait_until_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(py_test_event_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(
  py_object_errors_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(py_stop_raises_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(py_run_raises_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")
