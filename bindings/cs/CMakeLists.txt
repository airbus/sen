# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# The C# runtime and its tests, off by default; the C library is built without them.
option(SEN_BUILD_CS_BINDINGS "Build the C# runtime assembly and its tests" OFF)
if(NOT SEN_BUILD_CS_BINDINGS)
  message(STATUS "C# bindings: off; -DSEN_BUILD_CS_BINDINGS=ON builds the runtime and its tests")
  return()
endif()

# Not on a sanitizer build: a sanitized libsen_c needs the sanitizer's runtime, which a stock dotnet host does not
# carry, as the Python bindings' test finds with python3.
if(SEN_USE_SANITIZER AND NOT (SEN_USE_SANITIZER STREQUAL None))
  message(STATUS "C# bindings: skipped on a ${SEN_USE_SANITIZER} build")
  # The checks after this one read DOTNET_EXEC; a dotnet an earlier configure cached must not pass them.
  unset(DOTNET_EXEC CACHE)
  return()
endif()

# Asked for and not buildable is an error, not a build without them.
find_program(DOTNET_EXEC NAMES dotnet)
if(NOT DOTNET_EXEC)
  message(
    FATAL_ERROR
      "C# bindings: SEN_BUILD_CS_BINDINGS is on and dotnet is not found. Install the .NET 8 SDK, or configure with "
      "-DSEN_BUILD_CS_BINDINGS=OFF."
  )
endif()

# Every dotnet invocation: no first-run banner, no telemetry, and the build output under this binary directory, so
# nothing lands in the source tree (Directory.Build.props reads ArtifactsPath).
set(_cs_env
    ${CMAKE_COMMAND}
    -E
    env
    DOTNET_CLI_TELEMETRY_OPTOUT=1
    DOTNET_NOLOGO=1
)
set(_cs_artifacts ${CMAKE_CURRENT_BINARY_DIR}/artifacts)

# One dotnet at a time: two starting together race on NuGet's first-run migration and one of them dies.
set_property(GLOBAL APPEND PROPERTY JOB_POOLS sen_dotnet=1)

