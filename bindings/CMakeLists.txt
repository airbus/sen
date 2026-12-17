# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# The C library ships, so it builds whether or not the tests do.
add_subdirectory(c)

# The C# runtime over it; cs/CMakeLists.txt decides whether it builds.
add_subdirectory(cs)

# The bindings' test models and integration tests build with the tests.
if(SEN_BINDINGS_TESTS)
  add_subdirectory(test)
endif()
