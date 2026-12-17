# === configure_case.cmake =============================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# What the configure-time checks share. A check script, run as
#   cmake -DSEN_SOURCE_DIR=<sen> -DPROJECT=<project/> -DWORK=<scratch> -DGENERATOR=<g> [-DMAKE_PROGRAM=<m>] ... -P ...
# includes this file, which stops it when one of the four is not set.
get_filename_component(_check ${CMAKE_SCRIPT_MODE_FILE} NAME_WE)
foreach(
  _needed
  SEN_SOURCE_DIR
  PROJECT
  WORK
  GENERATOR
)
  if(NOT DEFINED ${_needed})
    message(FATAL_ERROR "${_check}: ${_needed} is not set")
  endif()
endforeach()

# Configures PROJECT in WORK/<mode> with MODE=<mode> and any further arguments. Sets <result> to the configure's exit
# code, <output> to what it printed, and <flat> to the same with its runs of white space made one space: CMake wraps an
# error's text, so the words are matched on <flat>.
function(
  configure_case
  mode
  result
  output
  flat
)
  set(_build ${WORK}/${mode})
  file(REMOVE_RECURSE ${_build})
  set(_make_program)
  if(MAKE_PROGRAM)
    set(_make_program -DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM})
  endif()
  execute_process(
    COMMAND ${CMAKE_COMMAND} -S ${PROJECT} -B ${_build} -G ${GENERATOR} ${_make_program} ${ARGN}
            -DSEN_SOURCE_DIR=${SEN_SOURCE_DIR} -DSEN_DISABLE_CLANG_TIDY=ON -DMODE=${mode}
    OUTPUT_VARIABLE _output
    ERROR_VARIABLE _output
    RESULT_VARIABLE _result
    TIMEOUT 120
  )
  string(
    REGEX
    REPLACE "[ \t\r\n]+"
            " "
            _flat
            "${_output}"
  )
  set(${result}
      ${_result}
      PARENT_SCOPE
  )
  set(${output}
      "${_output}"
      PARENT_SCOPE
  )
  set(${flat}
      "${_flat}"
      PARENT_SCOPE
  )
endfunction()
