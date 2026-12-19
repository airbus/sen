# === sen_package_utils.cmake ==========================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

include_guard()

get_filename_component(SEN_CMAKE_TEMPLATES_DIR "${CMAKE_CURRENT_LIST_DIR}/../templates" ABSOLUTE)

# Creates a Sen package: a SHARED library that combines user-written sources with code
# generated from STL or HLA FOM files, and registers the result with the Sen runtime.
# The produced target can be loaded at runtime by sen and participates in the type system.
#
# add_sen_package(
#   TARGET <name>
#     Name of the CMake target to create.
#
#   [MAINTAINER <name>]
#     Person or team responsible for this package. Defaults to "unknown".
#     Note: AUTHOR is a deprecated alias for MAINTAINER.
#
#   [DESCRIPTION <text>]
#     Human-readable description embedded in the package metadata.
#
#   [VERSION <version>]
#     Package version string. Defaults to the CMake project version.
#
#   [BASE_PATH <path>]
#     Root directory used to compute relative paths for generated files and
#     interface resolution. Defaults to CMAKE_CURRENT_SOURCE_DIR.
#
#   [EXPORT_NAME <name>]
#     Name under which the package is registered with the Sen runtime.
#     Defaults to TARGET.
#
#   [SCHEMA_PATH <path>]
#     Directory where the JSON schema describing the package's YAML configuration
#     will be written. Defaults to ${PROJECT_SOURCE_DIR}/schemas.
#
#   [GEN_HDR_FILES <variable>]
#     Output variable. Receives the list of header files produced by code
#     generation, useful for adding them to IDE source groups.
#
#   [CODEGEN_SETTINGS <file>]
#     Path to a settings file forwarded to the code generator (cli_gen).
#
#   [HLA_OUTPUT_DIR <path>]
#     Subdirectory within the generated output directory for HLA-derived files.
#     Only relevant when HLA_FOM_DIRS is used.
#
#   [SOURCES <files...>]
#     C++ source files implementing the package logic.
#
#   [DEPS <targets...>]
#     Public dependencies. Linked with PUBLIC linkage; their exported Sen types
#     are re-exported by this package.
#
#   [PRIVATE_DEPS <targets...>]
#     Private dependencies. Linked with PRIVATE linkage; not visible to consumers.
#
#   [STL_FILES <files...>]
#     Sen Type Language (.stl) files from which C++ code is generated.
#     Mutually exclusive with HLA_FOM_DIRS.
#
#   [HLA_FOM_DIRS <dirs...>]
#     Directories containing HLA FOM XML files from which C++ code is generated.
#     Mutually exclusive with STL_FILES.
#
#   [HLA_MAPPINGS_FILE <files...>]
#   [HLA_EXTENSIONS_FILE <files...>]
#     HLA mapping files that customise FOM-to-C++ translation.
#     Requires HLA_FOM_DIRS.
#
#   [EXPORTED_CLASSES <names...>]
#     Explicit list of class names (within the package namespace) to register
#     with the Sen runtime. If omitted, the list is derived automatically by
#     scanning SOURCES for SEN_EXPORT_CLASS() macros.
#
#   [IS_COMPONENT]
#     Mark this package as a Sen component. Enables component-specific code
#     generation (e.g. embedding the component name in the schema).
#
#   [EXPORT_INTERFACES]
#     Export the package's interface paths (BASE_PATH, STL_FILES, the HLA
#     properties and SEN_IMPORT_DIRS) to consumers. Pass it only when the package
#     also installs those .stl files under interfaces/ and ships a
#     <name>_interfaces-config.cmake. Exported without that,
#     get_external_interfaces() builds a path that was never installed and stops
#     the consumer's configure.
#
#   [NO_SCHEMA]
#     Skip JSON schema generation. Use this when the package has no YAML
#     configuration interface or when schema generation is handled elsewhere.
#
#   [PUBLIC_SYMBOLS]
#     Export generated code symbols with public visibility. Required when the
#     generated headers are consumed by Python bindings or other shared libraries
#     that need to resolve the symbols at link time, and by the package's C# glue,
#     which sen_generate_cs refuses to build without it.
#
#   [TEST_TARGET <name>]
#     If set, also creates a STATIC library with this name. It links the same
#     sources as TARGET but exposes internal symbols, making them accessible
#     from unit tests without needing a shared-library boundary.
# Compiles a target's build provenance into one generated source, so a commit changes one object
# per target rather than every object that includes component.h.
function(sen_add_build_info _target _name)
  get_git_head_revision(_git_ref_spec _git_hash ALLOW_LOOKING_ABOVE_CMAKE_SOURCE_DIR)
  git_local_changes(_git_status)
  get_git_commit_date(_git_commit_date)

  set(_out "${CMAKE_CURRENT_BINARY_DIR}/${_name}_build_info.cpp")
  configure_file("${SEN_CMAKE_TEMPLATES_DIR}/build_info.cpp.in" "${_out}" @ONLY)
  target_sources(${_target} PRIVATE "${_out}")
  sen_skip_linting("${_out}")
