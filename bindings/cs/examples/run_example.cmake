# === run_example.cmake ================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# Runs one example and reads what it printed:
#   cmake -DDOTNET=<dotnet> -DDLL=<the example's assembly> -DEXPECTED=<its expected.txt> -P run_example.cmake
# The example must exit with 0 and print every line of expected.txt, in that order. Other lines may come between.
foreach(_needed DOTNET DLL EXPECTED)
  if(NOT DEFINED ${_needed})
    message(FATAL_ERROR "run_example: ${_needed} is not set")
  endif()
endforeach()

execute_process(
  COMMAND ${DOTNET} ${DLL}
  OUTPUT_VARIABLE _output
  ERROR_VARIABLE _errors
  RESULT_VARIABLE _result
  TIMEOUT 120
)
if(NOT
   _result
   EQUAL
   0
)
  message(FATAL_ERROR "the example ended with '${_result}'\n--- output\n${_output}\n--- errors\n${_errors}")
endif()

file(STRINGS ${EXPECTED} _lines)
set(_rest "${_output}")
foreach(_line IN LISTS _lines)
  string(FIND "${_rest}" "${_line}" _at)
  if(_at EQUAL -1)
    message(
      FATAL_ERROR "the example did not print, in the order of ${EXPECTED}: ${_line}\n--- output\n${_output}"
    )
  endif()
  string(LENGTH "${_line}" _length)
  math(EXPR _from "${_at} + ${_length}")
  string(
    SUBSTRING "${_rest}"
              ${_from}
              -1
              _rest
  )
endforeach()
message(STATUS "the example printed what ${EXPECTED} lists")
