# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# A project of its own, configured by check_refusal.cmake: one package, as MODE says, and its C# with a glue.
cmake_minimum_required(VERSION 3.21)
project(public_symbols_refusal NONE)

list(APPEND CMAKE_MODULE_PATH "${SEN_SOURCE_DIR}/cmake")
include(util/sen_utils)

if(MODE STREQUAL "without")
  add_sen_package(TARGET plain NO_SCHEMA)
elseif(MODE STREQUAL "with")
  add_sen_package(TARGET plain NO_SCHEMA PUBLIC_SYMBOLS)
else()
  # A target add_sen_package did not make, so it records no flag.
  add_library(plain SHARED)
endif()

sen_generate_cs(
  TARGET
  plain_cs
  ASSEMBLY
  Plain
  STL_FILES
  plain.stl
  PACKAGE
  plain
)