endfunction()

function(add_sen_package)

  set(_options
      IS_COMPONENT
      NO_SCHEMA
      PUBLIC_SYMBOLS
      EXPORT_INTERFACES
  )

  set(_one_value_args
      TARGET
      AUTHOR # AUTHOR is deprecated, please use MAINTAINER instead
      MAINTAINER
      DESCRIPTION
      VERSION
      BASE_PATH
      EXPORT_NAME
      SCHEMA_PATH
      GEN_HDR_FILES
      CODEGEN_SETTINGS
      HLA_OUTPUT_DIR
      TEST_TARGET
  )

  set(_multi_value_args
      SOURCES
      DEPS
      PRIVATE_DEPS
      STL_FILES
      HLA_FOM_DIRS
      HLA_MAPPINGS_FILE
      HLA_EXTENSIONS_FILE
      EXPORTED_CLASSES
  )

  cmake_parse_arguments(
    _arg
    "${_options}"
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )

  if(NOT _arg_TARGET)
    message(FATAL_ERROR "add_sen_package: no TARGET set")
  endif()

  if(NOT _arg_MAINTAINER AND NOT _arg_AUTHOR)
    set(_arg_MAINTAINER "unknown")
  elseif(_arg_AUTHOR AND NOT _arg_MAINTAINER)
    set(_arg_MAINTAINER "${_arg_AUTHOR}")
    message(
      DEPRECATION "${_arg_TARGET} uses still the deprecated AUTHOR argument, please use MAINTAINER instead."
    )
  endif()

  if(NOT _arg_VERSION)
    set(_arg_VERSION ${CMAKE_PROJECT_VERSION})
  endif()

  if(NOT _arg_EXPORT_NAME)
    set(_arg_EXPORT_NAME ${_arg_TARGET})
  endif()

  set(_schema_path ${PROJECT_SOURCE_DIR}/schemas)
  if(_arg_SCHEMA_PATH)
    set(_schema_path ${_arg_SCHEMA_PATH})
  endif()

  if(_arg_BASE_PATH)
    get_filename_component(_abs_base_path ${_arg_BASE_PATH} ABSOLUTE)
  else()
    set(_abs_base_path ${CMAKE_CURRENT_SOURCE_DIR})
  endif()

  if(_arg_IS_COMPONENT)
    set(_component_name ${_arg_TARGET})
    # Declaring a component and forgetting sen_internal_configure_component() left it out of
    # SEN_INTERNAL_COMPONENT_TARGETS and so out of coverage, silently. Two of them had drifted that
    # way. Recording the declaration here lets the check at the end of the root CMakeLists notice.
    # Only the ones under components/: a test fixture that declares IS_COMPONENT is not something
    # coverage reports on.
    if(CMAKE_CURRENT_SOURCE_DIR MATCHES "^${PROJECT_SOURCE_DIR}/components/")
      set_property(GLOBAL APPEND PROPERTY SEN_INTERNAL_DECLARED_COMPONENTS ${_arg_TARGET})
    endif()
  endif()

  set(_make_classes_visible NO)
  if(_arg_PUBLIC_SYMBOLS)
    set(_make_classes_visible YES)
  endif()

  set(_target_to_compile ${_arg_TARGET})
  set(_target_type SHARED)
  if(_arg_TEST_TARGET)
    set(_target_to_compile ${_arg_TARGET}_obj)
    set(_target_type OBJECT)
  endif()

  # output dir for the generated files
  set(_output_dir ${CMAKE_CURRENT_BINARY_DIR}/${_arg_TARGET}_generated)

  source_group("sources" FILES ${_arg_SOURCES})

  add_library(${_target_to_compile} ${_target_type} ${_arg_SOURCES})
  sen_configure_target(${_target_to_compile})
  set_target_properties(
    ${_target_to_compile} PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES
  )

  # These do not change between commits, so they cost nothing on a command line.
  target_compile_definitions(
    ${_target_to_compile}
    PRIVATE SEN_TARGET_NAME="${_arg_TARGET}"
            SEN_TARGET_MAINTAINER="${_arg_MAINTAINER}"
            SEN_TARGET_DESCRIPTION="${_arg_DESCRIPTION}"
            SEN_TARGET_VERSION="${_arg_VERSION}"
            SEN_COMPILER_STRING="${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}"
  )

  # The git values change every commit, so one generated source per target carries them instead
  # of every compile line. Every package gets one: component.h is public and a wrong guess about
  # who calls the accessors is a link error.
  sen_add_build_info(${_target_to_compile} ${_arg_TARGET})

  # link the target to sen::kernel and sen::core
  target_link_libraries(${_target_to_compile} PUBLIC sen::kernel)

  # spdlog is private to the kernel, so a package that includes spdlog's headers to use a logger has
  # no path to them. Linking it here means the author writes no cmake for it.
  if(TARGET spdlog::spdlog)
    target_link_libraries(${_target_to_compile} PRIVATE spdlog::spdlog)
  endif()

  # set vars needed for the schemas (_exported_classes and _schema_file)
  if(NOT _arg_NO_SCHEMA)
    sen_collect_export_args(
      TARGET
      ${_target_to_compile}
      EXPORT_NAME
      ${_arg_EXPORT_NAME}
      USER_EXPORTED_CLASSES
      ${_arg_EXPORTED_CLASSES}
      SOURCES
      ${_arg_SOURCES}
      EXPORT_CLASSES
      _exported_classes
    )
    set(_schema_file ${_schema_path}/${_arg_TARGET}.json)
    set_property(TARGET ${_target_to_compile} PROPERTY SCHEMA ${_schema_file})
  endif()

  # generate code if needed
  if(_arg_STL_FILES OR _arg_HLA_FOM_DIRS)
    add_library(${_arg_TARGET}_gen OBJECT)
    sen_configure_target(${_arg_TARGET}_gen)
    set_target_properties(
      ${_arg_TARGET}_gen PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES
    )

    if(_arg_STL_FILES)
      sen_generate_cpp(
        TARGET ${_arg_TARGET}_gen
        OUTPUT_DIR ${_output_dir}
        BASE_PATH ${_arg_BASE_PATH}
        STL_FILES ${_arg_STL_FILES}
        CODEGEN_SETTINGS ${_arg_CODEGEN_SETTINGS}
        SCHEMA_FILE ${_schema_file}
        SCHEMA_COMPONENT_NAME ${_component_name} SCHEMA_CLASSES ${_exported_classes}
        GEN_HDR_FILES _gen_hdr_files VISIBLE_CLASSES ${_make_classes_visible}
      )
    else()
      sen_generate_cpp(
        TARGET ${_arg_TARGET}_gen
        OUTPUT_DIR ${_output_dir}
        HLA_OUTPUT_DIR ${_arg_HLA_OUTPUT_DIR}
        BASE_PATH ${_arg_BASE_PATH}
        HLA_FOM_DIRS ${_arg_HLA_FOM_DIRS}
        HLA_MAPPINGS_FILE ${_arg_HLA_MAPPINGS_FILE}
        HLA_EXTENSIONS_FILE ${_arg_HLA_EXTENSIONS_FILE}
        CODEGEN_SETTINGS ${_arg_CODEGEN_SETTINGS}
        SCHEMA_FILE ${_schema_file} SCHEMA_CLASSES ${_exported_classes}
        GEN_HDR_FILES _gen_hdr_files VISIBLE_CLASSES ${_make_classes_visible}
      )
    endif()

    # Supply the dependencies needed to compile the generated sources.
    sen_add_dependencies(
      ${_arg_TARGET}_gen
      PRIVATE
      ${_arg_DEPS}
      ${_arg_PRIVATE_DEPS}
    )
    # User sources include generated headers. Keep that ordering even when they compile in
    # a separate object target; the final libraries consume each object collection directly.
    add_dependencies(${_target_to_compile} ${_arg_TARGET}_gen)
    if(NOT _arg_TEST_TARGET)
      target_sources(${_target_to_compile} PRIVATE "$<TARGET_OBJECTS:${_arg_TARGET}_gen>")
    endif()
    copy_target_properties(${_target_to_compile} ${_arg_TARGET}_gen)

    # The codegen target exports these unconditionally and copy_target_properties carries
    # EXPORT_PROPERTIES across, so drop them again unless this package asked for them: otherwise
    # get_external_interfaces() rewrites a path into a directory nothing was installed into.
    if(NOT _arg_EXPORT_INTERFACES)
      get_target_property(_sen_exported ${_target_to_compile} EXPORT_PROPERTIES)
      if(_sen_exported)
        list(
          REMOVE_ITEM
          _sen_exported
          BASE_PATH
          STL_FILES
          HLA_MAPPINGS
          HLA_EXTENSIONS
          HLA_FOM_DIRS
          SEN_IMPORT_DIRS
        )
        set_property(TARGET ${_target_to_compile} PROPERTY EXPORT_PROPERTIES "${_sen_exported}")
      endif()
    endif()
  endif()

  # link dependencies
  sen_add_dependencies(${_target_to_compile} PUBLIC ${_arg_DEPS})
  sen_add_dependencies(${_target_to_compile} PRIVATE ${_arg_PRIVATE_DEPS})

  get_target_property(_target_exports_types ${_target_to_compile} SEN_EXPORTS_TYPES)
  if(_target_exports_types)
    # collect export args and generate exports file
    file(MAKE_DIRECTORY ${_output_dir})

    set(_exports_file "${_output_dir}/sen_exported_types.cpp")

    sen_collect_export_args(
      TARGET
      ${_target_to_compile}
      EXPORT_NAME
      ${_arg_EXPORT_NAME}
      EXPORT_ARGS
      _export_args
      USER_EXPORTED_CLASSES
      ${_arg_EXPORTED_CLASSES}
      SOURCES
      ${_arg_SOURCES}
    )

    # generate the exports file
    #
    # `_gen_files` is set nowhere, so the dependency list was the generator alone and adding a
    # class to a model never regenerated the registry.
    add_custom_command(
      OUTPUT ${_exports_file}
      COMMAND_EXPAND_LISTS VERBATIM
      COMMAND sen::cli_gen cpp exports ${_export_args}
      DEPENDS ${_gen_hdr_files} sen::cli_gen
      WORKING_DIRECTORY ${_output_dir}
      COMMENT "Generating exports sen code for ${_arg_TARGET}"
    )

    # add the generated sources to the library
    target_sources(${_target_to_compile} PRIVATE ${_exports_file})
    sen_skip_linting(${_exports_file})
  endif()

  # output the list of generated header files
  if(_arg_GEN_HDR_FILES)
    set(${_arg_GEN_HDR_FILES}
        ${_gen_hdr_files}
        PARENT_SCOPE
    )
  endif()

  # create the final shared target
  if(NOT TARGET ${_arg_TARGET})
    add_library(${_arg_TARGET} SHARED)
    sen_configure_target(${_arg_TARGET})
    if(TARGET ${_arg_TARGET}_gen)
      target_sources(${_arg_TARGET} PRIVATE "$<TARGET_OBJECTS:${_arg_TARGET}_gen>")
    endif()
    target_sources(${_arg_TARGET} PRIVATE "$<TARGET_OBJECTS:${_arg_TARGET}_obj>")

    # Object files carry no usage requirements. Declare the final library's dependencies here
    # so the internal object targets do not become part of its exported interface.
    target_link_libraries(${_arg_TARGET} PUBLIC sen::kernel)

    # The compiled objects can contain calls to spdlog too.
    if(TARGET spdlog::spdlog)
      target_link_libraries(${_arg_TARGET} PRIVATE spdlog::spdlog)
    endif()
    copy_target_properties(${_arg_TARGET} ${_arg_TARGET}_obj)
    set_property(
      TARGET ${_arg_TARGET}
      APPEND
      PROPERTY OBJECT_LIBRARY ${_arg_TARGET}_obj
    )
    target_link_libraries(${_arg_TARGET} PUBLIC ${_arg_DEPS})
    target_link_libraries(${_arg_TARGET} PRIVATE ${_arg_PRIVATE_DEPS})
    add_properties_to_export_set(${_arg_TARGET} SEN_EXPORTS_TYPES)

    # Exported only by a package that installs its .stl files: otherwise
    # get_external_interfaces() builds a path that was never installed.
    if(_arg_EXPORT_INTERFACES)
      add_properties_to_export_set(
        ${_arg_TARGET}
        BASE_PATH
        STL_FILES
        HLA_MAPPINGS
        HLA_EXTENSIONS
        HLA_FOM_DIRS
        SEN_IMPORT_DIRS
      )
    endif()
  endif()

  # Read by sen_generate_cs, whose glue calls the package's generated code.
  set_property(TARGET ${_arg_TARGET} PROPERTY SEN_PUBLIC_SYMBOLS ${_make_classes_visible})

  # Read by add_sen_cs_package, whose C# and glue must be generated with the package's own settings.
  if(_arg_CODEGEN_SETTINGS)
    get_filename_component(_abs_codegen_settings ${_arg_CODEGEN_SETTINGS} ABSOLUTE)
    set_property(TARGET ${_arg_TARGET} PROPERTY SEN_CODEGEN_SETTINGS ${_abs_codegen_settings})
  endif()

  # create final test target (static) if specified
  if(_arg_TEST_TARGET)
    add_library(${_arg_TEST_TARGET} STATIC)
    sen_configure_target(${_arg_TEST_TARGET})
    if(TARGET ${_arg_TARGET}_gen)
      target_sources(${_arg_TEST_TARGET} PRIVATE "$<TARGET_OBJECTS:${_arg_TARGET}_gen>")
    endif()
    target_sources(${_arg_TEST_TARGET} PRIVATE "$<TARGET_OBJECTS:${_arg_TARGET}_obj>")

    # As above, and more visibly: this target is linked into a test binary, which then has to resolve
    # the kernel symbols the package's headers declare.
    target_link_libraries(${_arg_TEST_TARGET} PUBLIC sen::kernel)
    if(TARGET spdlog::spdlog)
      target_link_libraries(${_arg_TEST_TARGET} PRIVATE spdlog::spdlog)
    endif()
    copy_target_properties(${_arg_TEST_TARGET} ${_arg_TARGET}_obj)
    target_link_libraries(${_arg_TEST_TARGET} PUBLIC ${_arg_DEPS})
    target_link_libraries(${_arg_TEST_TARGET} PRIVATE ${_arg_PRIVATE_DEPS})
    add_properties_to_export_set(${_arg_TEST_TARGET} SEN_EXPORTS_TYPES)

    if(_arg_EXPORT_INTERFACES)
      add_properties_to_export_set(
        ${_arg_TEST_TARGET}
        BASE_PATH
        STL_FILES
        HLA_MAPPINGS
        HLA_EXTENSIONS
        HLA_FOM_DIRS
        SEN_IMPORT_DIRS
      )
    endif()
  endif()

