# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

add_sen_package(
  TARGET publish_types_manually
  MAINTAINER "Sen Core Team (enrique.parodi@airbus.com)"
  VERSION "0.0.1"
  DESCRIPTION "Checks if types are published with all its dependencies"
  SOURCES src/component.cpp
  STL_FILES stl/struct_inheritance.stl
  SCHEMA_PATH ${CMAKE_CURRENT_BINARY_DIR}
  IS_COMPONENT
)
sen_enable_static_analysis(publish_types_manually)

# The component ends the run itself, once it has looked for the types. --start-stop can end it before that.
add_sen_run_smoke_test(
  publish_types_manually
  DESCRIPTION
  "Runs a component that publishes a type by hand and finds the types it needs."
  NO_START_STOP
  CONFIG_FILE config/component.yaml
)
set_tests_properties(publish_types_manually PROPERTIES TIMEOUT 20)
