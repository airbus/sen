# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# A project of its own, configured by check.cmake: one case of add_sen_cs_package, as MODE says. Sen's libraries are
# stand-ins, so the C# and the glue are declared and nothing is built.
cmake_minimum_required(VERSION 3.21)
project(cs_package_check CXX)

list(APPEND CMAKE_MODULE_PATH "${SEN_SOURCE_DIR}/cmake")
include(util/sen_utils)
foreach(
  _stand_in
  sen::c
  sen::core
  sen::kernel
  sen::util
)
  add_library(${_stand_in} INTERFACE IMPORTED)
endforeach()

if(MODE STREQUAL "both")
  add_sen_cs_package(
    TARGET
    my_model
    PACKAGE
    existing
  )
elseif(MODE STREQUAL "package_with_files")
  add_sen_package(
    TARGET existing
    STL_FILES my_model.stl
    NO_SCHEMA PUBLIC_SYMBOLS
  )
  add_sen_cs_package(
    PACKAGE
    existing
    STL_FILES
    my_model.stl
  )
elseif(MODE STREQUAL "no_model")
  add_sen_cs_package(TARGET my_model)
elseif(MODE STREQUAL "interface")
  add_sen_interface_package(
    TARGET
    shapes
    STL_FILES
    shapes.stl
  )
  add_sen_cs_package(
    TARGET
    my_model
    STL_FILES
    my_model.stl
    DEPS
    shapes
  )
elseif(MODE STREQUAL "not_a_model")
  add_library(plain SHARED IMPORTED)
  add_sen_cs_package(PACKAGE plain)
elseif(MODE STREQUAL "defines")
  add_sen_cs_package(
    TARGET
    my_model
    STL_FILES
    my_model.stl
  )
  get_target_property(_public my_model SEN_PUBLIC_SYMBOLS)
  get_target_property(_assembly my_model_cs SEN_CS_ASSEMBLY)
  if(_public
     AND TARGET my_model_cs
     AND TARGET my_model_c
  )
    message(STATUS "made my_model: package, my_model_cs, my_model_c, assembly ${_assembly}")
  endif()
elseif(MODE STREQUAL "deps")
  # A dependency without C# gets it.
  add_sen_package(
    TARGET shapes
    STL_FILES shapes.stl
    NO_SCHEMA PUBLIC_SYMBOLS
  )
  add_sen_cs_package(
    TARGET
    my_model
    STL_FILES
    my_model.stl
    DEPS
    shapes
  )
  if(TARGET shapes_cs AND TARGET my_model_cs)
    message(STATUS "made my_model with shapes_cs")
  endif()
elseif(MODE STREQUAL "attaches")
  # The package's own settings are read from it.
  add_sen_package(
    TARGET existing
    STL_FILES my_model.stl
    CODEGEN_SETTINGS settings.json
    NO_SCHEMA PUBLIC_SYMBOLS
  )
  add_sen_cs_package(PACKAGE existing)
  get_target_property(_settings existing SEN_CODEGEN_SETTINGS)
  get_filename_component(_settings_name ${_settings} NAME)
  if(TARGET existing_cs)
    message(STATUS "made existing_cs from ${_settings_name}")
  endif()
endif()