endfunction()

# Creates a Sen package: an INTERFACE library that contains STL or HLA FOM files.
#
# add_sen_interface_package(
#   TARGET <name>
#     Name of the CMake target to create.
#
#   [MAINTAINER <name>]
#     Person or team responsible for this package. Defaults to "unknown".
#     Note: AUTHOR is a deprecated alias for MAINTAINER.
#
#   [DESCRIPTION <text>]
#     Human-readable description embedded in the package metadata.
#
#   [VERSION <version>]
#     Package version string. Defaults to the CMake project version.
#
#   [BASE_PATH <path>]
#     Root directory used to compute relative paths for generated files and
#     interface resolution. Defaults to CMAKE_CURRENT_SOURCE_DIR.
#
#   [DEPS <targets...>]
#     Public dependencies. Linked with PUBLIC linkage; their exported Sen types
#     are re-exported by this package.
#
#   [STL_FILES <files...>]
#     Sen Type Language (.stl) files from which C++ code is generated.
#     Mutually exclusive with HLA_FOM_DIRS.
#
#   [HLA_FOM_DIRS <dirs...>]
#     Directories containing HLA FOM XML files from which C++ code is generated.
#     Mutually exclusive with STL_FILES.
#
#   [HLA_MAPPINGS_FILE <files...>]
#   [HLA_EXTENSIONS_FILE <files...>]
#     HLA mapping files that customise FOM-to-C++ translation.
#     Requires HLA_FOM_DIRS.
#
function(add_sen_interface_package)

  set(_options EXPORT_INTERFACES)

  set(_one_value_args
      TARGET
      MAINTAINER
      DESCRIPTION
      VERSION
      BASE_PATH
  )

  set(_multi_value_args
      DEPS
      STL_FILES
      HLA_FOM_DIRS
      HLA_MAPPINGS_FILE
      HLA_EXTENSIONS_FILE
  )

  cmake_parse_arguments(
    _arg
    "${_options}"
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )

  if(NOT _arg_TARGET)
    message(FATAL_ERROR "add_sen_interface_package: no TARGET set")
  endif()

  if(NOT _arg_MAINTAINER AND NOT _arg_AUTHOR)
    set(_arg_MAINTAINER "unknown")
  endif()

  if(NOT _arg_VERSION)
    set(_arg_VERSION ${CMAKE_PROJECT_VERSION})
  endif()

  if(_arg_BASE_PATH)
    get_filename_component(_abs_base_path ${_arg_BASE_PATH} ABSOLUTE)
  else()
    set(_abs_base_path ${CMAKE_CURRENT_SOURCE_DIR})
  endif()

  add_library(${_arg_TARGET} INTERFACE)

  # No git values here. They were INTERFACE, so they landed on every consumer's compile line and
  # changed every commit; and an interface target has no source of its own to define them in.
  # A consumer that calls the accessors gets them from its own package's build_info.
  target_compile_definitions(
    ${_arg_TARGET}
    INTERFACE SEN_TARGET_NAME="${_arg_TARGET}"
              SEN_TARGET_MAINTAINER="${_arg_MAINTAINER}"
              SEN_TARGET_DESCRIPTION="${_arg_DESCRIPTION}"
              SEN_TARGET_VERSION="${_arg_VERSION}"
  )

  # Copy dependency import paths
  if(_arg_DEPS)
    foreach(_item ${_arg_DEPS})
      copy_target_property(${_arg_TARGET} ${_item} SEN_IMPORT_DIRS)
    endforeach()
  endif()

  # generate code if needed
  if(_arg_STL_FILES OR _arg_HLA_FOM_DIRS)
    if(_arg_STL_FILES)
      sen_generate_interface_package(
        TARGET
        ${_arg_TARGET}
        BASE_PATH
        ${_arg_BASE_PATH}
        STL_FILES
        ${_arg_STL_FILES}
      )
    else()
      sen_generate_interface_package(
        TARGET
        ${_arg_TARGET}
        BASE_PATH
        ${_arg_BASE_PATH}
        HLA_FOM_DIRS
        ${_arg_HLA_FOM_DIRS}
        HLA_MAPPINGS_FILE
        ${_arg_HLA_MAPPINGS_FILE}
        HLA_EXTENSIONS_FILE
        ${_arg_HLA_EXTENSIONS_FILE}
      )
    endif()
  endif()

  add_properties_to_export_set(${_arg_TARGET} SEN_EXPORTS_TYPES)

  if(_arg_EXPORT_INTERFACES)
    add_properties_to_export_set(
      ${_arg_TARGET}
      BASE_PATH
      STL_FILES
      HLA_MAPPINGS
      HLA_EXTENSIONS
      HLA_FOM_DIRS
      SEN_IMPORT_DIRS
    )
  endif()
