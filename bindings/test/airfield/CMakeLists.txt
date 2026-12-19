# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# The acceptance model: the five RPR modules and the two NETN ones it needs, out of the set Sen ships, and the STL of
# the surface document. The generator reads every module of a directory, so the subset is copied into the build tree,
# and the package and its C# assembly compile what the subset declares, not the whole set.
set(_shipped_fom ${PROJECT_SOURCE_DIR}/examples/packages/hla_fom)
set(_fom_subset ${CMAKE_CURRENT_BINARY_DIR}/hla)
foreach(
  _module
  rpr/RPR-Base_v2.0.xml
  rpr/RPR-Enumerations_v2.0.xml
  rpr/RPR-Foundation_v2.0.xml
  rpr/RPR-Physical_v2.0.xml
  rpr/RPR-SE_v2.0.xml
  netn/NETN-BASE.xml
  netn/NETN-Physical.xml
)
  configure_file(${_shipped_fom}/${_module} ${_fom_subset}/${_module} COPYONLY)
endforeach()

add_sen_package(
  TARGET airfield_fom
  BASE_PATH ${_fom_subset}
  HLA_FOM_DIRS ${_fom_subset}/rpr ${_fom_subset}/netn
  HLA_MAPPINGS_FILE hla/mapping.xml
  NO_SCHEMA PUBLIC_SYMBOLS
)

add_sen_package(
  TARGET airfield
  DESCRIPTION "The acceptance model of the bindings"
  STL_FILES stl/airfield.stl
  SOURCES src/drone_impl.h src/drone_impl.cpp
  CODEGEN_SETTINGS src/codegen_settings.json
  DEPS airfield_fom
  NO_SCHEMA PUBLIC_SYMBOLS
)

# The C++ owner of a Drone, for the packages and tests that publish or measure against it.
target_include_directories(airfield PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>)

set_target_properties(airfield_fom airfield PROPERTIES FOLDER "test")

# The C# assemblies of the two packages, which the tests of the generated code read the fleet through. Each package's
# model files, settings and import paths are read from its target.
if(SEN_BUILD_CS_BINDINGS AND DOTNET_EXEC)
  add_sen_cs_package(
    PACKAGE
    airfield_fom
    ASSEMBLY
    Airfield.Fom
  )
  add_sen_cs_package(
    PACKAGE
    airfield
    ASSEMBLY
    Airfield
    DEPS
    airfield_fom
  )
  set_target_properties(
    airfield_fom_cs
    airfield_cs
    airfield_fom_c
    airfield_c
    PROPERTIES FOLDER "test"
  )
endif()
