# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# A model's C# from an installed Sen: its C# and its glue, which links Sen's installed C library, and, where dotnet
# and the installed C# runtime are there, its assembly and a program that owns an object of it and reads it back.
add_sen_package(
  TARGET cs_consumer
  MAINTAINER "Sen"
  VERSION "0.0.1"
  DESCRIPTION "The model a program built against an installed Sen owns"
  STL_FILES counter.stl
  NO_SCHEMA PUBLIC_SYMBOLS
)
sen_generate_cs(
  TARGET
  cs_consumer_cs
  ASSEMBLY
  CsConsumer
  STL_FILES
  counter.stl
  PACKAGE
  cs_consumer
)

add_generated_file_test(
  cmake.sen_generate_cs.code
  "${CMAKE_CURRENT_BINARY_DIR}/cs_consumer_cs/gen/counter.stl.cs"
  REQUIRED_TEXT
  "partial struct Counter"
)
add_generated_file_test(
  cmake.sen_generate_cs.glue
  "${CMAKE_CURRENT_BINARY_DIR}/cs_consumer_cs/glue/cs_consumer.glue_package.cpp"
  REQUIRED_TEXT
  "sen_cs_consumer_link"
)

# Without the runtime there is nothing to compile against; with it, sen_generate_cs has refused a missing dotnet.
get_property(_sen_dotnet GLOBAL PROPERTY SEN_CS_INSTALLED_RUNTIME)
if(NOT _sen_dotnet)
  message(
    STATUS "sen_generate_cs test: this Sen is built without its C# runtime, so no program is built or run"
  )
  return()
endif()

get_target_property(_model_project cs_consumer_cs SEN_CS_PROJECT)
get_target_property(_model_outputs cs_consumer_cs SEN_CS_OUTPUTS)
set(_artifacts ${CMAKE_CURRENT_BINARY_DIR}/program)
set(_program ${_artifacts}/bin/CsConsumerProgram/release/CsConsumerProgram.dll)
file(
  GLOB
  _program_sources
  CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/program/*
)
add_custom_command(
  OUTPUT ${_program}
  COMMAND
    ${CMAKE_COMMAND} -E env DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 ${DOTNET_EXEC} build
    ${CMAKE_CURRENT_SOURCE_DIR}/program/CsConsumerProgram.csproj -c Release --nologo -v minimal
    -p:ArtifactsPath=${_artifacts} -p:SenDotnet=${_sen_dotnet} -p:SenModelProject=${_model_project}
  DEPENDS ${_program_sources} ${_model_outputs}
  JOB_POOL sen_dotnet
  COMMENT "Compiling the C# program against the installed Sen"
  VERBATIM
)
add_custom_target(cs_consumer_program ALL DEPENDS ${_program})
add_dependencies(cs_consumer_program cs_consumer_cs cs_consumer_c)

# The glue and the package are in this build's library folder, Sen's own libraries in the installed Sen's. The
# program exits with 0 only when its reader has seen the counter reach 3 and stopped the kernel.
add_test(NAME cmake.sen_generate_cs.program COMMAND ${DOTNET_EXEC} ${_program})
if(WIN32)
  set(_search PATH)
  set(_folders "${SEN_INSTALL_DIR}bin" "${PROJECT_BINARY_DIR}/bin" "${PROJECT_BINARY_DIR}/lib")
elseif(APPLE)
  set(_search DYLD_LIBRARY_PATH)
  set(_folders "${SEN_INSTALL_DIR}lib" "${PROJECT_BINARY_DIR}/lib")
else()
  set(_search LD_LIBRARY_PATH)
  set(_folders "${SEN_INSTALL_DIR}lib" "${PROJECT_BINARY_DIR}/lib")
endif()
set(_modifications)
foreach(_folder ${_folders})
  list(APPEND _modifications "${_search}=path_list_prepend:${_folder}")
endforeach()
set_tests_properties(
  cmake.sen_generate_cs.program
  PROPERTIES ENVIRONMENT_MODIFICATION
             "${_modifications}"
             TIMEOUT
             120
)