endfunction()

# Creates the C# of a model: the assembly a .NET program references, and the glue that connects it to Sen. In two
# forms. With TARGET, it also builds the model's package, as add_sen_package does, with PUBLIC_SYMBOLS and no schema:
#
# add_sen_cs_package(
#   TARGET <name>
#   STL_FILES <files...> | HLA_FOM_DIRS <dirs...>
#   [HLA_MAPPINGS_FILE <files...>]
#   [HLA_EXTENSIONS_FILE <files...>]
#   [BASE_PATH <path>]
#   [CODEGEN_SETTINGS <file>]
#   [MAINTAINER <name>]
#   [DESCRIPTION <text>]
#   [VERSION <version>]
#   [ASSEMBLY <name>]
#   [NAMESPACES <package.prefix=CSharp.Namespace>...]
#   [DEPS <targets...>]
# )
#
# With PACKAGE, it adds the C# to a package that exists, reading the model's files from the target:
#
# add_sen_cs_package(
#   PACKAGE <target>
#   [CODEGEN_SETTINGS <file>]
#   [ASSEMBLY <name>]
#   [NAMESPACES <package.prefix=CSharp.Namespace>...]
#   [DEPS <targets...>]
# )
#
# The C# target is <package>_cs, which records the assembly's name as SEN_CS_ASSEMBLY, and the glue <package>_c, in
# both forms.
#
#   [ASSEMBLY <name>]
#     The assembly's name, and the namespace of its Package class, which config.Link<...Package>() names. Defaults
#     to the package's name in .NET casing: my_counter gives MyCounter.
#
#   [CODEGEN_SETTINGS <file>]
#     With PACKAGE, the settings the package was generated with, for a package that does not record them; one made
#     by add_sen_package in this build does.
#
#   [VERSION <version>]
#     With TARGET, the package's version, as add_sen_package takes it, which the assembly carries too. Without it,
#     both take the project's version.
#
#   [NAMESPACES <package.prefix=CSharp.Namespace>...]
#     Packages placed under another namespace than their own, as sen_generate_cs takes them.
#
#   [DEPS <targets...>]
#     Other models this one uses, each a package made by add_sen_package or add_sen_cs_package. One without C# code
#     gets it here. With TARGET, the model's package also depends on them, as add_sen_package's DEPS.
function(add_sen_cs_package)
  set(_one_value_args
      TARGET
      PACKAGE
      ASSEMBLY
      BASE_PATH
      CODEGEN_SETTINGS
      MAINTAINER
      DESCRIPTION
      VERSION
  )
  set(_multi_value_args
      STL_FILES
      HLA_FOM_DIRS
      HLA_MAPPINGS_FILE
      HLA_EXTENSIONS_FILE
      NAMESPACES
      DEPS
  )
  cmake_parse_arguments(
    _arg
    ""
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )
  if(_arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "add_sen_cs_package: unknown arguments: ${_arg_UNPARSED_ARGUMENTS}")
  endif()

  if(_arg_PACKAGE)
    if(_arg_TARGET)
      message(
        FATAL_ERROR
          "add_sen_cs_package: TARGET builds a new model's package, and PACKAGE names one that exists; give one. "
          "With PACKAGE the C# target is ${_arg_PACKAGE}_cs."
      )
    endif()
    foreach(
      _model_arg
      STL_FILES
      HLA_FOM_DIRS
      HLA_MAPPINGS_FILE
      HLA_EXTENSIONS_FILE
      BASE_PATH
      MAINTAINER
      DESCRIPTION
      VERSION
    )
      if(_arg_${_model_arg})
        message(
          FATAL_ERROR
            "add_sen_cs_package: PACKAGE ${_arg_PACKAGE} gives the model, so ${_model_arg} is not taken with it. "
            "${_model_arg} goes with TARGET, for a new model."
        )
      endif()
    endforeach()
    if(NOT TARGET ${_arg_PACKAGE})
      message(FATAL_ERROR "add_sen_cs_package: PACKAGE ${_arg_PACKAGE} is not a target")
    endif()
    set(_package ${_arg_PACKAGE})
  else()
    if(NOT _arg_TARGET)
      message(FATAL_ERROR "add_sen_cs_package: give TARGET, for a new model, or PACKAGE, for one that exists")
    endif()
    if(_arg_STL_FILES AND _arg_HLA_FOM_DIRS)
      message(FATAL_ERROR "add_sen_cs_package: STL_FILES and HLA_FOM_DIRS cannot be present at the same time")
    endif()
    if(NOT _arg_STL_FILES AND NOT _arg_HLA_FOM_DIRS)
      message(FATAL_ERROR "add_sen_cs_package: TARGET ${_arg_TARGET} needs STL_FILES or HLA_FOM_DIRS")
    endif()
    set(_package ${_arg_TARGET})
  endif()

  # Each dependency's C# is referenced, and made first when it has none. An interface package carries files and builds
  # no types, so it has no C# to reference.
  set(_references)
  foreach(_dep ${_arg_DEPS})
    if(NOT TARGET ${_dep})
      message(FATAL_ERROR "add_sen_cs_package: DEPS ${_dep} is not a target")
    endif()
    get_target_property(_dep_type ${_dep} TYPE)
    if(_dep_type STREQUAL "INTERFACE_LIBRARY")
      message(
        FATAL_ERROR
          "add_sen_cs_package: DEPS ${_dep} is an interface package. It carries STL or FOM files and builds no "
          "types, so there is no C# for it. Build its model with add_sen_cs_package(TARGET ...) or add_sen_package, "
          "and name that package in DEPS."
      )
    endif()
    if(NOT TARGET ${_dep}_cs)
      add_sen_cs_package(PACKAGE ${_dep})
    endif()
    list(APPEND _references ${_dep}_cs)
  endforeach()

  if(_arg_TARGET)
    set(_package_args)
    if(_arg_STL_FILES)
      list(
        APPEND
        _package_args
        STL_FILES
        ${_arg_STL_FILES}
      )
    else()
      list(
        APPEND
        _package_args
        HLA_FOM_DIRS
        ${_arg_HLA_FOM_DIRS}
      )
      if(_arg_HLA_MAPPINGS_FILE)
        list(
          APPEND
          _package_args
          HLA_MAPPINGS_FILE
          ${_arg_HLA_MAPPINGS_FILE}
        )
      endif()
      if(_arg_HLA_EXTENSIONS_FILE)
        list(
          APPEND
          _package_args
          HLA_EXTENSIONS_FILE
          ${_arg_HLA_EXTENSIONS_FILE}
        )
      endif()
    endif()
    foreach(
      _passed
      BASE_PATH
      CODEGEN_SETTINGS
      MAINTAINER
      DESCRIPTION
      VERSION
    )
      if(_arg_${_passed})
        list(
          APPEND
          _package_args
          ${_passed}
          ${_arg_${_passed}}
        )
      endif()
    endforeach()
    if(_arg_DEPS)
      list(
        APPEND
        _package_args
        DEPS
        ${_arg_DEPS}
      )
    endif()
    add_sen_package(TARGET ${_package} ${_package_args} NO_SCHEMA PUBLIC_SYMBOLS)
  endif()

  # From here both forms read the model from the package.
  get_target_property(_stl_files ${_package} STL_FILES)
  get_target_property(_fom_dirs ${_package} HLA_FOM_DIRS)
  get_target_property(_mappings ${_package} HLA_MAPPINGS)
  get_target_property(_extensions ${_package} HLA_EXTENSIONS)
  get_target_property(_base_path ${_package} BASE_PATH)
  get_target_property(_import_dirs ${_package} SEN_IMPORT_DIRS)
  get_target_property(_settings ${_package} SEN_CODEGEN_SETTINGS)
  if(_arg_CODEGEN_SETTINGS)
    get_filename_component(_settings ${_arg_CODEGEN_SETTINGS} ABSOLUTE)
  endif()
  if(NOT _stl_files AND NOT _fom_dirs)
    message(
      FATAL_ERROR
        "add_sen_cs_package: PACKAGE ${_package} records no STL or FOM files. Name a package made by "
        "add_sen_package or add_sen_cs_package."
    )
  endif()

  set(_assembly ${_arg_ASSEMBLY})
  if(NOT _assembly)
    # my_counter gives MyCounter, and a.b_c gives A.BC, as the generator names a package's namespace.
    string(
      REPLACE "."
              ";"
              _parts
              "${_package}"
    )
    set(_assembly)
    foreach(_part ${_parts})
      string(
        REPLACE "_"
                ";"
                _words
                "${_part}"
      )
      set(_name)
      foreach(_word ${_words})
        string(
          SUBSTRING ${_word}
                    0
                    1
                    _first
        )
        string(
          SUBSTRING ${_word}
                    1
                    -1
                    _rest
        )
        string(TOUPPER ${_first} _first)
        string(APPEND _name ${_first}${_rest})
      endforeach()
      if(_assembly)
        string(APPEND _assembly ".")
      endif()
      string(APPEND _assembly ${_name})
    endforeach()
  endif()

  set(_cs_args
      TARGET
      ${_package}_cs
      ASSEMBLY
      ${_assembly}
      PACKAGE
      ${_package}
  )
  if(_stl_files)
    list(
      APPEND
      _cs_args
      STL_FILES
      ${_stl_files}
      BASE_PATH
      ${_base_path}
    )
    # SEN_IMPORT_DIRS holds "-i <dir>" pairs; the generator takes the directories.
    set(_import_paths ${_import_dirs})
    if(_import_paths)
      list(REMOVE_ITEM _import_paths "-i")
      list(REMOVE_ITEM _import_paths ${_base_path})
      list(REMOVE_DUPLICATES _import_paths)
    endif()
    if(_import_paths)
      list(
        APPEND
        _cs_args
        IMPORT_PATHS
        ${_import_paths}
      )
    endif()
  else()
    list(
      APPEND
      _cs_args
      HLA_FOM_DIRS
      ${_fom_dirs}
    )
    if(_mappings)
      list(
        APPEND
        _cs_args
        HLA_MAPPINGS_FILE
        ${_mappings}
      )
    endif()
    if(_extensions)
      list(
        APPEND
        _cs_args
        HLA_EXTENSIONS_FILE
        ${_extensions}
      )
    endif()
  endif()
  if(_settings)
    list(
      APPEND
      _cs_args
      CODEGEN_SETTINGS
      ${_settings}
    )
  endif()
  if(_arg_NAMESPACES)
    list(
      APPEND
      _cs_args
      NAMESPACES
      ${_arg_NAMESPACES}
    )
  endif()
  # The assembly carries the package's version, as its library does.
  if(_arg_VERSION)
    list(
      APPEND
      _cs_args
      VERSION
      ${_arg_VERSION}
    )
  endif()
  if(_references)
    list(
      APPEND
      _cs_args
      REFERENCES
      ${_references}
    )
  endif()
  sen_generate_cs(${_cs_args})
  set_property(TARGET ${_package}_cs PROPERTY SEN_CS_ASSEMBLY ${_assembly})
endfunction()

# Deprecated wrapper for add_sen_package(... PUBLIC_SYMBOLS).
# Kept for backwards compatibility â€” prefer add_sen_package() with PUBLIC_SYMBOLS directly.
macro(sen_generate_package)
  add_sen_package(${ARGV} PUBLIC_SYMBOLS)
endmacro()

# Convenience wrapper for add_sen_package(... IS_COMPONENT).
# Use this instead of add_sen_package() when creating a Sen component.
macro(add_sen_component)
  add_sen_package(${ARGV} IS_COMPONENT)
endmacro()
