# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# A writable property of every construct, as a C++ package a configuration builds an object of and as C#, so the C#
# writers are read back through Sen's own reader.
add_sen_package(
  TARGET test_writers
  DESCRIPTION "A writable property of every construct, read back through Sen"
  STL_FILES stl/writers.stl
  NO_SCHEMA PUBLIC_SYMBOLS
)

sen_generate_cs(
  TARGET
  test_writers_cs
  ASSEMBLY
  Sen.TestWriters
  STL_FILES
  stl/writers.stl
)

set_target_properties(test_writers test_writers_cs PROPERTIES FOLDER "test")
