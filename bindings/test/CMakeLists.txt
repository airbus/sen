# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# The tests of the bindings.

# A check that configures the directory's project/ once for each case, at test time, through the script, which reads
# configure_case.cmake. It builds nothing, so it has no target to depend on, which add_sen_integration_test requires.
# Further arguments go to the script.
function(
  add_configure_check
  name
  script
  timeout
)
  add_test(
    NAME ${name}
    COMMAND
      ${CMAKE_COMMAND} -DSEN_SOURCE_DIR=${PROJECT_SOURCE_DIR} -DPROJECT=${CMAKE_CURRENT_SOURCE_DIR}/project
      -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work -DGENERATOR=${CMAKE_GENERATOR}
      -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM} ${ARGN} -P ${CMAKE_CURRENT_SOURCE_DIR}/${script}
  )
  set_tests_properties(
    ${name}
    PROPERTIES LABELS
               "integration"
               TIMEOUT
               ${timeout}
  )
  # As every test carries: a sanitizer lane refuses to certify while one test lacks its report path.
  add_sanitizer_options(${name})
endfunction()

add_subdirectory(coverage)
add_subdirectory(airfield)
add_subdirectory(harness)
add_subdirectory(public_symbols)
add_subdirectory(cs_package)
add_subdirectory(site_extension)

if(NOT SEN_BUILD_CS_BINDINGS OR NOT DOTNET_EXEC)
  return()
endif()

add_subdirectory(publishing)
add_subdirectory(writers)

# The kernel's own types as a C# package: the decoder of CustomTypeSpec is the generator's, like any other. The
# package goes under Sen.KernelTypes, because its own namespace would be Sen.Kernel, the runtime's kernel class.
set(_kernel_stl ${PROJECT_SOURCE_DIR}/libs/kernel/stl/sen/kernel)
sen_generate_cs(
  TARGET
  sen_kernel_types_cs
  ASSEMBLY
  Sen.KernelTypes
  BASE_PATH
  ${PROJECT_SOURCE_DIR}/libs/kernel
  STL_FILES
  ${_kernel_stl}/type_specs.stl
  ${_kernel_stl}/basic_types.stl
  ${_kernel_stl}/log.stl
  NAMESPACES
  sen.kernel=Sen.KernelTypes
)
set_target_properties(sen_kernel_types_cs PROPERTIES FOLDER "test")

# Compiled and not run: every construct the generator emits, which the acceptance models do not all reach.
sen_generate_cs(
  TARGET
  sen_kinds_cs
  ASSEMBLY
  Sen.TestKinds
  STL_FILES
  kinds/stl/kinds.stl
  CODEGEN_SETTINGS
  kinds/stl/codegen_settings.json
)
set_target_properties(sen_kinds_cs PROPERTIES FOLDER "test")

# The tests of the generated code, over each face of the runtime as the runtime's own tests run. The generated
# projects exist only in a configured tree, so the test project imports a file here that names them.
set(_model_tests ${PROJECT_SOURCE_DIR}/bindings/cs/Sen.Model.Tests)
set(_model_generated
    airfield_fom_cs
    airfield_cs
    hosting_cs
    sen_kernel_types_cs
    site_extension_cs
    test_writers_cs
)
# The glue libraries the tests link their models through, loaded at run time and so no build edge of the assemblies.
set(_model_glue
    airfield_fom_c
    airfield_c
    hosting_c
    site_extension_c
)
set(_model_references "<Project>\n  <ItemGroup>\n")
set(_model_generated_outputs)
foreach(_generated ${_model_generated})
  get_target_property(_project ${_generated} SEN_CS_PROJECT)
  get_target_property(_outputs ${_generated} SEN_CS_OUTPUTS)
  string(
    APPEND _model_references
    "    <ProjectReference Include=\"${_project}\" SetTargetFramework=\"TargetFramework=$(SenFramework)\" />\n"
  )
  list(APPEND _model_generated_outputs ${_outputs})
endforeach()
string(APPEND _model_references "  </ItemGroup>\n</Project>\n")
set(_model_references_file ${CMAKE_CURRENT_BINARY_DIR}/sen_model_references.props)
file(
  GENERATE
  OUTPUT ${_model_references_file}
  CONTENT "${_model_references}"
)

