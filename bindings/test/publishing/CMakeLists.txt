# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# Publishing through the generated glue, with the test in the binding's place. This directory's own model carries
# every kind of hosted member, in two directories; its C# and its glue are read from the package.
add_sen_package(
  TARGET hosting
  DESCRIPTION "Every kind of member a hosted class forwards to a binding"
  STL_FILES stl/hosting.stl
            stl/moorings/buoy.stl
            stl/shadows.stl
            stl/tender.stl
  CODEGEN_SETTINGS stl/codegen_settings.json
  NO_SCHEMA PUBLIC_SYMBOLS
)

add_sen_cs_package(
  PACKAGE
  hosting
  ASSEMBLY
  Hosting
)

add_sen_unit_test_suite(
  publishing_test
  publishing_support.h
  publishing_support.cpp
  owned_fixture.h
  owned_fixture.cpp
  owned_test.cpp
  owned_hooks_test.cpp
  owned_lifetime_test.cpp
  pipeline_test.cpp
  LINK_DEPS
  sen::c
  sen::core
  sen::kernel
  airfield
  airfield_c
  airfield_fom_c
  hosting
  hosting_c
  EXTRA_PROPERTIES
  ${SEN_BINDINGS_TEST_PROPERTIES}
)
target_compile_definitions(publishing_test PRIVATE SEN_TEST_SLOWDOWN=${SEN_BINDINGS_TEST_SLOWDOWN})

# The C library's private headers: the tests add their C++ components to the kernel configuration, which the C surface
# cannot, read the library's counts, and read an owned object's record on its runner.
target_include_directories(publishing_test PRIVATE ${PROJECT_SOURCE_DIR}/bindings/c/src)
set_target_properties(
  hosting
  hosting_cs
  hosting_c
  publishing_test
  PROPERTIES FOLDER "test"
)
