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

# Makes glibc write over the memory it takes back, so that a test that reads freed memory fails every time
set(_overwrite_freed_memory "glibc.malloc.tcache_count=0:glibc.malloc.perturb=165")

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
  py_removed_object_test
  DESCRIPTION
  "Tells a script which object left its query."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/removed_object.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_open_query
)

add_sen_integration_test(
  py_kept_object_test
  DESCRIPTION
  "Checks that objects taken out of a query stay the same objects while others leave the query."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/kept_object.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_open_query
)

add_sen_integration_test(
  py_kept_function_test
  DESCRIPTION
  "Uses a function of an object after the object has left its query."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/kept_function.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_test_package
)

add_sen_integration_test(
  py_dropped_query_test
  DESCRIPTION
  "Lets go of a query, opens another one and replaces a function inside the functions that a query calls."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/dropped_query.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_open_query
)

add_sen_integration_test(
  py_kept_query_test
  DESCRIPTION
  "Gets the new values of an object taken out of a query that the script no longer holds."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/kept_query.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_test_package
)

add_sen_integration_test(
  py_ended_script_test
  DESCRIPTION
  "Lets go of every function that a script gave away, so that its variables end with the script."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/ended_script.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_test_package
)

add_sen_integration_test(
  py_equal_objects_test
  DESCRIPTION
  "Finds an object that a script kept again with another Python object for the same Sen object."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/equal_objects.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_open_query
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
  py_late_answer_test
  DESCRIPTION
  "Ignores the answer to a synchronous call from Python that already timed out."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/late_answer.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_test_package
)

add_sen_integration_test(
  py_wait_at_stop_test
  DESCRIPTION
  "Stops the kernel while a script waits without a limit, and lets the script wait in its stop()."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/wait_at_stop.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run
)

add_sen_integration_test(
  py_wait_pace_test
  DESCRIPTION
  "Pauses between the checks of a wait from Python, at most a thousand checks a second."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/wait_pace.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run
)

add_sen_integration_test(
  py_sync_call_pace_test
  DESCRIPTION
  "Returns from a synchronous call from Python well within a cycle at the default rate."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/sync_call_pace.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_test_package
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
  py_callback_error_test
  DESCRIPTION
  "Goes on after an error in a function that is called for a change, for an event and for an answer."
  COMMAND
  ./cli_run
  ${CMAKE_CURRENT_SOURCE_DIR}/config/callback_error.yaml
  WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
  REQ_DEPS cli_run py_test_package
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

# asks the C library of Linux for the buffer
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_sen_integration_test(
    py_output_buffer_test
    DESCRIPTION
    "Starts Python without taking away the buffer of the output, which other threads are using."
    COMMAND
    ./cli_run
    ${CMAKE_CURRENT_SOURCE_DIR}/config/output_buffer.yaml
    WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
    REQ_DEPS cli_run py_test_package
  )
  append_test_env_modification(
    py_output_buffer_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
    "PYTHONUNBUFFERED=set:1"
  )
endif()

# these scripts start the other program by a path that Windows does not have
if(NOT WIN32)
  add_sen_integration_test(
    py_lost_class_test
    DESCRIPTION
    "Reads the answers of two calls when the object, its class and the program that owned them are gone."
    COMMAND
    ./cli_run
    ${CMAKE_CURRENT_SOURCE_DIR}/config/lost_class.yaml
    WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
    REQ_DEPS cli_run ether py_test_package
  )

  append_test_env_modification(
    py_lost_class_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
    "GLIBC_TUNABLES=set:${_overwrite_freed_memory}"
  )

  add_sen_integration_test(
    py_waiting_callback_test
    DESCRIPTION
    "Lets two objects leave a query before the script is told of them, while the function called for a third waits."
    COMMAND
    ./cli_run
    ${CMAKE_CURRENT_SOURCE_DIR}/config/waiting_callback.yaml
    WORKING_DIRECTORY $<TARGET_FILE_DIR:sen::cli_run>
    REQ_DEPS cli_run ether py_test_package
  )
  append_test_env_modification(
    py_waiting_callback_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
  )
endif()

# the last variable ends after the script, so only what it prints can tell
set_tests_properties(
  py_ended_script_test
  PROPERTIES PASS_REGULAR_EXPRESSION
             "has ended, still in use: nothing"
             FAIL_REGULAR_EXPRESSION
             "Wrong functions are kept;\\[error\\];ERROR: [A-Za-z]*Sanitizer"
)

set_tests_properties(
  py_wait_at_stop_test
  PROPERTIES PASS_REGULAR_EXPRESSION
             "Waits in stop\\(\\): True True"
             FAIL_REGULAR_EXPRESSION
             "ERROR: [A-Za-z]*Sanitizer"
)

set_tests_properties(py_missing_module_test PROPERTIES WILL_FAIL TRUE)
set_tests_properties(py_run_raises_test PROPERTIES WILL_FAIL TRUE)

append_test_env_modification(
  py_modify_objects_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(
  py_convert_types_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(
  py_equal_objects_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)
append_test_env_modification(py_open_query_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(
  py_removed_object_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(py_kept_object_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(
  py_kept_function_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(
  py_dropped_query_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
  "GLIBC_TUNABLES=set:${_overwrite_freed_memory}"
)

append_test_env_modification(py_kept_query_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(
  py_ended_script_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(py_wait_until_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")
append_test_env_modification(
  py_wait_at_stop_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(py_late_answer_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(py_wait_pace_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(
  py_sync_call_pace_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(py_test_event_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(
  py_callback_error_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(
  py_object_errors_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src"
)

append_test_env_modification(py_stop_raises_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")

append_test_env_modification(py_run_raises_test "PYTHONPATH=path_list_append:${CMAKE_CURRENT_SOURCE_DIR}/src")