file(
  GLOB_RECURSE
  _cs_sources
  CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/Sen/*.cs
  ${CMAKE_CURRENT_SOURCE_DIR}/Sen/*.csproj
  ${CMAKE_CURRENT_SOURCE_DIR}/Directory.Build.props
)

# The runtime, for both target frameworks. Sen.dll is the shipped artefact; the netstandard2.0 build is the one a
# Unity project references and the net8.0 build the one .NET 8 code does.
set(_cs_runtime_outputs ${_cs_artifacts}/bin/Sen/release_netstandard2.0/Sen.dll
                        ${_cs_artifacts}/bin/Sen/release_net8.0/Sen.dll
)
add_custom_command(
  OUTPUT ${_cs_runtime_outputs}
  COMMAND ${_cs_env} ${DOTNET_EXEC} build ${CMAKE_CURRENT_SOURCE_DIR}/Sen/Sen.csproj -c Release --nologo -v
          minimal -p:ArtifactsPath=${_cs_artifacts}
  DEPENDS ${_cs_sources}
  JOB_POOL sen_dotnet
  COMMENT "Building the C# runtime assembly for both target frameworks -> ${_cs_artifacts}"
  VERBATIM
)
add_custom_target(sen_cs ALL DEPENDS ${_cs_runtime_outputs})
set_target_properties(sen_cs PROPERTIES FOLDER "bindings")

# What sen_generate_cs compiles a package's assembly against.
set_property(GLOBAL PROPERTY SEN_CS_RUNTIME_PROJECT ${CMAKE_CURRENT_SOURCE_DIR}/Sen/Sen.csproj)
set_property(GLOBAL PROPERTY SEN_CS_RUNTIME_OUTPUTS ${_cs_runtime_outputs})
set_property(GLOBAL PROPERTY SEN_CS_RUNTIME_TARGET sen_cs)

# Sen's dead reckoning in C#, for both target frameworks, shipped beside the runtime as Sen's libs/util is beside the
# kernel.
file(
  GLOB_RECURSE
  _cs_util_sources
  CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/Sen.Util/*.cs
  ${CMAKE_CURRENT_SOURCE_DIR}/Sen.Util/*.csproj
)
set(_cs_util_outputs ${_cs_artifacts}/bin/Sen.Util/release_netstandard2.0/Sen.Util.dll
                     ${_cs_artifacts}/bin/Sen.Util/release_net8.0/Sen.Util.dll
)
add_custom_command(
  OUTPUT ${_cs_util_outputs}
  COMMAND ${_cs_env} ${DOTNET_EXEC} build ${CMAKE_CURRENT_SOURCE_DIR}/Sen.Util/Sen.Util.csproj -c Release
          --nologo -v minimal -p:ArtifactsPath=${_cs_artifacts}
  DEPENDS ${_cs_util_sources} ${_cs_runtime_outputs}
  JOB_POOL sen_dotnet
  COMMENT "Building Sen.Util for both target frameworks -> ${_cs_artifacts}"
  VERBATIM
)
add_custom_target(sen_cs_util ALL DEPENDS ${_cs_util_outputs})
add_dependencies(sen_cs_util sen_cs)
set_target_properties(sen_cs_util PROPERTIES FOLDER "bindings")
set_property(GLOBAL PROPERTY SEN_CS_UTIL_OUTPUTS ${_cs_util_outputs})

# The HLA set every FOM model shares, the root object class and an optional of each basic type, generated once from
# Sen's FOM reader and shipped beside the runtime, so FOM assemblies reference it instead of each carrying a copy. The
# reader builds the set itself, so it is read from a folder with no FOM file.
set(_cs_hla_dir ${CMAKE_CURRENT_BINARY_DIR}/Sen.Hla)
sen_codegen_tool_depends(_tool_depends)
set(_cs_hla_no_fom ${_cs_hla_dir}/no_fom)
file(MAKE_DIRECTORY ${_cs_hla_no_fom})
add_custom_command(
  OUTPUT ${_cs_hla_dir}/gen/hla.stl.cs
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${_cs_hla_dir}/gen
  COMMAND sen::cli_gen cs -o ${_cs_hla_dir}/gen -n hla=Sen.Hla --only hla fom --directories=${_cs_hla_no_fom}
  DEPENDS ${_tool_depends}
  COMMENT "Generating the C# of the HLA set every FOM shares -> ${_cs_hla_dir}/gen"
  VERBATIM
)
# The artifacts layout, as the runtime's Directory.Build.props gives its own projects.
file(
  GENERATE
  OUTPUT ${_cs_hla_dir}/Directory.Build.props
  CONTENT
    "<Project>
  <PropertyGroup>
    <UseArtifactsOutput>true</UseArtifactsOutput>
    <ArtifactsPath Condition=\"'$(ArtifactsPath)' == ''\">$(MSBuildThisFileDirectory)artifacts</ArtifactsPath>
  </PropertyGroup>
</Project>
"
)
file(
  GENERATE
  OUTPUT ${_cs_hla_dir}/Sen.Hla.csproj
  CONTENT
    "<Project Sdk=\"Microsoft.NET.Sdk\">
  <PropertyGroup>
    <TargetFrameworks>netstandard2.0;net8.0</TargetFrameworks>
    <AssemblyName>Sen.Hla</AssemblyName>
    <LangVersion>9.0</LangVersion>
    <Nullable>disable</Nullable>
    <ImplicitUsings>disable</ImplicitUsings>
    <TreatWarningsAsErrors>true</TreatWarningsAsErrors>
    <Deterministic>true</Deterministic>
    <Optimize>true</Optimize>
    <EnableDefaultCompileItems>false</EnableDefaultCompileItems>
    <GenerateDocumentationFile>true</GenerateDocumentationFile>
    <!-- Generated members carry their FOM descriptions; one the FOM leaves undescribed is not an error here. -->
    <NoWarn>$(NoWarn);CS1591</NoWarn>
  </PropertyGroup>
  <ItemGroup>
    <Compile Include=\"gen/**/*.cs\" />
  </ItemGroup>
  <ItemGroup>
    <ProjectReference Include=\"${CMAKE_CURRENT_SOURCE_DIR}/Sen/Sen.csproj\" />
  </ItemGroup>
</Project>
"
)
set(_cs_hla_outputs ${_cs_artifacts}/bin/Sen.Hla/release_netstandard2.0/Sen.Hla.dll
                    ${_cs_artifacts}/bin/Sen.Hla/release_net8.0/Sen.Hla.dll
)
add_custom_command(
  OUTPUT ${_cs_hla_outputs}
  COMMAND ${_cs_env} ${DOTNET_EXEC} build ${_cs_hla_dir}/Sen.Hla.csproj -c Release --nologo -v minimal
          -p:ArtifactsPath=${_cs_artifacts}
  DEPENDS ${_cs_hla_dir}/gen/hla.stl.cs ${_cs_hla_dir}/Sen.Hla.csproj ${_cs_runtime_outputs}
  JOB_POOL sen_dotnet
  COMMENT "Building Sen.Hla for both target frameworks -> ${_cs_artifacts}"
  VERBATIM
)
add_custom_target(sen_cs_hla ALL DEPENDS ${_cs_hla_outputs})
add_dependencies(sen_cs_hla sen_cs)
set_target_properties(sen_cs_hla PROPERTIES FOLDER "bindings")
set_property(GLOBAL PROPERTY SEN_CS_HLA_PROJECT ${_cs_hla_dir}/Sen.Hla.csproj)
set_property(GLOBAL PROPERTY SEN_CS_HLA_OUTPUTS ${_cs_hla_outputs})
set_property(GLOBAL PROPERTY SEN_CS_HLA_TARGET sen_cs_hla)

