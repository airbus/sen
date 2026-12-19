# === check.cmake ======================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# Configures project/ once for each case and reads what it printed; configure_case.cmake gives the arguments:
#   ... [-DCXX_COMPILER=<cxx>] [-DRC_COMPILER=<rc>] [-DMT=<mt>] -P ...
include(${CMAKE_CURRENT_LIST_DIR}/../configure_case.cmake)

# The tools by path, and compiler checks that do not link, so no compiler environment is needed: nothing is built.
set(_tools -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY)
if(CXX_COMPILER)
  list(APPEND _tools -DCMAKE_CXX_COMPILER=${CXX_COMPILER})
endif()
if(RC_COMPILER)
  list(APPEND _tools -DCMAKE_RC_COMPILER=${RC_COMPILER})
endif()
if(MT)
  list(APPEND _tools -DCMAKE_MT=${MT})
endif()

# Configures one case; `refused` says whether the configure must stop, `expected` is the text it must print.
function(
  check_case
  mode
  refused
  expected
)
  configure_case(
    ${mode}
    _result
    _output
    _flat
    ${_tools}
  )
  if(refused AND _result EQUAL 0)
    message(
      FATAL_ERROR "${mode}: the configure ended, where add_sen_cs_package should have stopped it\n${_output}"
    )
  endif()
  if(NOT refused
     AND NOT
         _result
         EQUAL
         0
  )
    message(FATAL_ERROR "${mode}: the configure stopped\n${_output}")
  endif()
  string(FIND "${_flat}" "${expected}" _expected_at)
  if(_expected_at EQUAL -1)
    message(FATAL_ERROR "${mode}: the configure did not print '${expected}'\n${_output}")
  endif()
  message(STATUS "${mode}: '${expected}'")
endfunction()

check_case(both TRUE "TARGET builds a new model's package, and PACKAGE names one that exists")
check_case(package_with_files TRUE "PACKAGE existing gives the model, so STL_FILES is not taken with it")
check_case(no_model TRUE "TARGET my_model needs STL_FILES or HLA_FOM_DIRS")
check_case(interface TRUE "DEPS shapes is an interface package")
check_case(not_a_model TRUE "PACKAGE plain records no STL or FOM files")
check_case(defines FALSE "made my_model: package, my_model_cs, my_model_c, assembly MyModel")
check_case(deps FALSE "made my_model with shapes_cs")
check_case(attaches FALSE "made existing_cs from settings.json")