file(
  GLOB_RECURSE
  _model_test_sources
  CONFIGURE_DEPENDS
  ${_model_tests}/*.cs
  ${_model_tests}/*.csproj
)
get_property(_runtime_outputs GLOBAL PROPERTY SEN_CS_RUNTIME_OUTPUTS)
get_property(_util_outputs GLOBAL PROPERTY SEN_CS_UTIL_OUTPUTS)
set(_model_env
    ${CMAKE_COMMAND}
    -E
    env
    DOTNET_CLI_TELEMETRY_OPTOUT=1
    DOTNET_NOLOGO=1
)

# The harness's C# fleet in a process of its own, which the model tests start as they start `sen run`.
set(_host ${PROJECT_SOURCE_DIR}/bindings/cs/Sen.Harness.Host)
set(_host_dir ${CMAKE_CURRENT_BINARY_DIR}/sen_harness_host)
set(_host_dll ${_host_dir}/bin/Sen.Harness.Host/release/Sen.Harness.Host.dll)
file(
  GLOB_RECURSE
  _host_sources
  CONFIGURE_DEPENDS
  ${_host}/*.cs
  ${_host}/*.csproj
)
list(
  APPEND
  _host_sources
  ${_model_tests}/HarnessFleet.cs
  ${_model_tests}/HarnessExpected.cs
  ${_model_tests}/HarnessFleetDocument.cs
  ${_model_tests}/RunDocumentJson.cs
)
add_custom_command(
  OUTPUT ${_host_dll}
  COMMAND ${_model_env} ${DOTNET_EXEC} build ${_host}/Sen.Harness.Host.csproj -c Release --nologo -v minimal
          -p:ArtifactsPath=${_host_dir} -p:SenModelReferences=${_model_references_file}
  DEPENDS ${_host_sources}
          ${_runtime_outputs}
          ${_model_generated_outputs}
          ${_model_references_file}
  JOB_POOL sen_dotnet
  COMMENT "Building the harness's C# fleet host -> ${_host_dir}"
  VERBATIM
)
add_custom_target(sen_cs_harness_host DEPENDS ${_host_dll})
add_dependencies(
  sen_cs_harness_host
  sen_cs
  ${_model_generated}
  ${_model_glue}
)
set_target_properties(sen_cs_harness_host PROPERTIES FOLDER "bindings")

foreach(_face net8.0 netstandard2.0)
  string(
    REPLACE "."
            ""
            _tag
            ${_face}
  )
  set(_dir ${CMAKE_CURRENT_BINARY_DIR}/sen_model_tests_${_tag})
  set(_dll ${_dir}/bin/Sen.Model.Tests/release/Sen.Model.Tests.dll)
  add_custom_command(
    OUTPUT ${_dll}
    COMMAND
      ${_model_env} ${DOTNET_EXEC} build ${_model_tests}/Sen.Model.Tests.csproj -c Release --nologo -v minimal
      -p:ArtifactsPath=${_dir} -p:SenFramework=${_face} -p:SenModelReferences=${_model_references_file}
    DEPENDS ${_model_test_sources}
            ${_runtime_outputs}
            ${_util_outputs}
            ${_model_generated_outputs}
            ${_model_references_file}
    JOB_POOL sen_dotnet
    COMMENT "Building the tests of the generated C# over the ${_face} face -> ${_dir}"
    VERBATIM
  )
  # In ALL, so the build ctest runs after has built what the test reads.
  add_custom_target(sen_cs_model_tests_${_tag} ALL DEPENDS ${_dll})
  add_dependencies(
    sen_cs_model_tests_${_tag}
    sen_cs
    sen_cs_util
    sen_cs_harness_host
    ${_model_generated}
    ${_model_glue}
  )
  set_target_properties(sen_cs_model_tests_${_tag} PROPERTIES FOLDER "bindings")

  add_sen_integration_test(
    sen_cs_model_test_${_tag}
    COMMAND
    ${_model_env}
    ${DOTNET_EXEC}
    test
    ${_model_tests}/Sen.Model.Tests.csproj
    -c
    Release
    --no-build
    --nologo
    -p:ArtifactsPath=${_dir}
    -p:SenFramework=${_face}
    -p:SenModelReferences=${_model_references_file}
    -v
    normal
    REQ_DEPS sen_cs_model_tests_${_tag} sen_c airfield
             hosting
             harness
             test_writers
             harness_checker
             cli_sen
             cli_run
             ether
             sen_cs_harness_host
  )
  # Room for the harness's two-process runs beside the other tests; each bounds its own waits. With no assembly,
  # dotnet test --no-build finds no tests and passes; ctest reports the test Not Run instead.
  set_tests_properties(
    sen_cs_model_test_${_tag}
    PROPERTIES RUN_SERIAL
               TRUE
               TIMEOUT
               600
               REQUIRED_FILES
               "${_dll};${_host_dll}"
  )
  append_test_env_modification(
    sen_cs_model_test_${_tag}
    "SEN_C_LIBRARY=set:$<TARGET_FILE:sen::c>"
    "SEN_TEST_AIRFIELD=set:$<TARGET_FILE_DIR:airfield>/airfield"
    "SEN_TEST_HARNESS=set:$<TARGET_FILE_DIR:harness>/harness"
    "SEN_TEST_WRITERS=set:$<TARGET_FILE_DIR:test_writers>/test_writers"
  )
  # The fleet's own `sen run`, the checker that reads both documents, and the transport between the two processes.
  append_test_env_modification(
    sen_cs_model_test_${_tag}
    "SEN_BINARY=set:$<TARGET_FILE:sen::cli_sen>"
    "SEN_HARNESS_CHECKER=set:$<TARGET_FILE:harness_checker>"
    "SEN_TEST_ETHER=set:$<TARGET_FILE_DIR:ether>/ether"
    "SEN_HARNESS_HOST=set:${_host_dll}"
  )
endforeach()

# The runtime's netstandard2.0 face under Mono, which Unity's own runtime is a fork of: a scenario Roslyn builds and
# a one-line entry mcs compiles beside it, since mcs cannot read the runtime's span properties.
find_program(MONO_EXEC NAMES mono)
find_program(MCS_EXEC NAMES mcs)
set(_mono_facade "")
if(MONO_EXEC)
  # The facade of the same Mono, from where that Mono is installed; not cached, so it follows MONO_EXEC.
  get_filename_component(_mono_prefix ${MONO_EXEC} REALPATH)
  get_filename_component(_mono_prefix ${_mono_prefix} DIRECTORY)
  get_filename_component(_mono_prefix ${_mono_prefix} DIRECTORY)
  set(_mono_facade ${_mono_prefix}/lib/mono/4.5/Facades/netstandard.dll)
endif()
if(NOT MONO_EXEC
   OR NOT MCS_EXEC
   OR NOT EXISTS "${_mono_facade}"
)
  message(STATUS "C# bindings: mono, mcs or Mono's netstandard facade not found; no Mono scenario")
else()
  set(_scenario ${PROJECT_SOURCE_DIR}/bindings/cs/Sen.Mono.Scenario)
  set(_scenario_dir ${CMAKE_CURRENT_BINARY_DIR}/sen_mono_scenario)
  set(_scenario_out ${_scenario_dir}/bin/Sen.Mono.Scenario/release)
  set(_scenario_exe ${_scenario_out}/ScenarioHost.exe)
  file(
    GLOB_RECURSE
    _scenario_sources
    CONFIGURE_DEPENDS
    ${_scenario}/*.cs
    ${_scenario}/*.csproj
  )
  list(
    APPEND
    _scenario_sources
    ${_model_tests}/HarnessFleet.cs
    ${_model_tests}/HarnessExpected.cs
  )
  add_custom_command(
    OUTPUT ${_scenario_exe}
    COMMAND ${_model_env} ${DOTNET_EXEC} build ${_scenario}/Sen.Mono.Scenario.csproj -c Release --nologo -v
            minimal -p:ArtifactsPath=${_scenario_dir} -p:SenModelReferences=${_model_references_file}
    COMMAND ${MCS_EXEC} -optimize+ -target:exe -out:${_scenario_exe} -r:${_mono_facade}
            -r:${_scenario_out}/Sen.Mono.Scenario.dll ${_scenario}/MonoStub.cs
    DEPENDS ${_scenario_sources}
            ${_runtime_outputs}
            ${_model_generated_outputs}
            ${_model_references_file}
    JOB_POOL sen_dotnet
    COMMENT "Building the Mono scenario -> ${_scenario_out}"
    VERBATIM
  )
  add_custom_target(sen_cs_mono_scenario ALL DEPENDS ${_scenario_exe})
  add_dependencies(
    sen_cs_mono_scenario
    sen_cs
    ${_model_generated}
    ${_model_glue}
  )
  set_target_properties(sen_cs_mono_scenario PROPERTIES FOLDER "bindings")

  add_sen_integration_test(
    sen_cs_mono_test
    COMMAND
    ${MONO_EXEC}
    ${_scenario_exe}
    REQ_DEPS sen_cs_mono_scenario sen_c airfield harness
  )
  set_tests_properties(
    sen_cs_mono_test
    PROPERTIES RUN_SERIAL
               TRUE
               TIMEOUT
               300
  )
  append_test_env_modification(
    sen_cs_mono_test
    "SEN_C_LIBRARY=set:$<TARGET_FILE:sen::c>"
    "SEN_TEST_AIRFIELD=set:$<TARGET_FILE_DIR:airfield>/airfield"
    "SEN_TEST_HARNESS=set:$<TARGET_FILE_DIR:harness>/harness"
  )
endif()
