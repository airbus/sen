# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

add_sen_unit_test_suite(
  kernel_test
  bus/early_answer_test.cpp
  bus/announced_object_ids_test.cpp
  bus/early_query_answer_test.cpp
  bus/event_delivery_test.cpp
  bus/object_name_test.cpp
  bus/pending_object_test.cpp
  bus/proxy_manager_test.cpp
  bus/remote_broadcast_test.cpp
  bus/remote_call_test.cpp
  bus/events_while_subscribing_test.cpp
  bus/remote_interest_handler_test.cpp
  bus/remote_object_filter_test.cpp
  bus/session_start_test.cpp
  bus/value_set_while_flushing_test.cpp
  build_provenance_test.cpp
  configuration_numbers_test.cpp
  env_substitution_test.cpp
  logger_levels_test.cpp
  bus/first_values_test.cpp
  stop_from_component_thread_test.cpp
  pipeline_frequency_test.cpp
  bus/best_effort_size_test.cpp
  precision_sleeper_test.cpp
  runner_schedule_test.cpp
  runtime_pacing_test.cpp
  bus/program_leaves_test.cpp
  shared_library_name_test.cpp
  shared_library_needs_test.cpp
  step_duration_test.cpp
  type_specs_utils_test.cpp
  bus/best_effort_room_test.cpp
  test_kernel/test_kernel_test.cpp
  test_kernel/checked_property_test.cpp
  test_kernel/component_failure_test.cpp
  test_kernel/component_joins_test.cpp
  test_kernel/object_reentrancy_test.cpp
  test_kernel/object_timer_test.cpp
  test_kernel/remote_proxy_test.cpp
  test_kernel/stop_in_step_test.cpp
  LINK_DEPS
  sen::core
  sen::kernel
  spdlog::spdlog
  xenium::xenium
  # MonitoringDuringShutdownDoesNotDeadlock hangs rather than fails when the deadlock it names
  # comes back. The nightly repeats this suite without --timeout, where ctest's default is 1500
  # seconds; the slowest case here is under two.
  EXTRA_PROPERTIES
  TIMEOUT
  60
)

if(NOT WIN32)
  target_sources(kernel_test PRIVATE thread_priority_test.cpp)
endif()

# build_provenance_test calls the accessors, and they are SEN_PRIVATE, so this suite needs its
# own generated source like any other target.
sen_add_build_info(kernel_test kernel_test)

sen_generate_cpp(
  TARGET kernel_test
  STL_FILES test_kernel/stl/my_class.stl test_kernel/stl/checked.stl test_kernel/stl/inbox.stl
  CODEGEN_SETTINGS test_kernel/stl/codegen_settings.json
  GEN_HDR_FILES public_generated_files
)

target_include_directories(
  kernel_test
  PRIVATE ${PROJECT_SOURCE_DIR}/libs/kernel/src
  PRIVATE ${PROJECT_SOURCE_DIR}/libs/kernel/src/bus
  PRIVATE ${PROJECT_SOURCE_DIR}/libs/core/test/support
  PRIVATE ${asio_SOURCE_DIR}
  PRIVATE ${concurrentqueue_SOURCE_DIR}
  PRIVATE ${spdlog_SOURCE_DIR}/include
)

target_link_libraries(kernel_test PRIVATE concurrentqueue::concurrentqueue xenium::xenium)

# test_kernel_test.cpp loads this package by its name.
add_dependencies(kernel_test my_package)

set_target_properties(
  kernel_test PROPERTIES FOLDER "test" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin"
)

# a library that needs the one beside it, whose name Windows gives to one of its own
add_library(kernel_test_energy SHARED libraries/energy.cpp)
add_library(kernel_test_needs_energy SHARED libraries/needs_energy.cpp)
target_link_libraries(kernel_test_needs_energy PRIVATE kernel_test_energy)
# and one that needs a library beside the program
add_library(kernel_test_beside_program SHARED libraries/energy.cpp)
add_library(kernel_test_needs_beside_program SHARED libraries/needs_energy.cpp)
target_link_libraries(kernel_test_needs_beside_program PRIVATE kernel_test_beside_program)
foreach(
  library
  energy
  needs_energy
  beside_program
  needs_beside_program
)
  sen_configure_target(kernel_test_${library})
  target_include_directories(
    kernel_test_${library} PRIVATE $<TARGET_PROPERTY:sen::core,INTERFACE_INCLUDE_DIRECTORIES>
  )
  set_target_properties(
    kernel_test_${library}
    PROPERTIES FOLDER "test"
               OUTPUT_NAME ${library}
               RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/libraries>"
               LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/libraries>"
  )
endforeach()
target_compile_definitions(kernel_test PRIVATE NEEDING_LIBRARIES_DIR="${CMAKE_CURRENT_BINARY_DIR}/libraries")
set_target_properties(
  kernel_test_beside_program PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/bin>"
                                        LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/bin>"
)
add_dependencies(kernel_test kernel_test_needs_energy kernel_test_needs_beside_program)
