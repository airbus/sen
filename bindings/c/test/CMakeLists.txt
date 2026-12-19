# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

set(sen_c_tests
    abi_test.cpp
    config_test.cpp
    kernel_test.cpp
    context_test.cpp
    log_test.cpp
    package_test.cpp
    types_test.cpp
    store_unit_test.cpp
    store_test.cpp
    calls_test.cpp
    registrations_test.cpp
    counts_test.cpp
    dr_test.cpp
    recordings_test.cpp
    threads_test.cpp
    header_compiles_as_c.c
    kernel_fixture.h
    kernel_record_access.h
    layout_assertions.h
    script_fixture.h
    subscription_record_access.h
    test_support.h
)

# The recording the recording tests read, written through Sen's db library from a model of its own. It is a library,
# so the C# runtime's tests write the same recording through sen_c_recording_writer.
add_library(sen_c_recording_fixture STATIC recording_fixture.cpp recording_fixture.h)
sen_generate_cpp(TARGET sen_c_recording_fixture STL_FILES stl/sen_c_recorded.stl)
target_link_libraries(sen_c_recording_fixture PUBLIC sen::core sen::kernel sen::db)
target_include_directories(sen_c_recording_fixture PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(sen_c_recording_fixture PROPERTIES FOLDER "test")

add_executable(sen_c_recording_writer recording_writer.cpp)
target_link_libraries(sen_c_recording_writer PRIVATE sen_c_recording_fixture)
set_target_properties(sen_c_recording_writer PROPERTIES FOLDER "test")

add_sen_unit_test_suite(
  sen_c_test
  ${sen_c_tests}
  LINK_DEPS
  sen::c
  sen::core
  sen::kernel
  sen::util
  sen_c_recording_fixture
  spdlog::spdlog
  EXTRA_PROPERTIES
  ${SEN_BINDINGS_TEST_PROPERTIES}
)
target_compile_definitions(sen_c_test PRIVATE SEN_TEST_SLOWDOWN=${SEN_BINDINGS_TEST_SLOWDOWN})

# The model the package tests link as a package's glue would, and the library's own sources, which
# those tests read to find what a link recorded.
sen_generate_cpp(
  TARGET sen_c_test
  STL_FILES stl/sen_c_model.stl
  GEN_HDR_FILES sen_c_test_generated_headers
)

target_include_directories(sen_c_test PRIVATE ${CMAKE_SOURCE_DIR}/bindings/c/src)

# The public header has to be readable by a C compiler as well as by the C++ one that builds the library, so one
# file of the suite is compiled as C.
set_source_files_properties(header_compiles_as_c.c PROPERTIES LANGUAGE C)
# _Static_assert, which the layout table uses, is C11; MSVC's C compiler takes it only under /std:c11.
set_target_properties(sen_c_test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