# Installed for a project of one's own, which references them by path; sen-config.cmake tells sen_generate_cs where.
foreach(_framework netstandard2.0 net8.0)
  install(
    FILES ${_cs_artifacts}/bin/Sen/release_${_framework}/Sen.dll
          ${_cs_artifacts}/bin/Sen/release_${_framework}/Sen.pdb
          ${_cs_artifacts}/bin/Sen/release_${_framework}/Sen.xml
          ${_cs_artifacts}/bin/Sen.Util/release_${_framework}/Sen.Util.dll
          ${_cs_artifacts}/bin/Sen.Util/release_${_framework}/Sen.Util.pdb
          ${_cs_artifacts}/bin/Sen.Util/release_${_framework}/Sen.Util.xml
          ${_cs_artifacts}/bin/Sen.Hla/release_${_framework}/Sen.Hla.dll
          ${_cs_artifacts}/bin/Sen.Hla/release_${_framework}/Sen.Hla.pdb
          ${_cs_artifacts}/bin/Sen.Hla/release_${_framework}/Sen.Hla.xml
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/dotnet/${_framework}
  )
endforeach()

# The same files in the build tree, in the install's layout, so an example's project names the runtime as a project of
# one's own names the installed one: $(SenDotnet)/net8.0/Sen.dll.
set(_cs_staged ${CMAKE_BINARY_DIR}/dotnet)
set(_cs_staged_outputs)
set(_cs_staged_commands)
foreach(_framework netstandard2.0 net8.0)
  list(
    APPEND
    _cs_staged_commands
    COMMAND
    ${CMAKE_COMMAND}
    -E
    make_directory
    ${_cs_staged}/${_framework}
  )
  foreach(_assembly Sen Sen.Util Sen.Hla)
    foreach(_extension dll pdb xml)
      set(_file ${_assembly}/release_${_framework}/${_assembly}.${_extension})
      list(APPEND _cs_staged_outputs ${_cs_staged}/${_framework}/${_assembly}.${_extension})
      list(
        APPEND
        _cs_staged_commands
        COMMAND
        ${CMAKE_COMMAND}
        -E
        copy
        ${_cs_artifacts}/bin/${_file}
        ${_cs_staged}/${_framework}/${_assembly}.${_extension}
      )
    endforeach()
  endforeach()
