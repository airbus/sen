# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

include(tps/pugixml)

add_sen_unit_test_suite(
  type_coverage_test
  type_coverage.h
  type_coverage.cpp
  type_coverage_test.cpp
  LINK_DEPS
  sen::core
  pugixml::pugixml
)

# The FOM modules Sen ships, read where they are.
target_compile_definitions(
  type_coverage_test PRIVATE SEN_COVERAGE_FOM_DIR="${PROJECT_SOURCE_DIR}/examples/packages/hla_fom"
)

set_target_properties(type_coverage_test PROPERTIES FOLDER "test")
