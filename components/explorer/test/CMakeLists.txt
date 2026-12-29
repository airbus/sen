# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

add_sen_unit_test_suite(
  explorer_test
  unit/quantity_visitor_test.cpp
  ../src/quantity_visitor.cpp
  LINK_DEPS
  sen::core
  explorer_imgui
)

target_include_directories(explorer_test PRIVATE ../src)
