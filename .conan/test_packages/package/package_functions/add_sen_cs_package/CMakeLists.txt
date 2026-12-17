# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# A C# program built against an installed Sen, for a model whose package the project builds with add_sen_package. Its
# folders are copies of Sen's bindings/cs/examples/print_counters and examples/packages/counter_model, which a test in
# Sen's tree keeps equal.
cmake_minimum_required(VERSION 3.21)
project(print_counters_project LANGUAGES CXX)

find_package(sen REQUIRED CONFIG)

# The model: the package counter_model, which its own CMakeLists.txt builds from its STL files.
add_subdirectory(counter_model)

# The model's C# code: the assembly CounterModel.CSharp.dll (target counter_model_cs) and its glue library, counter_model_c.
# This call also finds dotnet, as DOTNET_EXEC, and defines the sen_dotnet job pool, which the program uses below.
add_sen_cs_package(
  PACKAGE
  counter_model
  ASSEMBLY
  CounterModel
)

# The program, built with dotnet against the installed runtime and the model's project.
get_property(sen_dotnet GLOBAL PROPERTY SEN_CS_INSTALLED_RUNTIME)
if(NOT sen_dotnet)
  message(
    STATUS "add_sen_cs_package test: this Sen is built without its C# runtime, so the program is not built"
  )
  return()
endif()
get_target_property(model_project counter_model_cs SEN_CS_PROJECT)
get_target_property(model_outputs counter_model_cs SEN_CS_OUTPUTS)
set(program_dir ${CMAKE_CURRENT_BINARY_DIR}/print_counters)
set(program ${program_dir}/bin/PrintCounters/release/PrintCounters.dll)
file(
  GLOB
  program_sources
  CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/print_counters/*
)
add_custom_command(
  OUTPUT ${program}
  COMMAND
    ${CMAKE_COMMAND} -E env DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 ${DOTNET_EXEC} build
    ${CMAKE_CURRENT_SOURCE_DIR}/print_counters/PrintCounters.csproj -c Release --nologo -v minimal
    -p:ArtifactsPath=${program_dir} -p:SenDotnet=${sen_dotnet} -p:SenModelProject=${model_project}
    -p:TreatWarningsAsErrors=true
  DEPENDS ${program_sources} ${model_outputs}
  JOB_POOL sen_dotnet
  COMMENT "Building PrintCounters with dotnet"
  VERBATIM
)
add_custom_target(print_counters ALL DEPENDS ${program})
add_dependencies(print_counters counter_model_cs counter_model_c)

if(COMMAND add_generated_file_test)
  add_generated_file_test(cmake.add_sen_cs_package.print_counters "${program}")
endif()
