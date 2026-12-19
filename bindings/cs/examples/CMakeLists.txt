# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# The C# examples. Each one is a program to build, run and read, and a test that runs it and reads what it prints.

# sen_cs_example(<folder> PROJECT <name> [MODELS <sen_generate_cs target>...] [PACKAGES <package target>...]
#                [PEER <configuration>] [RECORD <configuration>] [TERM]
#                [SERVICE_GET <path> SERVICE_UNTIL <text>])
# Builds <folder>/<name>.csproj as a user's own project is built: the runtime from $(SenDotnet), staged in the install's
# layout, and the first model's project from $(SenModelProject), which brings the models it references. An example
# that reads only by name has no model. Each model's
# project is also given by its assembly's name, dots dropped, as $(SenHlaFomProject) is HlaFom's, for an example whose
# models do not reference each other. PACKAGES are the Sen packages the example loads when it runs: the ones its YAML
# imports and the ones whose glue its models link. PEER names a configuration that `sen run` runs beside the example:
# the test starts and stops it. RECORD names one that `sen run` runs for a few seconds before the example, to make the
# recording it reads: the test runs both in a directory of their own. TERM is the thermostat's: run_with_term.py runs it
# until it is stopped and types into `sen term` the commands of its page, which the script holds. SERVICE_GET and
# SERVICE_UNTIL are for a web service: run_service.py asks the path until the answer holds the text, then stops it.
function(sen_cs_example folder)
  cmake_parse_arguments(
    _arg
    "TERM"
    "PROJECT;PEER;RECORD;SERVICE_GET;SERVICE_UNTIL"
    "MODELS;PACKAGES"
    ${ARGN}
  )
  set(_source ${CMAKE_CURRENT_SOURCE_DIR}/${folder})
  set(_dir ${CMAKE_CURRENT_BINARY_DIR}/${folder})
  set(_dll ${_dir}/bin/${_arg_PROJECT}/release/${_arg_PROJECT}.dll)

  set(_model_outputs)
  foreach(_model ${_arg_MODELS})
    get_target_property(_outputs ${_model} SEN_CS_OUTPUTS)
    list(APPEND _model_outputs ${_outputs})
  endforeach()
  set(_model_project)
  if(_arg_MODELS)
    list(
      GET
      _arg_MODELS
      0
      _model
    )
    get_target_property(_model_project ${_model} SEN_CS_PROJECT)
  endif()
  set(_model_projects)
  foreach(_each ${_arg_MODELS})
    get_target_property(_each_project ${_each} SEN_CS_PROJECT)
    get_filename_component(_each_name ${_each_project} NAME_WLE)
    string(
      REPLACE "."
              ""
              _each_name
              "${_each_name}"
    )
    list(APPEND _model_projects -p:Sen${_each_name}Project=${_each_project})
  endforeach()
  get_property(_staged GLOBAL PROPERTY SEN_CS_STAGED_RUNTIME)
  get_property(_runtime_deps GLOBAL PROPERTY SEN_CS_STAGED_OUTPUTS)

  file(
    GLOB
    _sources
    CONFIGURE_DEPENDS
    ${_source}/*.cs
    ${_source}/*.csproj
    ${_source}/*.props
    ${_source}/*.yaml
  )
  add_custom_command(
    OUTPUT ${_dll}
    COMMAND
      ${CMAKE_COMMAND} -E env DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 ${DOTNET_EXEC} build
      ${_source}/${_arg_PROJECT}.csproj -c Release --nologo -v minimal -p:ArtifactsPath=${_dir}
      -p:SenDotnet=${_staged} -p:SenModelProject=${_model_project} ${_model_projects}
      -p:TreatWarningsAsErrors=true
    DEPENDS ${_sources} ${_runtime_deps} ${_model_outputs}
    JOB_POOL sen_dotnet
    COMMENT "Building the C# example ${folder} -> ${_dir}"
    VERBATIM
  )
  set(_glue)
  foreach(_package ${_arg_PACKAGES})
    if(TARGET ${_package}_c)
      list(APPEND _glue ${_package}_c)
    endif()
  endforeach()
  add_custom_target(sen_cs_example_${folder} ALL DEPENDS ${_dll})
  add_dependencies(
    sen_cs_example_${folder}
    sen_cs
    sen_cs_staged
    sen_c
    ${_arg_MODELS}
    ${_arg_PACKAGES}
    ${_glue}
  )
  set_target_properties(sen_cs_example_${folder} PROPERTIES FOLDER "examples")

  if(NOT SEN_BUILD_TESTS)
    return()
  endif()

  # The example as a reader runs it: the native libraries are found on the platform's search path.
  set(_check
      ${CMAKE_COMMAND}
      -DDOTNET=${DOTNET_EXEC}
      -DDLL=${_dll}
      -DEXPECTED=${_source}/expected.txt
      -P
      ${CMAKE_CURRENT_SOURCE_DIR}/run_example.cmake
  )
  if(_arg_TERM)
    # The thermostat runs until it is stopped. run_with_term.py starts it, types its page's commands into a kernel
    # started with the configuration of `sen term`, through the term's own test harness, then stops it as Ctrl+C would.
    if(NOT TARGET term)
      message(STATUS "sen_cs_example: no term component in this build, so ${folder} is built and not run")
      return()
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_sen_integration_test(
      sen_cs_example_${folder}_runs
      COMMAND
      ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/run_with_term.py
      --cli-run
      $<TARGET_FILE:sen::cli_run>
      --term-config
      ${PROJECT_SOURCE_DIR}/apps/cli_run/builtin_configs/term.yaml
      --harness
      ${PROJECT_SOURCE_DIR}/components/term/test/integration
      --
      ${DOTNET_EXEC}
      ${_dll}
      REQ_COMPONENTS ether term REQ_DEPS sen_cs_example_${folder} cli_run
    )
  elseif(_arg_SERVICE_GET)
    # A web service: run_service.py asks it over HTTP, then stops it as a service manager does. A PEER runs beside it.
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(_peer)
    set(_requires REQ_DEPS sen_cs_example_${folder})
    if(_arg_PEER)
      set(_peer
          --cli-run
          $<TARGET_FILE:sen::cli_run>
          --peer
          ${_source}/${_arg_PEER}
      )
      set(_requires
          REQ_COMPONENTS
          ether
          REQ_DEPS
          sen_cs_example_${folder}
          cli_run
      )
    endif()
    add_sen_integration_test(
      sen_cs_example_${folder}_runs
      COMMAND
      ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/run_service.py
      ${_peer}
      --get
      ${_arg_SERVICE_GET}
      --until
      ${_arg_SERVICE_UNTIL}
      --expected
      ${_source}/expected.txt
      --
      ${DOTNET_EXEC}
      ${_dll}
      ${_requires}
    )
  elseif(_arg_RECORD)
    # The recording is made first: the configuration runs for a few seconds, is stopped, and the example runs after it.
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_sen_integration_test(
      sen_cs_example_${folder}_runs
      COMMAND
      ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/run_with_peer.py
      --cli-run
      $<TARGET_FILE:sen::cli_run>
      --peer
      ${_source}/${_arg_RECORD}
      --before
      6
      --
      ${_check}
      REQ_COMPONENTS recorder replayer REQ_DEPS sen_cs_example_${folder} cli_run
    )
  elseif(_arg_PEER)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_sen_integration_test(
      sen_cs_example_${folder}_runs
      COMMAND
      ${Python3_EXECUTABLE}
      ${CMAKE_CURRENT_SOURCE_DIR}/run_with_peer.py
      --cli-run
      $<TARGET_FILE:sen::cli_run>
      --peer
      ${_source}/${_arg_PEER}
      --
      ${_check}
      REQ_COMPONENTS ether REQ_DEPS sen_cs_example_${folder} cli_run
    )
  else()
    add_sen_integration_test(sen_cs_example_${folder}_runs COMMAND ${_check} REQ_DEPS sen_cs_example_${folder})
  endif()
  set_tests_properties(
    sen_cs_example_${folder}_runs
    PROPERTIES RUN_SERIAL
               TRUE
               TIMEOUT
               180
  )
  if(WIN32)
    append_test_env_modification(
      sen_cs_example_${folder}_runs "PATH=path_list_prepend:$<TARGET_FILE_DIR:sen::c>"
    )
  else()
    append_test_env_modification(
      sen_cs_example_${folder}_runs "LD_LIBRARY_PATH=path_list_prepend:$<TARGET_FILE_DIR:sen::c>"
    )
  endif()
endfunction()

# The examples use the packages of Sen's examples: the shared models and their C++ sides, the FOM, and two tutorials'.
if(NOT TARGET counter_model)
  return()
endif()

set(_packages ${PROJECT_SOURCE_DIR}/examples/packages)

# The RPR, NETN and Link 16 FOM in C#, from the same inputs as Sen's hla_fom package, for Tutorial 6 and the example
# models that extend its classes.
if(TARGET hla_fom AND TARGET aircrafts)
  sen_generate_cs(
    TARGET
    hla_fom_cs
    ASSEMBLY
    HlaFom
    BASE_PATH
    ${_packages}/hla_fom
    HLA_FOM_DIRS
    ${_packages}/hla_fom/rpr
    ${_packages}/hla_fom/netn
    ${_packages}/hla_fom/link16
    HLA_MAPPINGS_FILE
    ${_packages}/hla_fom/base_mappings.xml
    PACKAGE
    hla_fom
  )
  set_target_properties(hla_fom_cs hla_fom_c PROPERTIES FOLDER "examples")

  sen_cs_example(
    rpr_aircraft
    PROJECT
    RprAircraft
    MODELS
    hla_fom_cs
    PACKAGES
    hla_fom
    aircrafts
    PEER
    cpp_side.yaml
  )

  # The radar: Sen's aircraft model in C#, so a C# class implements it as DummyAircraftImpl does in C++, and the
  # radar's model of its own. The program's project references the radar's model, which brings the aircraft's and the
  # FOM's.
  sen_generate_cs(
    TARGET
    aircrafts_cs
    ASSEMBLY
    Aircrafts
    BASE_PATH
    ${_packages}/aircrafts
    STL_FILES
    ${_packages}/aircrafts/stl/dummy_aircraft.stl
    IMPORT_PATHS
    ${_packages}/hla_fom
    REFERENCES
    hla_fom_cs
    PACKAGE
    aircrafts
  )
  add_sen_cs_package(
    TARGET
    sensors
    STL_FILES
    radar/sensors.stl
    DEPS
    aircrafts
  )
  set_target_properties(
    aircrafts_cs
    aircrafts_c
    sensors
    sensors_cs
    sensors_c
    PROPERTIES FOLDER "examples"
  )
  sen_cs_example(
    radar
    PROJECT
    CoastRadar
    MODELS
    sensors_cs
    aircrafts_cs
    hla_fom_cs
    PACKAGES
    sensors
    aircrafts
    hla_fom
    PEER
    cpp_side.yaml
  )
endif()

# The replay: Sen's replayer driven from C#. Its C# is generated from its STL and from the db types it imports. The
# program links the replayer's glue: the replayer, loaded as a component, gives the kernel its classes only with its
# objects, and a subscription names its class before then.
if(TARGET hla_fom_cs
   AND TARGET replayer
   AND TARGET recorder
)
  sen_generate_cs(
    TARGET
    db_types_cs
    ASSEMBLY
    DbTypes
    BASE_PATH
    ${PROJECT_SOURCE_DIR}/libs/db
    STL_FILES
    ${PROJECT_SOURCE_DIR}/libs/db/stl/sen/db/basic_types.stl
  )
  sen_generate_cs(
    TARGET
    replayer_cs
    ASSEMBLY
    ReplayerModel
    BASE_PATH
    ${PROJECT_SOURCE_DIR}/components/replayer
    STL_FILES
    ${PROJECT_SOURCE_DIR}/components/replayer/stl/sen/components/replayer/replayer.stl
    IMPORT_PATHS
    ${PROJECT_SOURCE_DIR}/libs/db
    REFERENCES
    db_types_cs
    PACKAGE
    replayer
  )
  set_target_properties(db_types_cs replayer_cs replayer_c PROPERTIES FOLDER "examples")
  sen_cs_example(
    replay
    PROJECT
    ReplayReader
    MODELS
    replayer_cs
    hla_fom_cs
    PACKAGES
    replayer
    recorder
    hla_fom
    aircrafts
    RECORD
    record.yaml
  )
endif()

# A recording read with no kernel: by name, so with no model, the types coming from the recording itself.
if(TARGET recorder
   AND TARGET hla_fom
   AND TARGET aircrafts
)
  sen_cs_example(
    recording
    PROJECT
    RecordingReader
    PACKAGES
    recorder
    hla_fom
    aircrafts
    RECORD
    record.yaml
  )
endif()

if(TARGET hla_fom_cs AND TARGET terrain_server)
  sen_generate_cs(
    TARGET
    terrain_server_cs
    ASSEMBLY
    TerrainServer
    BASE_PATH
    ${_packages}/terrain_server
    STL_FILES
    ${_packages}/terrain_server/stl/basic_types.stl
    ${_packages}/terrain_server/stl/terrain_server.stl
    ${_packages}/terrain_server/stl/terrain_client.stl
    IMPORT_PATHS
    ${_packages}/hla_fom
    REFERENCES
    hla_fom_cs
    PACKAGE
    terrain_server
  )
  set_target_properties(terrain_server_cs terrain_server_c PROPERTIES FOLDER "examples")
  sen_cs_example(
    terrain
    PROJECT
    TerrainInCSharp
    MODELS
    terrain_server_cs
    hla_fom_cs
    PACKAGES
    terrain_server
    hla_fom
  )
endif()

if(TARGET hla_fom_cs AND TARGET weather_server)
  sen_generate_cs(
    TARGET
    weather_server_cs
    ASSEMBLY
    WeatherServer
    BASE_PATH
    ${_packages}/weather_server
    STL_FILES
    ${_packages}/weather_server/stl/weather_server.stl
    IMPORT_PATHS
    ${_packages}/hla_fom
    REFERENCES
    hla_fom_cs
    PACKAGE
    weather_server
  )
  set_target_properties(weather_server_cs weather_server_c PROPERTIES FOLDER "examples")
  sen_cs_example(
    weather
    PROJECT
    WeatherClient
    MODELS
    weather_server_cs
    hla_fom_cs
    PACKAGES
    weather_server
    hla_fom
  )
endif()

# The examples on the shared models of examples/packages. Each model's C# is made once here, as a project of one's own
# makes it in its CMake; each example's project is the one a user writes.
add_sen_cs_package(
  PACKAGE
  counter_model
  ASSEMBLY
  CounterModel
)
add_sen_cs_package(
  PACKAGE
  calculator_model
  ASSEMBLY
  CalculatorModel
)
add_sen_cs_package(
  PACKAGE
  school_model
  ASSEMBLY
  SchoolModel
)

sen_cs_example(
  first_program
  PROJECT
  FirstProgram
  MODELS
  counter_model_cs
  PACKAGES
  counter_model
  counter_cpp
)

# A model of the example's own: add_sen_cs_package builds its package from its STL file, as a project of one's own does.
add_sen_cs_package(
  TARGET
  heating
  STL_FILES
  thermostat/heating.stl
)
set_target_properties(heating heating_cs heating_c PROPERTIES FOLDER "examples")
sen_cs_example(
  thermostat
  PROJECT
  Thermostat
  MODELS
  heating_cs
  PACKAGES
  heating
  TERM
)

sen_cs_example(
  print_counters
  PROJECT
  PrintCounters
  MODELS
  counter_model_cs
  PACKAGES
  counter_model
  counter_cpp
  PEER
  cpp_side.yaml
)

sen_cs_example(
  calls_and_events
  PROJECT
  CallsAndEvents
  MODELS
  calculator_model_cs
  PACKAGES
  calculator_model
  calculator_cpp
  PEER
  cpp_side.yaml
)

sen_cs_example(
  ask_the_owner
  PROJECT
  AskTheOwner
  MODELS
  counter_model_cs
  PACKAGES
  counter_model
  counter_cpp
  PEER
  cpp_side.yaml
)

sen_cs_example(
  deferred_methods
  PROJECT
  DeferredMethods
  MODELS
  calculator_model_cs
  PACKAGES
  calculator_model
  calculator_cpp
  PEER
  cpp_side.yaml
)

sen_cs_example(
  built_from_yaml
  PROJECT
  BuiltFromYaml
  MODELS
  counter_model_cs
  PACKAGES
  counter_model
  counter_cpp
)

sen_cs_example(
  classrooms
  PROJECT
  Classrooms
  MODELS
  school_model_cs
  PACKAGES
  school_model
  school_cpp
  PEER
  cpp_side.yaml
)

sen_cs_example(
  counter_service
  PROJECT
  CounterService
  MODELS
  counter_model_cs
  PACKAGES
  counter_model
  counter_cpp
  PEER
  cpp_side.yaml
  SERVICE_GET
  /counters
  SERVICE_UNTIL
  myCounter
)

# Sen's Conan test package builds Tutorial 1's program and the thermostat against an installed Sen, from copies of their
# folders and of Tutorial 1's model.
if(SEN_BUILD_TESTS)
  set(_test_package ${PROJECT_SOURCE_DIR}/.conan/test_packages/package/package_functions)
  set(_copies
      ${_test_package}/add_sen_cs_package/print_counters ${_test_package}/add_sen_cs_package/counter_model
      ${_test_package}/add_sen_cs_package_target/thermostat
  )
  set(_originals ${CMAKE_CURRENT_SOURCE_DIR}/print_counters ${_packages}/counter_model
                 ${CMAKE_CURRENT_SOURCE_DIR}/thermostat
  )
  string(
    REPLACE ";"
            "|"
            _copies
            "${_copies}"
  )
  string(
    REPLACE ";"
            "|"
            _originals
            "${_originals}"
  )
  add_test(NAME sen_cs_example_copies_match
           COMMAND ${CMAKE_COMMAND} -DCOPIES=${_copies} -DORIGINALS=${_originals} -P
                   ${CMAKE_CURRENT_SOURCE_DIR}/copies_match.cmake
  )
endif()
