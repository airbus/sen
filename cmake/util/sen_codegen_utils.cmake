# === sen_codegen_utils.cmake ==========================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

include_guard()

# Generates code from STL or HLA FOM files and adds the result to an existing target.
# The target must already exist before calling this function.
# For the common case of building a full Sen package, prefer add_sen_package() instead.
#
# sen_generate_code(
#   TARGET <name>
#     An already-created CMake target to which generated sources will be added.
#
#   [OUTPUT_DIR <path>]
#     Directory where generated files are written.
#     Defaults to ${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_generated.
#
#   [BASE_PATH <path>]
#     Root directory for import resolution and relative-path computation.
#     Defaults to CMAKE_CURRENT_SOURCE_DIR.
#
#   [LANG <cpp|py>]
#     Output language for generated code. Defaults to cpp.
#     Use py to generate Python bindings instead of C++ headers.
#
#   [CODEGEN_SETTINGS <file>]
#     Path to a settings file forwarded to the code generator (cli_gen).
#
#   [GEN_HDR_FILES <variable>]
#     Output variable. Receives the list of generated header files,
#     useful for adding them to IDE source groups.
#
#   [SCHEMA_FILE <path>]
#     If set, triggers JSON schema generation and writes the schema to this path.
#
#   [SCHEMA_COMPONENT_NAME <name>]
#     When set alongside SCHEMA_FILE, the schema is generated as a component
#     schema (rather than a package schema) with this name embedded.
#
#   [SCHEMA_CLASSES <names...>]
#     The implementation classes the package exports, qualified (<package>.<Class>). The
#     schema lists them as the classes an object may name, so a configuration that names one
#     validates. Only used with SCHEMA_FILE, and not for a component schema.
#
#   [HLA_OUTPUT_DIR <path>]
#     Subdirectory within OUTPUT_DIR for HLA-derived files.
#     Only relevant when HLA_FOM_DIRS is used.
#
#   [STL_FILES <files...>]
#     Sen Type Language (.stl) files from which code is generated.
#     Mutually exclusive with HLA_FOM_DIRS.
#
#   [HLA_FOM_DIRS <dirs...>]
#     Directories containing HLA FOM XML files from which code is generated.
#     Mutually exclusive with STL_FILES.
#
#   [HLA_MAPPINGS_FILE <files...>]
#     HLA mapping files that customise FOM-to-code translation.
#     Requires HLA_FOM_DIRS.
#
#   [HLA_EXTENSIONS_FILE <files...>]
#     XML files, or directories of them, that add members to types the FOM declares.
#     Requires HLA_FOM_DIRS.
#
#   [VISIBLE_CLASSES <YES|NO>]
#     Whether generated class symbols are exported with public visibility.
#     Defaults to NO. Set to YES when the generated headers must be consumed
#     across shared-library boundaries (e.g. Python bindings).
# What a generation rule has to be rebuilt for: the generator program, and the library holding
# the templates it writes from. Naming only the program is enough on Linux, where the program
# relinks whenever the library changes; MSVC does not relink an executable whose imports are
# unchanged, so a template edit regenerated nothing. Measured on the Windows box: gen.dll rebuilt
# while cli_gen.exe and the generated header both kept their earlier timestamps.
#
# `TARGET_EXISTS` rather than `if(TARGET ...)`, because libs/gen is added after libs/kernel: at the
# moment the kernel asks, sen::gen does not exist and a configure-time test skips the very rules
# that need it. A generator expression is read once every directory has been processed. The
# configure-time test that remains only refuses an INTERFACE target, which has no file to name.
function(sen_codegen_tool_depends out_var)
  set(_deps sen::cli_gen)

  set(_name_the_library TRUE)
  if(TARGET sen::gen)
    get_target_property(_gen_type sen::gen TYPE)
    if(_gen_type STREQUAL "INTERFACE_LIBRARY")
      set(_name_the_library FALSE)
    endif()
  endif()
  if(_name_the_library)
    list(APPEND _deps "$<$<TARGET_EXISTS:sen::gen>:$<TARGET_FILE:sen::gen>>")
  endif()

  set(${out_var}
      "${_deps}"
      PARENT_SCOPE
  )
endfunction()

