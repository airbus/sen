# === copies_match.cmake ===============================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# Fails when a copied folder is not its original, file for file and both ways:
#   cmake -DCOPIES=<copy>|<copy>... -DORIGINALS=<original>|<original>... -P copies_match.cmake
# What a reader's own dotnet build leaves in a folder (artifacts, bin, obj) is not compared, nor Finder's .DS_Store.
foreach(_needed COPIES ORIGINALS)
  if(NOT DEFINED ${_needed})
    message(FATAL_ERROR "copies_match.cmake: give -D${_needed}=...")
  endif()
endforeach()
string(
  REPLACE "|"
          ";"
          _copies
          "${COPIES}"
)
string(
  REPLACE "|"
          ";"
          _originals
          "${ORIGINALS}"
)
list(LENGTH _copies _count)
list(LENGTH _originals _count_originals)
if(NOT
   _count
   EQUAL
   _count_originals
   OR _count EQUAL 0
)
  message(FATAL_ERROR "copies_match.cmake: ${_count} copies for ${_count_originals} originals")
endif()

set(_failures)
math(EXPR _last "${_count} - 1")
foreach(_at RANGE ${_last})
  list(
    GET
    _copies
    ${_at}
    _copy
  )
  list(
    GET
    _originals
    ${_at}
    _original
  )
  file(
    GLOB_RECURSE _in_copy
    RELATIVE ${_copy}
    ${_copy}/*
  )
  file(
    GLOB_RECURSE _in_original
    RELATIVE ${_original}
    ${_original}/*
  )
  list(
    FILTER
    _in_copy
    EXCLUDE
    REGEX
    "^(artifacts|bin|obj)/|(^|/)\\.DS_Store$"
  )
  list(
    FILTER
    _in_original
    EXCLUDE
    REGEX
    "^(artifacts|bin|obj)/|(^|/)\\.DS_Store$"
  )
  if(NOT _in_original)
    list(APPEND _failures "${_original} holds no file to compare")
  endif()
  foreach(_file ${_in_original})
    if(NOT EXISTS ${_copy}/${_file})
      list(APPEND _failures "${_copy} lacks ${_file}")
      continue()
    endif()
    execute_process(
      COMMAND ${CMAKE_COMMAND} -E compare_files ${_copy}/${_file} ${_original}/${_file}
      RESULT_VARIABLE _differs
    )
    if(_differs)
      list(APPEND _failures "${_copy}/${_file} differs from ${_original}/${_file}")
    endif()
  endforeach()
  foreach(_file ${_in_copy})
    if(NOT EXISTS ${_original}/${_file})
      list(APPEND _failures "${_copy}/${_file} has no original")
    endif()
  endforeach()
endforeach()

if(_failures)
  list(
    JOIN
    _failures
    "\n  "
    _text
  )
  message(FATAL_ERROR "copies that are not their originals:\n  ${_text}")
endif()
message(STATUS "${_count} copied folders match their originals")
