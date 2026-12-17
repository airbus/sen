# === check_refusal.cmake ==============================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# Configures project/ once for each kind of package and reads which check stopped the configure; configure_case.cmake
# gives the arguments. No case configures to the end, since the project has no C bindings; a configure that does is a
# failure too.
include(${CMAKE_CURRENT_LIST_DIR}/../configure_case.cmake)

set(_refusal "PACKAGE plain is built without PUBLIC_SYMBOLS")
set(_next_check "PACKAGE needs Sen's C library")

function(
  check_case
  mode
  expected
  unexpected
)
  configure_case(
    ${mode}
    _result
    _output
    _flat
  )
  if(_result EQUAL 0)
    message(FATAL_ERROR "${mode}: the configure ended, where a check should have stopped it\n${_output}")
  endif()
  string(FIND "${_flat}" "${expected}" _expected_at)
  string(FIND "${_flat}" "${unexpected}" _unexpected_at)
  if(_expected_at EQUAL -1)
    message(FATAL_ERROR "${mode}: the configure did not stop on '${expected}'\n${_output}")
  endif()
  if(NOT
     _unexpected_at
     EQUAL
     -1
  )
    message(FATAL_ERROR "${mode}: the configure printed '${unexpected}'\n${_output}")
  endif()
  message(STATUS "${mode}: stopped on '${expected}'")
endfunction()

check_case(without "${_refusal}" "${_next_check}")
check_case(with "${_next_check}" "${_refusal}")
check_case(unrecorded "${_next_check}" "${_refusal}")