function(sen_generate_code)
  sen_codegen_tool_depends(_tool_depends)
  # Under CMP0116 OLD a depfile reaches ninja untransformed, so the absolute paths in it
  # match no output and every import is dropped. The consumer's cmake_minimum_required
  # decides that policy, and this function's own commands should not depend on it. Scoped
  # to this function, so the setting does not reach the calling project.
  if(POLICY CMP0116)
    cmake_policy(SET CMP0116 NEW)
  endif()

  set(_one_value_args
      TARGET
      OUTPUT_DIR
      BASE_PATH
      LANG
      CODEGEN_SETTINGS
      GEN_HDR_FILES
      SCHEMA_FILE
      SCHEMA_COMPONENT_NAME
      HLA_OUTPUT_DIR
      VISIBLE_CLASSES
  )
  set(_multi_value_args
      STL_FILES
      HLA_FOM_DIRS
      HLA_MAPPINGS_FILE
      HLA_EXTENSIONS_FILE
      SCHEMA_CLASSES
  )

  cmake_parse_arguments(
    _arg
    "${_options}"
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )

  if(NOT _arg_TARGET)
    message(FATAL_ERROR "  sen_generate_code: no TARGET set")
  endif()

  if(NOT TARGET ${_arg_TARGET})
    message(
      FATAL_ERROR
        "  sen_generate_code: specified TARGET has not been created. Define the target before calling this function"
    )
  endif()

  if(_arg_STL_FILES AND _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "  sen_generate_code: STL_FILES and HLA_FOM_DIRS cannot be present at the same time")
  endif()

  if(_arg_HLA_MAPPINGS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(
      FATAL_ERROR "  sen_generate_code: HLA_MAPPINGS_FILE is defined, but no HLA_FOM_DIRS were specified"
    )
  endif()

  if(_arg_HLA_EXTENSIONS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(
      FATAL_ERROR "  sen_generate_code: HLA_EXTENSIONS_FILE is defined, but no HLA_FOM_DIRS were specified"
    )
  endif()

  if(NOT _arg_LANG)
    set(_arg_LANG cpp)
  endif()

  sen_configure_target(${_arg_TARGET})
  target_link_libraries(${_arg_TARGET} PRIVATE sen::core)

  # output dir for the generated files
  if(_arg_OUTPUT_DIR
     AND (NOT
          _arg_OUTPUT_DIR
          STREQUAL
          ""
         )
  )
    set(_output_dir ${_arg_OUTPUT_DIR})
  else()
    set(_output_dir ${CMAKE_CURRENT_BINARY_DIR}/${_arg_TARGET}_generated)
  endif()

  file(MAKE_DIRECTORY ${_output_dir})

  # include generated code dirs to target include directories
  target_include_directories(${_arg_TARGET} PUBLIC "$<BUILD_INTERFACE:${_output_dir}>")

  # configure json schema generation args
  set(_generate_schema NO)
  if(DEFINED _arg_SCHEMA_FILE
     AND (NOT
          _arg_SCHEMA_FILE
          STREQUAL
          ""
         )
  )
    set(_generate_schema YES)
    set(_schema_type "package")
    if(DEFINED _arg_SCHEMA_COMPONENT_NAME
       AND (NOT
            _arg_SCHEMA_COMPONENT_NAME
            STREQUAL
            ""
           )
    )
      set(_schema_type "component")
      set(_component_name_opt -n "${_arg_SCHEMA_COMPONENT_NAME}")
    endif()

    # Without the implementation classes a package schema's class list is empty, and an editor
    # flags every object a configuration declares. A component schema has no class list.
    set(_schema_classes_opt)
    if(_schema_type STREQUAL "package")
      foreach(_class ${_arg_SCHEMA_CLASSES})
        list(
          APPEND
          _schema_classes_opt
          -c
          ${_class}
        )
      endforeach()
    endif()
  endif()

  # get the absolute base path
  if(DEFINED _arg_BASE_PATH AND NOT (_arg_BASE_PATH STREQUAL ""))
    get_filename_component(_abs_base_path ${_arg_BASE_PATH} ABSOLUTE)
  else()
    set(_abs_base_path ${CMAKE_CURRENT_SOURCE_DIR})
  endif()

  set_property(TARGET ${_arg_TARGET} PROPERTY BASE_PATH ${_abs_base_path})

  # set the include path as extra options for the code generation
  set_property(
    TARGET ${_arg_TARGET}
    APPEND
    PROPERTY SEN_IMPORT_DIRS -i ${_abs_base_path}
  )

  # set the public symbols option
  if(_arg_LANG STREQUAL cpp AND _arg_VISIBLE_CLASSES)
    set(_public_symbols_opt "--public-symbols")
  endif()

  # generated headers to be returned in the end
  set(_gen_hdr_files)

  # process the input codegen settings
  if(DEFINED _arg_CODEGEN_SETTINGS AND NOT (_arg_CODEGEN_SETTINGS STREQUAL ""))
    get_filename_component(_abs_settings_path ${_arg_CODEGEN_SETTINGS} ABSOLUTE)
    set(_settings_file_option --settings ${_abs_settings_path})
  endif()

  if(_arg_STL_FILES)

    # get any imported dirs
    set(_extra_options "$<TARGET_PROPERTY:${_arg_TARGET},SEN_IMPORT_DIRS>")

    foreach(_stl_file ${_arg_STL_FILES})

      # get the absolute path to the sen file
      get_filename_component(_abs_stl_file ${_stl_file} ABSOLUTE)
      get_filename_component(_stl_file_name ${_stl_file} NAME)
      set_property(
        TARGET ${_arg_TARGET}
        APPEND
        PROPERTY STL_FILES ${_abs_stl_file}
      )

      # compute output dir for this file, we start with the general out dir
      set(_file_output_dir ${_output_dir})

      file(
        RELATIVE_PATH
        _rel_base
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${_abs_base_path}
      )
      file(
        RELATIVE_PATH
        _rel_input
        ${_abs_base_path}
        ${_abs_stl_file}
      )

      get_filename_component(
        _diff
        ${_rel_input}
        DIRECTORY
        BASE_DIR
        ${_rel_base}
      )

      set(_file_include_dir "${_file_output_dir}")
      set(_file_output_dir "${_file_output_dir}/${_diff}")
      set(_output_file_prefix "${_file_output_dir}/${_stl_file_name}")

      set(_base_path_opt)
      if(NOT
         ${_diff}
         STREQUAL
         ""
      )
        set(_base_path_opt -b ${_diff}/)
      endif()

      # create output directory
      file(MAKE_DIRECTORY ${_file_output_dir})

      if(_arg_LANG STREQUAL py)
        file(WRITE "${_file_output_dir}/__init__.py" "")
        file(WRITE "${_file_output_dir}/py.typed" "")
      endif()

      # compute the files for this .stl
      if(${_arg_LANG} STREQUAL cpp)
        set(_file_output_headers ${_output_file_prefix}.h)
        set(_file_output_files ${_file_output_headers} ${_output_file_prefix}.cpp)
      elseif(${_arg_LANG} STREQUAL py)
        get_filename_component(_stl_file_name_we ${_stl_file} NAME_WE)
        # replace forbidden characters with _ to comply with python naming standards
        string(
          REPLACE -
                  _
                  _stl_file_name_we
                  ${_stl_file_name_we}
        )
        string(
          REPLACE .
                  _
                  _stl_file_name_we
                  ${_stl_file_name_we}
        )
        set(_file_output_headers ${_output_dir}/${_stl_file_name_we}.py)
        set(_file_output_files ${_file_output_headers})
      else()
        message(FATAL_ERROR "  sen_generate_cpp: invalid output language ${_arg_LANG}")
      endif()

      # Imports arrive through the -i search path, so DEPENDS cannot name them. The generator
      # records what it opened and DEPFILE carries that to the build graph.
      set(_dep_file ${_output_file_prefix}.d)

      # ninja attaches the depfile to the first OUTPUT and refuses it unless that is the
      # target named inside, so the target is passed rather than guessed: the generator
      # wrote them in its own order and named the .cpp, leaving the edge permanently dirty.
      add_custom_command(
        OUTPUT ${_file_output_files}
        COMMAND_EXPAND_LISTS VERBATIM
        COMMAND
          sen::cli_gen ${_arg_LANG} ${_public_symbols_opt} stl --depfile ${_dep_file} --depfile-target
          ${_file_output_headers} ${_settings_file_option} ${_base_path_opt} ${_abs_stl_file} ${_extra_options}
        DEPENDS ${_abs_stl_file} ${_tool_depends} ${_abs_settings_path}
        DEPFILE ${_dep_file}
        WORKING_DIRECTORY ${_file_output_dir}
        COMMENT "Generating sen code for ${_abs_stl_file} in ${_file_output_dir}"
      )

      list(APPEND _gen_hdr_files ${_file_output_headers})
      list(APPEND _stl_files ${_abs_stl_file})
      target_sources(${_arg_TARGET} PRIVATE ${_abs_stl_file} ${_file_output_files})
      sen_skip_linting(${_file_output_files})
      set_property(
        TARGET ${_arg_TARGET}
        APPEND
        PROPERTY EXPORT_FILES ${_abs_stl_file}
      )
    endforeach()

    # generate schema file if needed
    if(_generate_schema)
      # The schema parses the same models, so it depends on their imports too.
      set(_schema_dep_file ${_arg_SCHEMA_FILE}.d)

      add_custom_command(
        OUTPUT ${_arg_SCHEMA_FILE}
        COMMAND_EXPAND_LISTS VERBATIM
        COMMAND
          sen::cli_gen json ${_schema_type} stl --depfile ${_schema_dep_file} --depfile-target
          ${_arg_SCHEMA_FILE} -b ${_abs_base_path} ${_stl_files} ${_extra_options} ${_schema_classes_opt} -o
          ${_arg_SCHEMA_FILE} ${_component_name_opt}
        DEPENDS ${_stl_files} ${_tool_depends} ${_abs_settings_path}
        DEPFILE ${_schema_dep_file}
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
        COMMENT "Generating json schema code for ${_arg_TARGET} in ${_arg_SCHEMA_FILE}"
      )

      # add schema file to the generated files
      target_sources(${_arg_TARGET} PRIVATE ${_arg_SCHEMA_FILE})
    endif()

    # indicate that the target exports sen types
    set_property(TARGET ${_arg_TARGET} PROPERTY SEN_EXPORTS_TYPES YES)

    if(${_arg_LANG} STREQUAL py)
      set_property(TARGET ${_arg_TARGET} PROPERTY SEN_IS_PYTHON YES)
      set_property(TARGET ${_arg_TARGET} PROPERTY SEN_GEN_DIR ${_output_dir})
    endif()

  endif(_arg_STL_FILES)

  # generate from HLA FOM XMLs
  if(_arg_HLA_FOM_DIRS)

    set(_abs_fom_dirs)
    set(_fom_generated_files)

    # output dir for the generated files
    if(_arg_HLA_OUTPUT_DIR)
      set(_output_dir ${_output_dir}/${_arg_HLA_OUTPUT_DIR})
      file(MAKE_DIRECTORY ${_output_dir})
      target_include_directories(${_arg_TARGET} PUBLIC "$<BUILD_INTERFACE:${_output_dir}>")
    endif()

    foreach(_fom_dir ${_arg_HLA_FOM_DIRS})

      get_filename_component(_abs_fom_dir ${_fom_dir} ABSOLUTE)
      list(APPEND _abs_fom_dirs ${_abs_fom_dir})
      set_property(
        TARGET ${_arg_TARGET}
        APPEND
        PROPERTY HLA_FOM_DIRS ${_abs_fom_dir}
      )

      # get the xml files
      # This list becomes the custom command's OUTPUT, so without CONFIGURE_DEPENDS a FOM file
      # added after configuring gets no generation rule. STL_FILES names files, not directories.
      file(
        GLOB _dir_xml_files
        LIST_DIRECTORIES false
        CONFIGURE_DEPENDS "${_fom_dir}/*.xml"
      )

      # Accumulated: the target_sources and DEPENDS uses below are outside this loop.
      list(APPEND _xml_files ${_dir_xml_files})

      foreach(_xml_file ${_dir_xml_files})

        # compute _xml_stem
        get_filename_component(_xml_file_full_name_not_lower ${_xml_file} NAME)

        # make it lower case
        string(TOLOWER ${_xml_file_full_name_not_lower} _xml_file_full_name)

        # replace forbidden characters with _ to comply with python naming standards
        if(${_arg_LANG} STREQUAL py)
          string(
            REPLACE -
                    _
                    _xml_file_full_name
                    ${_xml_file_full_name}
          )
          string(
            REPLACE "\."
                    _
                    _xml_file_full_name
                    ${_xml_file_full_name}
          )
        endif()

        # compute output prefix
        get_filename_component(_fom_final_dir ${_fom_dir} NAME)
        set(_output_file_prefix "${_output_dir}/${_fom_final_dir}/${_xml_file_full_name}")

        # compute the files for this .xml
        if(${_arg_LANG} STREQUAL cpp)
          set(_file_output_headers ${_output_file_prefix}.h)
          set(_file_output_files ${_file_output_headers} ${_output_file_prefix}.cpp)
        elseif(${_arg_LANG} STREQUAL py)
          # replace the XML extension of the FOM file with the .py extension
          string(
            REPLACE _xml
                    .py
                    _output_file_swapped_extension
                    ${_output_file_prefix}
          )
          set(_file_output_headers ${_output_file_swapped_extension})
          set(_file_output_files ${_output_file_swapped_extension})
        else()
          message(FATAL_ERROR "  sen_generate_cpp: invalid output language ${_arg_LANG}")
        endif()

        list(APPEND _gen_hdr_files ${_file_output_headers})
        target_sources(${_arg_TARGET} PRIVATE ${_file_output_files})
        sen_skip_linting(${_file_output_files})
        list(APPEND _fom_generated_files ${_file_output_files})
        set_property(
          TARGET ${_arg_TARGET}
          APPEND
          PROPERTY EXPORT_FILES ${_xml_file_full_name}
        )
      endforeach()
    endforeach()

    # add HLA root files to the output files list if building cpp
    if(${_arg_LANG} STREQUAL cpp)
      set(_hla_root_files ${_output_dir}/hla.stl.cpp ${_output_dir}/hla.stl.h)
      target_sources(${_arg_TARGET} PRIVATE ${_hla_root_files})
      sen_skip_linting(${_hla_root_files})
      list(APPEND _fom_generated_files ${_hla_root_files})
    endif()

    set(_mapping_opt)
    if(_arg_HLA_MAPPINGS_FILE)
      set(_abs_mappings)

      foreach(_mappings_file ${_arg_HLA_MAPPINGS_FILE})
        get_filename_component(_abs_mapping_file ${_mappings_file} ABSOLUTE)
        list(APPEND _xml_files ${_abs_mapping_file})
        list(APPEND _abs_mappings ${_abs_mapping_file})
      endforeach()

      list(
        JOIN
        _abs_mappings
        ","
        _all_mappings
      )
      set(_mapping_opt "--mappings=${_all_mappings}")
      set_property(
        TARGET ${_arg_TARGET}
        APPEND
        PROPERTY HLA_MAPPINGS ${_abs_mappings}
      )

    endif()

    set(_extensions_opt)
    if(_arg_HLA_EXTENSIONS_FILE)
      set(_abs_extensions)

      foreach(_extensions_file ${_arg_HLA_EXTENSIONS_FILE})
        get_filename_component(_abs_extensions_file ${_extensions_file} ABSOLUTE)
        list(APPEND _xml_files ${_abs_extensions_file})
        list(APPEND _abs_extensions ${_abs_extensions_file})
      endforeach()

      list(
        JOIN
        _abs_extensions
        ","
        _all_extensions
      )
      set(_extensions_opt "--extensions=${_all_extensions}")
      set_property(
        TARGET ${_arg_TARGET}
        APPEND
        PROPERTY HLA_EXTENSIONS ${_abs_extensions}
      )

    endif()

    target_sources(${_arg_TARGET} PRIVATE ${_xml_files})

    add_custom_command(
      OUTPUT ${_fom_generated_files}
      COMMAND_EXPAND_LISTS VERBATIM
      COMMAND sen::cli_gen ${_arg_LANG} ${_public_symbols_opt} fom ${_settings_file_option} ${_mapping_opt}
              ${_extensions_opt} --directories=${_abs_fom_dirs}
      DEPENDS ${_tool_depends} ${_xml_files} ${_abs_settings_path}
      WORKING_DIRECTORY ${_output_dir}
      COMMENT "Generating sen code for ${_arg_HLA_FOM_DIRS} in ${_output_dir}"
    )

    if(_generate_schema)
      add_custom_command(
        OUTPUT ${_arg_SCHEMA_FILE}
        COMMAND_EXPAND_LISTS VERBATIM
        COMMAND
          sen::cli_gen json ${_schema_type} fom ${_mapping_opt} ${_extensions_opt}
          --directories=${_abs_fom_dirs} ${_extra_options} ${_schema_classes_opt} -o ${_arg_SCHEMA_FILE}
          ${_component_name_opt}
        DEPENDS ${_tool_depends} ${_xml_files}
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
        COMMENT "Generating json schema code for ${_arg_HLA_FOM_DIRS} in ${_arg_SCHEMA_FILE}"
      )

      # add schema file to the generated files
      target_sources(${_arg_TARGET} PRIVATE ${_arg_SCHEMA_FILE})
    endif()

    # indicate that the target exports sen types
    set_property(TARGET ${_arg_TARGET} PROPERTY SEN_EXPORTS_TYPES YES)

    if(${_arg_LANG} STREQUAL py)
      set_property(TARGET ${_arg_TARGET} PROPERTY SEN_IS_PYTHON YES)
      set_property(TARGET ${_arg_TARGET} PROPERTY SEN_GEN_DIR ${_output_dir})
    endif()

  endif()

  # output the list of generated header files
  if(_arg_GEN_HDR_FILES)
    set(${_arg_GEN_HDR_FILES}
        ${_gen_hdr_files}
        PARENT_SCOPE
    )
  endif()

  # add target properties that are relevant externally to the export set (<project>-targets.cmake will set them when
  # targets are imported from other projects)
  add_properties_to_export_set(
    ${_arg_TARGET}
    BASE_PATH
    STL_FILES
    HLA_MAPPINGS
    HLA_EXTENSIONS
    HLA_FOM_DIRS
    SEN_IMPORT_DIRS
    SEN_EXPORTS_TYPES
  )
endfunction()

# Takes a target and adds Sen properties to it with the fom/stl files.
#
# sen_generate_interface_package(
#  TARGET <target>
#  [BASE_PATH base_path]
#  [HLA_OUTPUT_DIR path]
#  [STL_FILES [files...]]
#  [HLA_FOM_DIRS [dirs...]]
#  [HLA_MAPPINGS_FILE [files...]]
function(sen_generate_interface_package)

  set(_one_value_args TARGET BASE_PATH)
  set(_multi_value_args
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
    message(FATAL_ERROR "  sen_generate_interface_package: no TARGET set")
  endif()

  if(NOT TARGET ${_arg_TARGET})
    message(
      FATAL_ERROR
        "  sen_generate_interface_package: specified TARGET has not been created. Define the target before calling this function"
    )
  endif()

  if(_arg_STL_FILES AND _arg_HLA_FOM_DIRS)
    message(
      FATAL_ERROR
        "  sen_generate_interface_package: STL_FILES and HLA_FOM_DIRS cannot be present at the same time"
    )
  endif()

  if(_arg_HLA_MAPPINGS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(
      FATAL_ERROR
        "  sen_generate_interface_package: HLA_MAPPINGS_FILE is defined, but no HLA_FOM_DIRS were specified"
    )
  endif()

  if(_arg_HLA_EXTENSIONS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(
      FATAL_ERROR
        "  sen_generate_interface_package: HLA_EXTENSIONS_FILE is defined, but no HLA_FOM_DIRS were specified"
    )
  endif()

  # get the absolute base path
  if(DEFINED _arg_BASE_PATH AND NOT (_arg_BASE_PATH STREQUAL ""))
    get_filename_component(_abs_base_path ${_arg_BASE_PATH} ABSOLUTE)
  else()
    set(_abs_base_path ${CMAKE_CURRENT_SOURCE_DIR})
  endif()

  set_property(TARGET ${_arg_TARGET} PROPERTY BASE_PATH ${_abs_base_path})

  # set the include path as extra options for the code generation
  set_property(
    TARGET ${_arg_TARGET}
    APPEND
    PROPERTY SEN_IMPORT_DIRS -i ${_abs_base_path}
  )

  if(_arg_STL_FILES)
    foreach(_stl_file ${_arg_STL_FILES})
      # get the absolute path to the sen file
      get_filename_component(_abs_stl_file ${_stl_file} ABSOLUTE)
      get_filename_component(_stl_file_name ${_stl_file} NAME)
      set_property(
        TARGET ${_arg_TARGET}
        APPEND
        PROPERTY STL_FILES ${_abs_stl_file}
      )
    endforeach()
  endif(_arg_STL_FILES)

  # generate from HLA FOM XMLs
  if(_arg_HLA_FOM_DIRS)
    set(_abs_fom_dirs)
    set(_fom_generated_files)

    foreach(_fom_dir ${_arg_HLA_FOM_DIRS})
      get_filename_component(_abs_fom_dir ${_fom_dir} ABSOLUTE)
      list(APPEND _abs_fom_dirs ${_abs_fom_dir})
      set_property(
        TARGET ${_arg_TARGET}
        APPEND
        PROPERTY HLA_FOM_DIRS ${_abs_fom_dir}
      )

      # get the xml files
      file(
        GLOB _xml_files
        LIST_DIRECTORIES false
        "${_fom_dir}/*.xml"
      )
    endforeach()

    if(_arg_HLA_MAPPINGS_FILE)
      set(_abs_mappings)
      foreach(_mappings_file ${_arg_HLA_MAPPINGS_FILE})
        get_filename_component(_abs_mapping_file ${_mappings_file} ABSOLUTE)
        list(APPEND _abs_mappings ${_abs_mapping_file})
      endforeach()

      set_property(
        TARGET ${_arg_TARGET}
        APPEND
        PROPERTY HLA_MAPPINGS ${_abs_mappings}
      )
    endif()

    if(_arg_HLA_EXTENSIONS_FILE)
      set(_abs_extensions)
      foreach(_extensions_file ${_arg_HLA_EXTENSIONS_FILE})
        get_filename_component(_abs_extensions_file ${_extensions_file} ABSOLUTE)
        list(APPEND _abs_extensions ${_abs_extensions_file})
      endforeach()

      set_property(
        TARGET ${_arg_TARGET}
        APPEND
        PROPERTY HLA_EXTENSIONS ${_abs_extensions}
      )
    endif()
  endif()

endfunction()

# Convenience wrapper for sen_generate_code() that generates C++ code (the default).
# Accepts the same arguments as sen_generate_code() except LANG, which is fixed to cpp.
macro(sen_generate_cpp)
  sen_generate_code(${ARGV})
endmacro()

# Convenience wrapper for sen_generate_code() that generates Python bindings.
# Accepts the same arguments as sen_generate_code() except LANG, which is fixed to py.
macro(sen_generate_python)
  sen_generate_code(${ARGV} LANG py)
endmacro()

# Generates a PlantUML diagram from STL or HLA FOM files.
# Creates a custom target that runs the diagram generator on demand.
#
# sen_generate_uml(
#   TARGET <name>
#     Name of the custom CMake target that triggers diagram generation.
#
#   OUT <file>
#     Path to the output .puml file to be written.
#
#   [BASE_PATH <path>]
#     Root directory for import resolution. Defaults to CMAKE_CURRENT_SOURCE_DIR.
#
#   [STL_FILES <files...>]
#     Sen Type Language (.stl) files to diagram. Mutually exclusive with HLA_FOM_DIRS.
#
#   [HLA_FOM_DIRS <dirs...>]
#     Directories containing HLA FOM XML files to diagram.
#     Mutually exclusive with STL_FILES.
#
#   [HLA_MAPPINGS_FILE <files...>]
#     HLA mapping files forwarded to the diagram generator. Requires HLA_FOM_DIRS.
#
#   [HLA_EXTENSIONS_FILE <files...>]
#     XML files, or directories of them, that add members to types the FOM declares.
#     Requires HLA_FOM_DIRS.
#
#   [CLASSES_ONLY]
#     Include only class and interface definitions in the diagram.
#     Omits primitive types, structs, and enumerations.
#
#   [TYPES_ONLY]
#     Include only type definitions (structs, enums, aliases).
#     Omits class and interface diagrams.
#
#   [TYPES_ONLY_NO_ENUMS]
#     Like TYPES_ONLY but also omits the individual enumerator values,
#     showing only the enum names.
function(sen_generate_uml)
  sen_codegen_tool_depends(_tool_depends)

  set(_options CLASSES_ONLY TYPES_ONLY TYPES_ONLY_NO_ENUMS)
  set(_one_value_args TARGET BASE_PATH OUT)
  set(_multi_value_args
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
    message(FATAL_ERROR "sen_generate_uml: no TARGET set")
  endif()

  if(NOT _arg_OUT)
    message(FATAL_ERROR "sen_generate_uml: no OUT set")
  endif()

  if(_arg_STL_FILES AND _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_uml: STL_FILES and HLA_FOM_DIRS cannot be present at the same time")
  endif()

  if(_arg_HLA_MAPPINGS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_uml: HLA_MAPPINGS_FILE is defined, but no HLA_FOM_DIRS were specified")
  endif()

  if(_arg_HLA_EXTENSIONS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_uml: HLA_EXTENSIONS_FILE is defined, but no HLA_FOM_DIRS were specified")
  endif()

  set(_flags)
  if(_arg_CLASSES_ONLY)
    set(_flags --only-classes)
  elseif(_arg_TYPES_ONLY)
    set(_flags --only-types)
  elseif(_arg_TYPES_ONLY_NO_ENUMS)
    set(_flags --only-types --no-enumerators)
  endif()

  # get the absolute base path
  if(_arg_BASE_PATH)
    get_filename_component(_abs_base_path ${_arg_BASE_PATH} ABSOLUTE)
  else()
    set(_abs_base_path ${CMAKE_CURRENT_SOURCE_DIR})
  endif()

  if(_arg_STL_FILES)
    set(_stl_files ${_arg_STL_FILES})

    foreach(_stl_file ${_stl_files})
      get_filename_component(_abs_stl_file ${_stl_file} ABSOLUTE)
      list(APPEND _input_files_list ${_abs_stl_file})
    endforeach()

    add_custom_target(
      ${_arg_TARGET}
      COMMAND sen::cli_gen uml stl ${_input_files_list} -i ${_abs_base_path} --output ${_arg_OUT} ${_flags}
      DEPENDS ${_tool_depends} ${_input_files_list}
      WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
      COMMENT "Generating plantuml diagram for ${_input_files_list} in ${_arg_OUT}"
      VERBATIM COMMAND_EXPAND_LISTS
    )
  endif()

  if(_arg_HLA_FOM_DIRS)
    set(_input_xmls)
    set(_abs_fom_dirs)

    # compute _input_xmls and _abs_fom_dirs
    foreach(_fom_dir ${_arg_HLA_FOM_DIRS})
      get_filename_component(_abs_fom_dir ${_fom_dir} ABSOLUTE)
      list(APPEND _abs_fom_dirs ${_abs_fom_dir})

      file(
        GLOB _xml_files
        LIST_DIRECTORIES false
        "${_fom_dir}/*.xml"
      )
      list(APPEND _input_xmls ${_xml_files})
    endforeach()

    set(_mapping_opt)
    if(_arg_HLA_MAPPINGS_FILE)
      get_filename_component(_abs_mapping_file ${_arg_HLA_MAPPINGS_FILE} ABSOLUTE)
      list(APPEND _input_xmls ${_abs_mapping_file})
      set(_mapping_opt "--mappings=${_abs_mapping_file}")
    endif()

    set(_extensions_opt)
    if(_arg_HLA_EXTENSIONS_FILE)
      set(_abs_extensions)
      foreach(_extensions_file ${_arg_HLA_EXTENSIONS_FILE})
        get_filename_component(_abs_extensions_file ${_extensions_file} ABSOLUTE)
        list(APPEND _input_xmls ${_abs_extensions_file})
        list(APPEND _abs_extensions ${_abs_extensions_file})
      endforeach()
      list(
        JOIN
        _abs_extensions
        ","
        _all_extensions
      )
      set(_extensions_opt "--extensions=${_all_extensions}")
    endif()

    add_custom_target(
      ${_arg_TARGET}
      COMMAND sen::cli_gen uml fom ${_mapping_opt} ${_extensions_opt} --directories=${_abs_fom_dirs} --output
              ${_arg_OUT} ${_flags}
      DEPENDS ${_tool_depends} ${_input_xmls}
      WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
      COMMENT "Generating plantuml diagram for ${_arg_HLA_FOM_DIRS} in ${_arg_OUT}"
      VERBATIM COMMAND_EXPAND_LISTS
    )

  endif()
endfunction()

# Generates a browsable HTML reference from STL or HLA FOM files.
# Creates a custom target that runs the reference generator on demand.
#
# sen_generate_html(
#   TARGET <name>
#     Name of the custom CMake target that triggers reference generation.
#
#   OUT <dir>
#     Directory the reference is written into. Unlike the other generators this is a
#     directory, not a file: the reference is index.html plus the assets beside it.
#
#   [TITLE <text>]
#     Name of the model, shown on screen. Defaults to the generator's own.
#
#   [BASE_PATH <path>]
#     Root directory for import resolution. Defaults to CMAKE_CURRENT_SOURCE_DIR.
#
#   [STL_FILES <files...>]
#     Sen Type Language (.stl) files to document. Mutually exclusive with HLA_FOM_DIRS.
#
#   [HLA_FOM_DIRS <dirs...>]
#     Directories containing HLA FOM XML files to document.
#     Mutually exclusive with STL_FILES.
#
#   [HLA_MAPPINGS_FILE <files...>]
#     HLA mapping files forwarded to the generator. Requires HLA_FOM_DIRS.
#
#   [HLA_EXTENSIONS_FILE <files...>]
#     XML files, or directories of them, that add members to types the FOM declares.
#     Requires HLA_FOM_DIRS.
function(sen_generate_html)
  sen_codegen_tool_depends(_tool_depends)

  set(_options)
  set(_one_value_args
      TARGET
      BASE_PATH
      OUT
      TITLE
  )
  set(_multi_value_args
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
    message(FATAL_ERROR "sen_generate_html: no TARGET set")
  endif()

  if(NOT _arg_OUT)
    message(FATAL_ERROR "sen_generate_html: no OUT set")
  endif()

  if(_arg_STL_FILES AND _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_html: STL_FILES and HLA_FOM_DIRS cannot be present at the same time")
  endif()

  if(_arg_HLA_MAPPINGS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_html: HLA_MAPPINGS_FILE is defined, but no HLA_FOM_DIRS were specified")
  endif()

  if(_arg_HLA_EXTENSIONS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(
      FATAL_ERROR "sen_generate_html: HLA_EXTENSIONS_FILE is defined, but no HLA_FOM_DIRS were specified"
    )
  endif()

  set(_title_opt)
  if(_arg_TITLE)
    set(_title_opt --title ${_arg_TITLE})
  endif()

  # get the absolute base path
  if(_arg_BASE_PATH)
    get_filename_component(_abs_base_path ${_arg_BASE_PATH} ABSOLUTE)
  else()
    set(_abs_base_path ${CMAKE_CURRENT_SOURCE_DIR})
  endif()

  if(_arg_STL_FILES)
    set(_input_files_list)

    foreach(_stl_file ${_arg_STL_FILES})
      get_filename_component(_abs_stl_file ${_stl_file} ABSOLUTE)
      list(APPEND _input_files_list ${_abs_stl_file})
    endforeach()

    add_custom_target(
      ${_arg_TARGET}
      COMMAND sen::cli_gen html stl ${_input_files_list} -i ${_abs_base_path} --output ${_arg_OUT}
              ${_title_opt}
      DEPENDS ${_tool_depends} ${_input_files_list}
      WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
      COMMENT "Generating html reference for ${_input_files_list} in ${_arg_OUT}"
      VERBATIM COMMAND_EXPAND_LISTS
    )
  endif()

  if(_arg_HLA_FOM_DIRS)
    set(_input_xmls)
    set(_abs_fom_dirs)

    # compute _input_xmls and _abs_fom_dirs
    foreach(_fom_dir ${_arg_HLA_FOM_DIRS})
      get_filename_component(_abs_fom_dir ${_fom_dir} ABSOLUTE)
      list(APPEND _abs_fom_dirs ${_abs_fom_dir})

      file(
        GLOB _xml_files
        LIST_DIRECTORIES false
        "${_fom_dir}/*.xml"
      )
      list(APPEND _input_xmls ${_xml_files})
    endforeach()

    set(_mapping_opt)
    if(_arg_HLA_MAPPINGS_FILE)
      get_filename_component(_abs_mapping_file ${_arg_HLA_MAPPINGS_FILE} ABSOLUTE)
      list(APPEND _input_xmls ${_abs_mapping_file})
      set(_mapping_opt "--mappings=${_abs_mapping_file}")
    endif()

    set(_extensions_opt)
    if(_arg_HLA_EXTENSIONS_FILE)
      set(_abs_extensions)
      foreach(_extensions_file ${_arg_HLA_EXTENSIONS_FILE})
        get_filename_component(_abs_extensions_file ${_extensions_file} ABSOLUTE)
        list(APPEND _input_xmls ${_abs_extensions_file})
        list(APPEND _abs_extensions ${_abs_extensions_file})
      endforeach()
      list(
        JOIN
        _abs_extensions
        ","
        _all_extensions
      )
      set(_extensions_opt "--extensions=${_all_extensions}")
    endif()

    add_custom_target(
      ${_arg_TARGET}
      COMMAND sen::cli_gen html fom ${_mapping_opt} ${_extensions_opt} --directories=${_abs_fom_dirs} --output
              ${_arg_OUT} ${_title_opt}
      DEPENDS ${_tool_depends} ${_input_xmls}
      WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
      COMMENT "Generating html reference for ${_arg_HLA_FOM_DIRS} in ${_arg_OUT}"
      VERBATIM COMMAND_EXPAND_LISTS
    )
  endif()
endfunction()

# Generates a typesettable reference from STL or HLA FOM files.
# Creates a custom target that runs the generator on demand, and with PDF a second
# step that compiles the result.
#
# sen_generate_typst(
#   TARGET <name>
#     Name of the custom CMake target that triggers generation.
#
#   OUT <dir>
#     Directory the document is written into. Like the HTML generator this is a
#     directory: document.typ, reference.typ and style.typ are written side by side.
#
#   [TITLE <text>]
#     Name of the model, shown on the running header. Defaults to the generator's own.
#
#   [PDF]
#     Also compile the document. Requires the typst program on PATH; without it the
#     target still writes the .typ files and the compile step is skipped with a note,
#     so a machine that cannot typeset is not a build failure.
#
#   [FRONT_MATTER <file>]
#   [BEFORE_REFERENCE <file>]
#   [AFTER_REFERENCE <file>]
#     Typst files included at those points, for a title page and any pages of your own.
#     Paths are resolved when the document is compiled, not when it is generated.
#
#   [STYLE <file>]
#     Typst file defining the look, replacing the one Sen ships.
#
#   [BASE_PATH <path>]
#     Root directory for import resolution. Defaults to CMAKE_CURRENT_SOURCE_DIR.
#
#   [IMPORT_PATHS <dirs...>]
#     Further roots for import resolution, for a model whose packages are rooted in more
#     than one place. Searched in addition to BASE_PATH.
#
#   [STL_FILES <files...>]
#     Sen Type Language (.stl) files to document. Mutually exclusive with HLA_FOM_DIRS.
#
#   [HLA_FOM_DIRS <dirs...>]
#     Directories containing HLA FOM XML files to document.
#     Mutually exclusive with STL_FILES.
#
#   [HLA_MAPPINGS_FILE <files...>]
#     HLA mapping files forwarded to the generator. Requires HLA_FOM_DIRS.
#
#   [HLA_EXTENSIONS_FILE <files...>]
#     XML files, or directories of them, that add members to types the FOM declares.
#     Requires HLA_FOM_DIRS.
function(sen_generate_typst)
  sen_codegen_tool_depends(_tool_depends)

  set(_options PDF)
  set(_one_value_args
      TARGET
      BASE_PATH
      OUT
      TITLE
      FRONT_MATTER
      BEFORE_REFERENCE
      AFTER_REFERENCE
      STYLE
  )
  set(_multi_value_args
      STL_FILES
      HLA_FOM_DIRS
      HLA_MAPPINGS_FILE
      HLA_EXTENSIONS_FILE
      IMPORT_PATHS
  )

  cmake_parse_arguments(
    _arg
    "${_options}"
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )

  if(NOT _arg_TARGET)
    message(FATAL_ERROR "sen_generate_typst: no TARGET set")
  endif()

  if(NOT _arg_OUT)
    message(FATAL_ERROR "sen_generate_typst: no OUT set")
  endif()

  if(_arg_STL_FILES AND _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_typst: STL_FILES and HLA_FOM_DIRS cannot be present at the same time")
  endif()

  if(_arg_HLA_MAPPINGS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_typst: HLA_MAPPINGS_FILE is defined, but no HLA_FOM_DIRS were specified")
  endif()

  if(_arg_HLA_EXTENSIONS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(
      FATAL_ERROR "sen_generate_typst: HLA_EXTENSIONS_FILE is defined, but no HLA_FOM_DIRS were specified"
    )
  endif()

  set(_opts)
  if(_arg_TITLE)
    list(
      APPEND
      _opts
      --title
      ${_arg_TITLE}
    )
  endif()

  # Absolute, so the page is found from the build directory. The generator copies it in
  # beside the document, because typst resolves an include against the document's own
  # directory and refuses a path that climbs out of it.
  foreach(
    _point
    FRONT_MATTER
    BEFORE_REFERENCE
    AFTER_REFERENCE
    STYLE
  )
    if(_arg_${_point})
      get_filename_component(_abs_point ${_arg_${_point}} ABSOLUTE)
      string(TOLOWER ${_point} _flag)
      string(
        REPLACE "_"
                "-"
                _flag
                ${_flag}
      )
      list(
        APPEND
        _opts
        --${_flag}
        ${_abs_point}
      )
    endif()
  endforeach()

  if(_arg_BASE_PATH)
    get_filename_component(_abs_base_path ${_arg_BASE_PATH} ABSOLUTE)
  else()
    set(_abs_base_path ${CMAKE_CURRENT_SOURCE_DIR})
  endif()

  # A model whose packages are rooted in more than one place needs more than one
  # root: each component resolves its imports against its own directory. Repeating
  # the flag rather than relying on one greedy -i, which would swallow what follows.
  set(_abs_import_paths)
  foreach(_import_path ${_arg_IMPORT_PATHS})
    get_filename_component(_abs_import_path ${_import_path} ABSOLUTE)
    list(
      APPEND
      _abs_import_paths
      -i
      ${_abs_import_path}
    )
  endforeach()

  if(_arg_STL_FILES)
    set(_input_files_list)

    foreach(_stl_file ${_arg_STL_FILES})
      get_filename_component(_abs_stl_file ${_stl_file} ABSOLUTE)
      list(APPEND _input_files_list ${_abs_stl_file})
    endforeach()

    add_custom_target(
      ${_arg_TARGET}
      COMMAND sen::cli_gen typst stl ${_input_files_list} -i ${_abs_base_path} ${_abs_import_paths} --output
              ${_arg_OUT} ${_opts}
      DEPENDS ${_tool_depends} ${_input_files_list}
      WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
      COMMENT "Generating typst reference for ${_input_files_list} in ${_arg_OUT}"
      VERBATIM COMMAND_EXPAND_LISTS
    )
  endif()

  if(_arg_HLA_FOM_DIRS)
    set(_input_xmls)
    set(_abs_fom_dirs)

    foreach(_fom_dir ${_arg_HLA_FOM_DIRS})
      get_filename_component(_abs_fom_dir ${_fom_dir} ABSOLUTE)
      list(APPEND _abs_fom_dirs ${_abs_fom_dir})

      file(
        GLOB _xml_files
        LIST_DIRECTORIES false
        "${_fom_dir}/*.xml"
      )
      list(APPEND _input_xmls ${_xml_files})
    endforeach()

    set(_mapping_opt)
    if(_arg_HLA_MAPPINGS_FILE)
      get_filename_component(_abs_mapping_file ${_arg_HLA_MAPPINGS_FILE} ABSOLUTE)
      list(APPEND _input_xmls ${_abs_mapping_file})
      set(_mapping_opt "--mappings=${_abs_mapping_file}")
    endif()

    set(_extensions_opt)
    if(_arg_HLA_EXTENSIONS_FILE)
      set(_abs_extensions)
      foreach(_extensions_file ${_arg_HLA_EXTENSIONS_FILE})
        get_filename_component(_abs_extensions_file ${_extensions_file} ABSOLUTE)
        list(APPEND _input_xmls ${_abs_extensions_file})
        list(APPEND _abs_extensions ${_abs_extensions_file})
      endforeach()
      list(
        JOIN
        _abs_extensions
        ","
        _all_extensions
      )
      set(_extensions_opt "--extensions=${_all_extensions}")
    endif()

    add_custom_target(
      ${_arg_TARGET}
      COMMAND sen::cli_gen typst fom ${_mapping_opt} ${_extensions_opt} --directories=${_abs_fom_dirs} --output
              ${_arg_OUT} ${_opts}
      DEPENDS ${_tool_depends} ${_input_xmls}
      WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
      COMMENT "Generating typst reference for ${_arg_HLA_FOM_DIRS} in ${_arg_OUT}"
      VERBATIM COMMAND_EXPAND_LISTS
    )
  endif()

  if(_arg_PDF AND TARGET ${_arg_TARGET})
    find_program(SEN_TYPST_EXECUTABLE typst)
    if(SEN_TYPST_EXECUTABLE)
      add_custom_command(
        TARGET ${_arg_TARGET}
        POST_BUILD
        COMMAND ${SEN_TYPST_EXECUTABLE} compile ${_arg_OUT}/document.typ ${_arg_OUT}/reference.pdf
        COMMENT "Compiling ${_arg_OUT}/reference.pdf"
        VERBATIM
      )
    else()
      message(STATUS "sen_generate_typst: typst not found, ${_arg_TARGET} writes .typ only")
    endif()
  endif()
endfunction()

# Writes a C# project that compiles the generated sources in the gen folder beside it for both target frameworks, as
# Sen writes every C# project it generates. A Directory.Build.props beside it puts the output in the artifacts folder
# there, and keeps out the MSBuild files of the folders above, which belong to another build. Each assembly gets its
# XML documentation; a member its model leaves undescribed is not an error.
#
# sen_write_cs_project(
#   PROJECT <file>
#     The project file to write.
#
#   ASSEMBLY_NAME <name>
#     The assembly's file name, without .dll.
#
#   [ROOT_NAMESPACE <namespace>]
#     The project's root namespace.
#
#   [VERSION <version>]
#     The assembly's version; .NET's default, 1.0.0.0, without it.
#
#   [REFERENCES <items>]
#     The project's references, as MSBuild items.
# )
function(sen_write_cs_project)
  set(_one_value_args
      PROJECT
      ASSEMBLY_NAME
      ROOT_NAMESPACE
      VERSION
      REFERENCES
  )
  cmake_parse_arguments(
    _arg
    ""
    "${_one_value_args}"
    ""
    ${ARGN}
  )
  if(_arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "sen_write_cs_project: unknown arguments: ${_arg_UNPARSED_ARGUMENTS}")
  endif()
  if(NOT _arg_PROJECT OR NOT _arg_ASSEMBLY_NAME)
    message(FATAL_ERROR "sen_write_cs_project: PROJECT and ASSEMBLY_NAME are required")
  endif()

  get_filename_component(_dir ${_arg_PROJECT} DIRECTORY)
  file(
    GENERATE
    OUTPUT ${_dir}/Directory.Build.props
    CONTENT
      "<Project>
  <PropertyGroup>
    <UseArtifactsOutput>true</UseArtifactsOutput>
    <ArtifactsPath Condition=\"'$(ArtifactsPath)' == ''\">$(MSBuildThisFileDirectory)artifacts</ArtifactsPath>
    <ImportDirectoryBuildTargets>false</ImportDirectoryBuildTargets>
    <ImportDirectoryPackagesProps>false</ImportDirectoryPackagesProps>
  </PropertyGroup>
</Project>
"
  )
  set(_properties)
  if(_arg_ROOT_NAMESPACE)
    string(APPEND _properties "    <RootNamespace>${_arg_ROOT_NAMESPACE}</RootNamespace>\n")
  endif()
  if(_arg_VERSION)
    string(APPEND _properties "    <Version>${_arg_VERSION}</Version>\n")
  endif()
  file(
    GENERATE
    OUTPUT ${_arg_PROJECT}
    CONTENT
      "<Project Sdk=\"Microsoft.NET.Sdk\">
  <PropertyGroup>
    <TargetFrameworks>netstandard2.0;net8.0</TargetFrameworks>
    <AssemblyName>${_arg_ASSEMBLY_NAME}</AssemblyName>
${_properties}    <LangVersion>9.0</LangVersion>
    <Nullable>disable</Nullable>
    <ImplicitUsings>disable</ImplicitUsings>
    <TreatWarningsAsErrors>true</TreatWarningsAsErrors>
    <Deterministic>true</Deterministic>
    <Optimize>true</Optimize>
    <EnableDefaultCompileItems>false</EnableDefaultCompileItems>
    <GenerateDocumentationFile>true</GenerateDocumentationFile>
    <NoWarn>$(NoWarn);CS1591</NoWarn>
  </PropertyGroup>
  <ItemGroup>
    <Compile Include=\"gen/**/*.cs\" />
  </ItemGroup>
  <ItemGroup>
${_arg_REFERENCES}  </ItemGroup>
</Project>
"
  )
endfunction()

# Builds a C# project with dotnet into an artifacts folder, behind a custom target, and gives what it writes for each
# target framework: the assembly and its XML documentation, which the project must generate. One dotnet runs at a
# time, since two starting together race on NuGet's first-run migration and one of them dies: Ninja keeps them apart
# with the job pool sen_dotnet, and under any other generator each target made here waits for the one made before it.
#
# sen_dotnet_build(
#   TARGET <name>
#     The custom target that builds the project.
#
#   PROJECT <file>
#     The project file.
#
#   ARTIFACTS <dir>
#     The artifacts folder the build writes to.
#
#   ASSEMBLY_NAME <name>
#     The assembly's file name, without .dll.
#
#   [DEPENDS <files...>]
#     What the build reads besides the project file.
#
#   OUTPUTS_VAR <variable>
#     Set to the netstandard2.0 assembly, the net8.0 assembly, then their XML documentation, in that order.
# )
function(sen_dotnet_build)
  set(_one_value_args
      TARGET
      PROJECT
      ARTIFACTS
      ASSEMBLY_NAME
      OUTPUTS_VAR
  )
  cmake_parse_arguments(
    _arg
    ""
    "${_one_value_args}"
    "DEPENDS"
    ${ARGN}
  )
  if(_arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "sen_dotnet_build: unknown arguments: ${_arg_UNPARSED_ARGUMENTS}")
  endif()
  foreach(
    _required
    TARGET
    PROJECT
    ARTIFACTS
    ASSEMBLY_NAME
    OUTPUTS_VAR
  )
    if(NOT _arg_${_required})
      message(FATAL_ERROR "sen_dotnet_build: ${_required} is required")
    endif()
  endforeach()
  if(NOT DOTNET_EXEC)
    find_program(DOTNET_EXEC NAMES dotnet)
  endif()
  if(NOT DOTNET_EXEC)
    message(
      FATAL_ERROR
        "sen_dotnet_build: dotnet is not found, so ${_arg_TARGET} cannot be built. Install the .NET 8 SDK."
    )
  endif()

  get_property(_pools GLOBAL PROPERTY JOB_POOLS)
  if(NOT
     _pools
     MATCHES
     "(^|;)sen_dotnet="
  )
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS sen_dotnet=1)
  endif()

  # The artifacts layout puts each project's output in bin/<project>/release_<framework>.
  get_filename_component(_project_name ${_arg_PROJECT} NAME_WLE)
  set(_bin ${_arg_ARTIFACTS}/bin/${_project_name})
  set(_outputs)
  foreach(_extension dll xml)
    foreach(_framework netstandard2.0 net8.0)
      list(APPEND _outputs ${_bin}/release_${_framework}/${_arg_ASSEMBLY_NAME}.${_extension})
    endforeach()
  endforeach()
  add_custom_command(
    OUTPUT ${_outputs}
    COMMAND ${CMAKE_COMMAND} -E env DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 ${DOTNET_EXEC} build
            ${_arg_PROJECT} -c Release --nologo -v minimal -p:ArtifactsPath=${_arg_ARTIFACTS}
    DEPENDS ${_arg_PROJECT} ${_arg_DEPENDS}
    JOB_POOL sen_dotnet
    COMMENT "Compiling the C# assembly ${_arg_ASSEMBLY_NAME} for both target frameworks -> ${_arg_ARTIFACTS}"
    VERBATIM
  )
  add_custom_target(${_arg_TARGET} ALL DEPENDS ${_outputs})
  if(NOT
     CMAKE_GENERATOR
     MATCHES
     "Ninja"
  )
    get_property(_previous GLOBAL PROPERTY SEN_DOTNET_LAST_TARGET)
    if(_previous AND TARGET ${_previous})
      add_dependencies(${_arg_TARGET} ${_previous})
    endif()
    set_property(GLOBAL PROPERTY SEN_DOTNET_LAST_TARGET ${_arg_TARGET})
  endif()
  set(${_arg_OUTPUTS_VAR}
      ${_outputs}
      PARENT_SCOPE
  )
endfunction()

# Generates the C# sources of a package from STL or HLA FOM files and compiles them into one assembly with
# dotnet, against Sen's C# runtime and the assemblies of the packages it imports. Creates a custom target.
#
# sen_generate_cs(
#   TARGET <name>
#     Name of the custom CMake target. The assembly takes the same name unless ASSEMBLY gives one.
#
#   [ASSEMBLY <name>]
#     Name of the assembly, the namespace of its Package class, and of its project file. The file is
#     <name>.CSharp.dll, so it never shares a module name with the package's native library on Windows.
#
#   [BASE_PATH <path>]
#     Root directory for import resolution. Defaults to CMAKE_CURRENT_SOURCE_DIR. With PACKAGE, the STL files sit under
#     it, and it is the package's own BASE_PATH, which places its generated headers.
#
#   [IMPORT_PATHS <dirs...>]
#     Further roots for import resolution, such as the directory of a FOM an STL file imports.
#
#   [STL_FILES <files...>]
#     Sen Type Language (.stl) files to generate from, each under BASE_PATH. Mutually exclusive with HLA_FOM_DIRS.
#
#   [HLA_FOM_DIRS <dirs...>]
#     Directories containing HLA FOM XML files to generate from. Mutually exclusive with STL_FILES. The HLA set every
#     FOM shares, in package hla, is not written: it is Sen.Hla's, which the assembly references.
#
#   [HLA_MAPPINGS_FILE <files...>]
#     HLA mapping files forwarded to the generator. Requires HLA_FOM_DIRS.
#
#   [HLA_EXTENSIONS_FILE <files...>]
#     XML files, or directories of them, that add members to types the FOM declares: the package's own, so both
#     describe the same classes. Requires HLA_FOM_DIRS.
#
#   [CODEGEN_SETTINGS <file>]
#     The settings file the package's C++ is generated with, so both describe the same classes.
#
#   [NAMESPACES <package.prefix=CSharp.Namespace>...]
#     Packages placed under another namespace than their own, for a package whose own would clash.
#
#   [REFERENCES <targets...>]
#     Other sen_generate_cs targets whose types this package uses.
#
#   [PACKAGE <target>]
#     The package (add_sen_package) these types compile in. Builds its glue, <PACKAGE>_c, from the same inputs: the
#     library a C# process links and publishes the package's classes through. Needs Sen's C library, and a package
#     built with PUBLIC_SYMBOLS.
#
#   [VERSION <version>]
#     The assembly's version. Defaults to the project's version.
# )
#
# The generator writes one C# file per input file, under <binary dir>/<TARGET>/gen, an STL file's in its own
# directory relative to BASE_PATH. The compile needs dotnet and the C# runtime: Sen's own bindings/cs in its build,
# or the assemblies an installed Sen carries. Without either the target writes the .cs files and the compile is
# skipped with a note. The compile runs through sen_dotnet_build, one dotnet at a time. The project file is recorded
# on the target as SEN_CS_PROJECT, and the assemblies and their XML documentation as SEN_CS_OUTPUTS.
function(sen_generate_cs)
  sen_codegen_tool_depends(_tool_depends)
  set(_one_value_args
      TARGET
      ASSEMBLY
      BASE_PATH
      CODEGEN_SETTINGS
      PACKAGE
      VERSION
  )
  set(_multi_value_args
      STL_FILES
      HLA_FOM_DIRS
      HLA_MAPPINGS_FILE
      HLA_EXTENSIONS_FILE
      IMPORT_PATHS
      NAMESPACES
      REFERENCES
  )
  cmake_parse_arguments(
    _arg
    ""
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )
  if(_arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "sen_generate_cs: unknown arguments: ${_arg_UNPARSED_ARGUMENTS}")
  endif()
  if(NOT _arg_TARGET)
    message(FATAL_ERROR "sen_generate_cs: no TARGET set")
  endif()
  if(_arg_STL_FILES AND _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_cs: STL_FILES and HLA_FOM_DIRS cannot be present at the same time")
  endif()
  if(NOT _arg_STL_FILES AND NOT _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_cs: neither STL_FILES nor HLA_FOM_DIRS set")
  endif()
  if(_arg_HLA_MAPPINGS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_cs: HLA_MAPPINGS_FILE is defined, but no HLA_FOM_DIRS were specified")
  endif()
  if(_arg_HLA_EXTENSIONS_FILE AND NOT _arg_HLA_FOM_DIRS)
    message(FATAL_ERROR "sen_generate_cs: HLA_EXTENSIONS_FILE is defined, but no HLA_FOM_DIRS were specified")
  endif()
  # The glue calls the package's generated code, which only PUBLIC_SYMBOLS exports. A package that does not record
  # the flag, one not made by add_sen_package in this build, is not checked.
  if(_arg_PACKAGE AND TARGET ${_arg_PACKAGE})
    get_target_property(_public_symbols ${_arg_PACKAGE} SEN_PUBLIC_SYMBOLS)
    if(_public_symbols STREQUAL "NO")
      message(
        FATAL_ERROR
          "sen_generate_cs: PACKAGE ${_arg_PACKAGE} is built without PUBLIC_SYMBOLS. Its C# glue calls "
          "the package's generated code, which only PUBLIC_SYMBOLS exports: add it to the package's "
          "add_sen_package."
      )
    endif()
  endif()

  set(_assembly ${_arg_TARGET})
  if(_arg_ASSEMBLY)
    set(_assembly ${_arg_ASSEMBLY})
  endif()
  # Windows matches module names without case, so Airfield.dll and the package's airfield.dll would be one module.
  set(_assembly_file ${_assembly}.CSharp)

  set(_dir ${CMAKE_CURRENT_BINARY_DIR}/${_arg_TARGET})
  set(_gen_dir ${_dir}/gen)
  set(_stamp ${_dir}/generated.stamp)

  # A referenced package's namespace mappings hold here too, and its sources, its own references' included, are this
  # one's inputs: this package's C# spells the referenced types and inlines how to read them, and its glue hosts their
  # members.
  # The assembly compiles against every model it uses, directly or through another, and against Sen.Hla where any of
  # them, or this one, is a FOM model: C# needs the assembly of each base class.
  set(_namespaces ${_arg_NAMESPACES})
  set(_reference_sources)
  set(_closure)
  set(_uses_hla FALSE)
  if(_arg_HLA_FOM_DIRS)
    set(_uses_hla TRUE)
  endif()
  foreach(_reference ${_arg_REFERENCES})
    get_target_property(_reference_namespaces ${_reference} SEN_CS_NAMESPACES)
    get_target_property(_reference_stamp ${_reference} SEN_CS_STAMP)
    get_target_property(_reference_inputs ${_reference} SEN_CS_SOURCES)
    get_target_property(_reference_closure ${_reference} SEN_CS_CLOSURE)
    get_target_property(_reference_uses_hla ${_reference} SEN_CS_USES_HLA)
    if(NOT _reference_stamp)
      message(FATAL_ERROR "sen_generate_cs: ${_reference} is not a sen_generate_cs target")
    endif()
    if(_reference_namespaces)
      list(APPEND _namespaces ${_reference_namespaces})
    endif()
    if(_reference_inputs)
      list(APPEND _reference_sources ${_reference_inputs})
    endif()
    list(APPEND _closure ${_reference})
    if(_reference_closure)
      list(APPEND _closure ${_reference_closure})
    endif()
    if(_reference_uses_hla)
      set(_uses_hla TRUE)
    endif()
  endforeach()
  if(_closure)
    list(REMOVE_DUPLICATES _closure)
  endif()
  # A FOM model's HLA set, the root object class and an optional of each basic type, is Sen.Hla's, shipped beside the
  # runtime, so two FOM models in one program share one copy of it.
  set(_hla_provided)
  if(_arg_HLA_FOM_DIRS)
    foreach(_mapping ${_arg_NAMESPACES})
      if(_mapping MATCHES "^hla=")
        message(
          FATAL_ERROR
            "sen_generate_cs: the hla package's types are Sen.Hla's, so NAMESPACES cannot place them: "
            "${_mapping}"
        )
      endif()
    endforeach()
    list(APPEND _namespaces hla=Sen.Hla)
    set(_hla_provided --provided hla)
  endif()
  if(_namespaces)
    list(REMOVE_DUPLICATES _namespaces)
  endif()

  set(_opts -o ${_gen_dir} ${_hla_provided})
  foreach(_mapping ${_namespaces})
    list(
      APPEND
      _opts
      -n
      ${_mapping}
    )
  endforeach()
  # The assembly's Package class carries the token the glue embeds, from the same inputs.
  if(_arg_PACKAGE)
    list(
      APPEND
      _opts
      -p
      ${_arg_PACKAGE}
      --package-namespace
      ${_assembly}
    )
  endif()

  set(_settings_opt)
  set(_settings_dep)
  if(_arg_CODEGEN_SETTINGS)
    get_filename_component(_settings_dep ${_arg_CODEGEN_SETTINGS} ABSOLUTE)
    set(_settings_opt --settings ${_settings_dep})
  endif()

  if(_arg_STL_FILES)
    if(_arg_BASE_PATH)
      get_filename_component(_abs_base_path ${_arg_BASE_PATH} ABSOLUTE)
    else()
      set(_abs_base_path ${CMAKE_CURRENT_SOURCE_DIR})
    endif()
    set(_import_opts -i ${_abs_base_path})
    foreach(_import ${_arg_IMPORT_PATHS})
      get_filename_component(_abs_import ${_import} ABSOLUTE)
      list(
        APPEND
        _import_opts
        -i
        ${_abs_import}
      )
    endforeach()
    # Each file's C# and glue are written in its directory relative to the base path, as Sen runs its C++ generator
    # for each file in its own directory.
    set(_inputs)
    set(_rel_inputs)
    foreach(_stl_file ${_arg_STL_FILES})
      get_filename_component(_abs_stl_file ${_stl_file} ABSOLUTE)
      file(
        RELATIVE_PATH
        _rel_input
        ${_abs_base_path}
        ${_abs_stl_file}
      )
      if(_rel_input MATCHES "^\\.\\./" OR IS_ABSOLUTE "${_rel_input}")
        message(
          FATAL_ERROR "sen_generate_cs: STL files are taken under BASE_PATH, and ${_abs_stl_file} is not"
        )
      endif()
      list(APPEND _inputs ${_abs_stl_file})
      list(APPEND _rel_inputs ${_rel_input})
    endforeach()
    set(_generate
        sen::cli_gen
        cs
        ${_opts}
        --relative-to
        ${_abs_base_path}
        stl
        ${_settings_opt}
        ${_inputs}
        ${_import_opts}
    )
  else()
    set(_inputs)
    set(_abs_fom_dirs)
    set(_fom_xml_files)
    foreach(_fom_dir ${_arg_HLA_FOM_DIRS})
      get_filename_component(_abs_fom_dir ${_fom_dir} ABSOLUTE)
      list(APPEND _abs_fom_dirs ${_abs_fom_dir})
      # This list becomes the glue's OUTPUT, so without CONFIGURE_DEPENDS a FOM file added after configuring gets
      # no glue to compile.
      file(
        GLOB _xml_files
        LIST_DIRECTORIES false
        CONFIGURE_DEPENDS "${_abs_fom_dir}/*.xml"
      )
      list(APPEND _inputs ${_xml_files})
      list(APPEND _fom_xml_files ${_xml_files})
    endforeach()
    set(_mapping_opt)
    if(_arg_HLA_MAPPINGS_FILE)
      set(_abs_mappings)
      foreach(_mappings_file ${_arg_HLA_MAPPINGS_FILE})
        get_filename_component(_abs_mapping ${_mappings_file} ABSOLUTE)
        list(APPEND _abs_mappings ${_abs_mapping})
      endforeach()
      list(APPEND _inputs ${_abs_mappings})
      list(
        JOIN
        _abs_mappings
        ","
        _all_mappings
      )
      set(_mapping_opt "--mappings=${_all_mappings}")
    endif()
    set(_extensions_opt)
    if(_arg_HLA_EXTENSIONS_FILE)
      set(_abs_extensions)
      foreach(_extensions_file ${_arg_HLA_EXTENSIONS_FILE})
        get_filename_component(_abs_extension ${_extensions_file} ABSOLUTE)
        list(APPEND _abs_extensions ${_abs_extension})
      endforeach()
      list(APPEND _inputs ${_abs_extensions})
      list(
        JOIN
        _abs_extensions
        ","
        _all_extensions
      )
      set(_extensions_opt "--extensions=${_all_extensions}")
    endif()
    set(_generate
        sen::cli_gen
        cs
        ${_opts}
        fom
        ${_settings_opt}
        ${_mapping_opt}
        ${_extensions_opt}
        --directories=${_abs_fom_dirs}
    )
  endif()

  # The C# generation and the glue depend on these files, which they read, and not on a reference's generation: CMake
  # gives another target's output no target-level dependency, only a file one across directories and a copy of its
  # rule within one, which Make and Xcode mishandle.
  set(_sources ${_inputs} ${_settings_dep} ${_reference_sources})
  list(REMOVE_DUPLICATES _sources)

  # The glue is C++ and needs no dotnet. One run over every input, so its contract token covers the whole package;
  # each input's glue is a unit of its own, so a large FOM compiles in parallel.
  if(_arg_PACKAGE)
    if(NOT TARGET ${_arg_PACKAGE})
      message(FATAL_ERROR "sen_generate_cs: PACKAGE ${_arg_PACKAGE} is not a target")
    endif()
    # Sen's C library: sen::c in Sen's own build, sen::sen_c from an installed Sen.
    if(TARGET sen::c)
      set(_c_library sen::c)
    elseif(TARGET sen::sen_c)
      set(_c_library sen::sen_c)
    else()
      message(FATAL_ERROR "sen_generate_cs: PACKAGE needs Sen's C library, and this Sen was built without it")
    endif()
    set(_glue_dir ${_dir}/glue)
    # Named as the generator names them: an STL file's path under the base path, as Sen runs its C++ generator for
    # each file in its own directory; or the lower-cased FOM directory and XML names as Sen names its own C++, with the
    # FOM's root types in hla.stl.
    set(_glue_sources ${_glue_dir}/${_arg_PACKAGE}.glue_package.cpp)
    if(_arg_STL_FILES)
      foreach(_rel_input ${_rel_inputs})
        list(APPEND _glue_sources ${_glue_dir}/${_rel_input}.glue.cpp)
      endforeach()
    else()
      list(APPEND _glue_sources ${_glue_dir}/hla.stl.glue.cpp)
      foreach(_xml_file ${_fom_xml_files})
        get_filename_component(_xml_dir ${_xml_file} DIRECTORY)
        get_filename_component(_xml_dir_name ${_xml_dir} NAME)
        get_filename_component(_xml_name ${_xml_file} NAME)
        string(TOLOWER "${_xml_dir_name}/${_xml_name}" _xml_glue)
        list(APPEND _glue_sources ${_glue_dir}/${_xml_glue}.glue.cpp)
      endforeach()
    endif()
    set(_glue_opts
        -o
        ${_glue_dir}
        -p
        ${_arg_PACKAGE}
    )
    if(_arg_STL_FILES)
      # Each file's generated header is included from its directory under the base path.
      set(_glue_generate
          sen::cli_gen
          glue
          ${_glue_opts}
          --relative-to
          ${_abs_base_path}
          stl
          ${_settings_opt}
          ${_inputs}
          ${_import_opts}
      )
    else()
      set(_glue_generate
          sen::cli_gen
          glue
          ${_glue_opts}
          fom
          ${_settings_opt}
          ${_mapping_opt}
          ${_extensions_opt}
          --directories=${_abs_fom_dirs}
      )
    endif()
    add_custom_command(
      OUTPUT ${_glue_sources}
      COMMAND ${CMAKE_COMMAND} -E rm -rf ${_glue_dir}
      COMMAND ${_glue_generate}
      DEPENDS ${_tool_depends} ${_sources}
      WORKING_DIRECTORY ${_dir}
      COMMENT "Generating the glue of ${_arg_PACKAGE} in ${_glue_dir}"
      VERBATIM COMMAND_EXPAND_LISTS
    )
    add_library(${_arg_PACKAGE}_c SHARED ${_glue_sources})
    sen_configure_target(${_arg_PACKAGE}_c)
    # Hidden as Sen's packages are, so only the C entry points are exported.
    set_target_properties(
      ${_arg_PACKAGE}_c PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES
    )
    # The C# runtime names the glue's file itself (bindings/cs/Sen/Interop/Glue.cs): lib<package>_c.so or .dylib, and
    # <package>_c.dll. A project's prefix or postfix for a configuration would hide it.
    if(WIN32)
      set(_glue_prefix "")
    else()
      set(_glue_prefix lib)
    endif()
    set_target_properties(${_arg_PACKAGE}_c PROPERTIES OUTPUT_NAME ${_arg_PACKAGE}_c PREFIX "${_glue_prefix}")
    foreach(
      _config
      Debug
      Release
      RelWithDebInfo
      MinSizeRel
      ${CMAKE_CONFIGURATION_TYPES}
      ${CMAKE_BUILD_TYPE}
    )
      string(TOUPPER "${_config}" _config)
      set_property(TARGET ${_arg_PACKAGE}_c PROPERTY ${_config}_POSTFIX "")
    endforeach()
    target_link_libraries(${_arg_PACKAGE}_c PRIVATE ${_arg_PACKAGE} ${_c_library} sen::kernel)
    sen_skip_linting(${_glue_sources})
  endif()

  # The directory is emptied first, so a type or a file that is gone leaves no source behind to compile.
  add_custom_command(
    OUTPUT ${_stamp}
    COMMAND ${CMAKE_COMMAND} -E rm -rf ${_gen_dir}
    COMMAND ${_generate}
    COMMAND ${CMAKE_COMMAND} -E touch ${_stamp}
    DEPENDS ${_tool_depends} ${_sources}
    WORKING_DIRECTORY ${_dir}
    COMMENT "Generating the C# of ${_arg_TARGET} in ${_gen_dir}"
    VERBATIM COMMAND_EXPAND_LISTS
  )

  # The runtime: the assemblies Sen's own build makes, or those an installed Sen carries.
  get_property(_runtime_outputs GLOBAL PROPERTY SEN_CS_RUNTIME_OUTPUTS)
  get_property(_installed_runtime GLOBAL PROPERTY SEN_CS_INSTALLED_RUNTIME)
  if(NOT _runtime_outputs AND NOT _installed_runtime)
    message(
      STATUS
        "sen_generate_cs: this Sen is built without its C# runtime; ${_arg_TARGET} writes its sources only"
    )
    add_custom_target(${_arg_TARGET} ALL DEPENDS ${_stamp})
    set_target_properties(
      ${_arg_TARGET}
      PROPERTIES SEN_CS_STAMP ${_stamp}
                 SEN_CS_NAMESPACES "${_namespaces}"
                 SEN_CS_SOURCES "${_sources}"
                 SEN_CS_CLOSURE "${_closure}"
                 SEN_CS_USES_HLA ${_uses_hla}
    )
    return()
  endif()

  # In Sen's own build each reference is a project, with the artifacts folder its own build wrote: MSBuild finds it
  # built and builds nothing again, and a program that references this project gets these as projects too, so none is
  # copied beside this assembly. An installed Sen has no projects, and its assemblies are referenced by path.
  set(_references)
  set(_reference_deps)
  set(_reference_projects)
  set(_reference_assemblies)
  if(_runtime_outputs)
    get_property(_runtime_project GLOBAL PROPERTY SEN_CS_RUNTIME_PROJECT)
    list(APPEND _reference_projects ${_runtime_project})
    list(
      GET
      _runtime_outputs
      0
      _built
    )
    list(APPEND _reference_assemblies ${_built})
    list(APPEND _reference_deps ${_runtime_outputs})
  else()
    # Sen.dll's netstandard2.0 build needs System.Memory, as Sen.csproj says, which a reference by path does not bring.
    string(
      APPEND
      _references
      "    <Reference Include=\"Sen\">
      <HintPath>${_installed_runtime}/$(TargetFramework)/Sen.dll</HintPath>
    </Reference>
    <PackageReference Include=\"System.Memory\" Version=\"4.5.5\" Condition=\"'$(TargetFramework)' == 'netstandard2.0'\" />
"
    )
  endif()
  if(_uses_hla)
    get_property(_hla_outputs GLOBAL PROPERTY SEN_CS_HLA_OUTPUTS)
    if(_hla_outputs)
      get_property(_hla_project GLOBAL PROPERTY SEN_CS_HLA_PROJECT)
      list(APPEND _reference_projects ${_hla_project})
      list(
        GET
        _hla_outputs
        0
        _built
      )
      list(APPEND _reference_assemblies ${_built})
      list(APPEND _reference_deps ${_hla_outputs})
    else()
      string(
        APPEND
        _references
        "    <Reference Include=\"Sen.Hla\">
      <HintPath>${_installed_runtime}/$(TargetFramework)/Sen.Hla.dll</HintPath>
    </Reference>
"
      )
    endif()
  endif()
  foreach(_reference ${_closure})
    get_target_property(_reference_project ${_reference} SEN_CS_PROJECT)
    get_target_property(_reference_outputs ${_reference} SEN_CS_OUTPUTS)
    list(APPEND _reference_projects ${_reference_project})
    list(
      GET
      _reference_outputs
      0
      _built
    )
    list(APPEND _reference_assemblies ${_built})
    list(APPEND _reference_deps ${_reference_outputs})
  endforeach()
  foreach(
    _reference_project
    _built
    IN
    ZIP_LISTS
    _reference_projects
    _reference_assemblies
  )
    # The build wrote <artifacts>/bin/<project>/release_<framework>/<assembly>.dll.
    get_filename_component(_reference_artifacts ${_built} DIRECTORY)
    foreach(_level RANGE 2)
      get_filename_component(_reference_artifacts ${_reference_artifacts} DIRECTORY)
    endforeach()
    string(
      APPEND
      _references
      "    <ProjectReference Include=\"${_reference_project}\" AdditionalProperties=\"ArtifactsPath=${_reference_artifacts}\" Private=\"false\" />
"
    )
  endforeach()

  set(_version ${_arg_VERSION})
  if(NOT _version)
    set(_version ${CMAKE_PROJECT_VERSION})
  endif()
  set(_project ${_dir}/${_assembly}.csproj)
  sen_write_cs_project(
    PROJECT
    ${_project}
    ASSEMBLY_NAME
    ${_assembly_file}
    ROOT_NAMESPACE
    ${_assembly}
    VERSION
    "${_version}"
    REFERENCES
    "${_references}"
  )
  sen_dotnet_build(
    TARGET
    ${_arg_TARGET}
    PROJECT
    ${_project}
    ARTIFACTS
    ${_dir}/artifacts
    ASSEMBLY_NAME
    ${_assembly_file}
    DEPENDS
    ${_stamp}
    ${_reference_deps}
    OUTPUTS_VAR
    _outputs
  )
  get_property(_runtime_target GLOBAL PROPERTY SEN_CS_RUNTIME_TARGET)
  if(_runtime_outputs AND _runtime_target)
    add_dependencies(${_arg_TARGET} ${_runtime_target})
  endif()
  if(_arg_REFERENCES)
    add_dependencies(${_arg_TARGET} ${_arg_REFERENCES})
  endif()
  get_property(_hla_target GLOBAL PROPERTY SEN_CS_HLA_TARGET)
  if(_uses_hla AND _hla_target)
    add_dependencies(${_arg_TARGET} ${_hla_target})
  endif()
  set_target_properties(
    ${_arg_TARGET}
    PROPERTIES SEN_CS_PROJECT ${_project}
               SEN_CS_OUTPUTS "${_outputs}"
               SEN_CS_STAMP ${_stamp}
               SEN_CS_NAMESPACES "${_namespaces}"
               SEN_CS_SOURCES "${_sources}"
               SEN_CS_CLOSURE "${_closure}"
               SEN_CS_USES_HLA ${_uses_hla}
  )
endfunction()

# Invokes a Python script at build time to generate a YAML configuration file.
# Creates a custom target that re-runs the script whenever its inputs change.
# If mypy is found, also creates a <TARGET>_check target that type-checks the script.
#
# sen_generate_yaml(
#   TARGET <name>
#     Name of the custom CMake target that triggers YAML generation.
#
#   SCRIPT <file>
#     Path to the Python script that produces the YAML. The script is called with
#     OUTPUT as its only argument: python script.py <output_file>.
#
#   OUTPUT <file>
#     Path where the generated YAML file will be written.
#
#   [DEPS <targets...>]
#     Targets this script depends on. Python-language targets (created with
#     sen_generate_python) automatically have their generated directory prepended
#     to PYTHONPATH so the script can import the generated types.
#)
function(sen_generate_yaml)

  set(_options)
  set(_one_value_args TARGET SCRIPT OUTPUT)
  set(_multi_value_args)
  set(_multi_value_args DEPS)

  find_program(_mypy_exec mypy PATHS $ENV{HOME}/.local/bin)

  cmake_parse_arguments(
    _arg
    "${_options}"
    "${_one_value_args}"
    "${_multi_value_args}"
    ${ARGN}
  )

  if(NOT _arg_TARGET)
    message(FATAL_ERROR "  sen_generate_yaml: no TARGET set")
  endif()

  if(NOT _arg_SCRIPT)
    message(FATAL_ERROR "  sen_generate_yaml: no SCRIPT set")
  endif()

  if(NOT _arg_OUTPUT)
    message(FATAL_ERROR "  sen_generate_yaml: no OUTPUT set")
  endif()

  set(_python_path)
  if(CMAKE_HOST_WIN32)
    set(_path_separator "$<SEMICOLON>")
  else()
    set(_path_separator ":")
  endif()

  foreach(_dep ${_arg_DEPS})
    get_property(
      _is_python
      TARGET ${_dep}
      PROPERTY SEN_IS_PYTHON
    )
    if(_is_python)
      get_property(
        _gen_dir
        TARGET ${_dep}
        PROPERTY SEN_GEN_DIR
      )
      if(NOT _python_path)
        set(_python_path ${_gen_dir})
      else()
        set(_python_path "${_python_path}${_path_separator}${_gen_dir}")
      endif()
    endif()
  endforeach()

  if(NOT _python_path)
    set(_path_cmd)
  else()
    set(_path_cmd
        ${CMAKE_COMMAND}
        -E
        env
        PYTHONPATH=${_python_path}
    )
  endif()

  if(_mypy_exec)
    add_custom_target(
      ${_arg_TARGET}_check
      COMMAND ${_path_cmd} ${_mypy_exec} ${_arg_SCRIPT}
      DEPENDS ${_arg_DEPS} ${_arg_SCRIPT}
      WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
      COMMENT "Checking sen python config file ${_arg_SCRIPT}"
      VERBATIM
    )
  endif()

  add_custom_target(
    ${_arg_TARGET}
    COMMAND ${_path_cmd} ${Python3_EXECUTABLE} ${_arg_SCRIPT} ${_arg_OUTPUT}
    DEPENDS ${_arg_DEPS} ${_arg_SCRIPT}
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    COMMENT "Generating sen config file"
    VERBATIM
  )

  if(_mypy_exec)
    add_dependencies(${_arg_TARGET} ${_arg_TARGET}_check)
  endif()

endfunction()
