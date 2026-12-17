# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# add_sen_cs_package's checks and its two forms, at configure time: the refusals must stop the configure with their own
# words, the others must configure and print what was made. The build's own tools go with it: on Windows ctest runs
# outside the compiler's environment, so none is on its PATH.
set(_tools -DCXX_COMPILER=${CMAKE_CXX_COMPILER})
if(WIN32)
  list(
    APPEND
    _tools
    -DRC_COMPILER=${CMAKE_RC_COMPILER}
    -DMT=${CMAKE_MT}
  )
endif()
add_configure_check(
  sen_cs_package_configure
  check.cmake
  300
  ${_tools}
)
