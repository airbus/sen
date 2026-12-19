# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# A C# program of a model of one's own, built against an installed Sen. Sen's page "Your own model" shows this file
# without what only the test needs: the check for a runtime and the test itself. Its folder is a copy of Sen's
# bindings/cs/examples/thermostat, which a test in Sen's tree keeps equal.
# --8<-- [start:project]
cmake_minimum_required(VERSION 3.21)
project(thermostat_project LANGUAGES CXX)

find_package(sen REQUIRED CONFIG)

# The model: its package, heating, built from its STL file; its C# assembly, Heating.CSharp.dll (target heating_cs);
# and its glue library, heating_c. This call also finds dotnet, as DOTNET_EXEC, and defines the sen_dotnet job pool.
add_sen_cs_package(
  TARGET
  heating
  STL_FILES
  thermostat/heating.stl
)

# The program, built with dotnet against the installed runtime and the model's project.
get_property(sen_dotnet GLOBAL PROPERTY SEN_CS_INSTALLED_RUNTIME)
# --8<-- [end:project]
if(NOT sen_dotnet)
  message(
    STATUS "add_sen_cs_package test: this Sen is built without its C# runtime, so the thermostat is not built"
  )
  return()
endif()
# --8<-- [start:program]
get_target_property(model_project heating_cs SEN_CS_PROJECT)
get_target_property(model_outputs heating_cs SEN_CS_OUTPUTS)
set(program_dir ${CMAKE_CURRENT_BINARY_DIR}/thermostat)
set(program ${program_dir}/bin/Thermostat/release/Thermostat.dll)
file(
  GLOB
  program_sources
  CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/thermostat/*
)
add_custom_command(
  OUTPUT ${program}
  COMMAND
    ${CMAKE_COMMAND} -E env DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 ${DOTNET_EXEC} build
    ${CMAKE_CURRENT_SOURCE_DIR}/thermostat/Thermostat.csproj -c Release --nologo -v minimal
    -p:ArtifactsPath=${program_dir} -p:SenDotnet=${sen_dotnet} -p:SenModelProject=${model_project}
    -p:TreatWarningsAsErrors=true
  DEPENDS ${program_sources} ${model_outputs}
  JOB_POOL sen_dotnet
  COMMENT "Building Thermostat with dotnet"
  VERBATIM
)
add_custom_target(thermostat ALL DEPENDS ${program})
add_dependencies(thermostat heating_cs heating_c)
# --8<-- [end:program]

if(COMMAND add_generated_file_test)
  add_generated_file_test(cmake.add_sen_cs_package_target.thermostat "${program}")
endif()