endforeach()
add_custom_command(
  OUTPUT ${_cs_staged_outputs} ${_cs_staged_commands}
  DEPENDS ${_cs_runtime_outputs} ${_cs_util_outputs} ${_cs_hla_outputs}
  COMMENT "Staging the C# runtime in the install's layout -> ${_cs_staged}"
  VERBATIM
)
add_custom_target(sen_cs_staged ALL DEPENDS ${_cs_staged_outputs})
add_dependencies(
  sen_cs_staged
  sen_cs
  sen_cs_util
  sen_cs_hla
)
set_target_properties(sen_cs_staged PROPERTIES FOLDER "bindings")
set_property(GLOBAL PROPERTY SEN_CS_STAGED_RUNTIME ${_cs_staged})
set_property(GLOBAL PROPERTY SEN_CS_STAGED_OUTPUTS ${_cs_staged_outputs})

if(SEN_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

if(NOT SEN_BUILD_TESTS)
  return()
endif()

file(
  GLOB_RECURSE
  _cs_test_sources
  CONFIGURE_DEPENDS
  ${CMAKE_CURRENT_SOURCE_DIR}/Sen.Tests/*.cs
  ${CMAKE_CURRENT_SOURCE_DIR}/Sen.Tests/*.csproj
)

# The tests run over each target framework's build of the runtime in turn, on the net8.0 test host, so both loaders
# are exercised. Each builds into its own artifacts directory, because the test assembly's own path does not carry
# the target framework.
foreach(_framework net8.0 netstandard2.0)
  string(
    REPLACE "."
            ""
            _tag
            ${_framework}
  )
  set(_dir ${_cs_artifacts}/tests_${_tag})
  set(_dll ${_dir}/bin/Sen.Tests/release/Sen.Tests.dll)
  add_custom_command(
    OUTPUT ${_dll}
    COMMAND ${_cs_env} ${DOTNET_EXEC} build ${CMAKE_CURRENT_SOURCE_DIR}/Sen.Tests/Sen.Tests.csproj -c Release
            --nologo -v minimal -p:ArtifactsPath=${_dir} -p:SenFramework=${_framework}
    DEPENDS ${_cs_sources} ${_cs_test_sources}
    JOB_POOL sen_dotnet
    COMMENT "Building the C# runtime's tests over its ${_framework} build -> ${_dir}"
    VERBATIM
  )
  # In ALL, so the build ctest runs after has built what the test reads.
  add_custom_target(sen_cs_tests_${_tag} ALL DEPENDS ${_dll})
  set_target_properties(sen_cs_tests_${_tag} PROPERTIES FOLDER "bindings")

  add_sen_integration_test(
    sen_cs_test_${_tag}
    COMMAND
    ${_cs_env}
    ${DOTNET_EXEC}
    test
    ${CMAKE_CURRENT_SOURCE_DIR}/Sen.Tests/Sen.Tests.csproj
    -c
    Release
    --no-build
    --nologo
    -p:ArtifactsPath=${_dir}
    -p:SenFramework=${_framework}
    -v
    normal
    REQ_DEPS sen_cs_tests_${_tag} sen_c airfield
  )
  # dotnet test --no-build with no assembly finds no tests and passes; ctest reports the test Not Run instead.
  set_tests_properties(
    sen_cs_test_${_tag}
    PROPERTIES RUN_SERIAL
               TRUE
               TIMEOUT
               300
               REQUIRED_FILES
               ${_dll}
  )
  # The C library the tests load.
  append_test_env_modification(sen_cs_test_${_tag} "SEN_C_LIBRARY=set:$<TARGET_FILE:sen::c>")
  # The program that writes the recording the recording tests read, the one the C library's tests read.
  if(TARGET sen_c_recording_writer)
    add_dependencies(sen_cs_tests_${_tag} sen_c_recording_writer)
    append_test_env_modification(
      sen_cs_test_${_tag} "SEN_TEST_RECORDING_WRITER=set:$<TARGET_FILE:sen_c_recording_writer>"
    )
  endif()
endforeach()
