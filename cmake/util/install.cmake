# === install.cmake ====================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# -------------------------------------------------------------------------------------------------------------
# targets
# -------------------------------------------------------------------------------------------------------------

# wrapper for exporting the target sen::sen, which is required by Conan
add_library(sen INTERFACE)
target_link_libraries(sen INTERFACE core db kernel)

# sen_coverage_flags must be part of the export set because sen_configure_target
# links every internal target against it. CMake requires that all dependencies of
# exported targets are themselves exported or are known imported targets.
# When installed without coverage enabled this target is an empty INTERFACE library
# and is harmless to downstream consumers.
install(TARGETS sen_coverage_flags EXPORT sen_targets)

# -------------------------------------------------------------------------------------------------------------
# configuration of install directories
# -------------------------------------------------------------------------------------------------------------

set(_cmakedir_desc "Directory relative to CMAKE_INSTALL to install the cmake configuration files")

set(CMAKE_INSTALL_CMAKEDIR
    "${CMAKE_INSTALL_LIBDIR}/cmake/sen"
    CACHE STRING "${_cmakedir_desc}"
)

mark_as_advanced(CMAKE_INSTALL_CMAKEDIR)

# Sen utils cmake files provided with the Sen package
set(CMAKE_UTILS_FILES
    ${PROJECT_SOURCE_DIR}/cmake/util/sen_utils.cmake
    ${PROJECT_SOURCE_DIR}/cmake/util/sen_misc_utils.cmake
    ${PROJECT_SOURCE_DIR}/cmake/util/sen_codegen_utils.cmake
    ${PROJECT_SOURCE_DIR}/cmake/util/sen_package_utils.cmake
    ${PROJECT_SOURCE_DIR}/cmake/util/git_info.cmake
    ${PROJECT_SOURCE_DIR}/cmake/util/git_info.cmake.in
)

# sen_package_utils.cmake configures these per target and resolves them relative to its own
# directory, so they have to sit beside util/ wherever it does.
set(CMAKE_TEMPLATE_FILES ${PROJECT_SOURCE_DIR}/cmake/templates/build_info.cpp.in)

# -------------------------------------------------------------------------------------------------------------
# export
# -------------------------------------------------------------------------------------------------------------

# Export the targets to a script
install(
  EXPORT sen_targets
  FILE sen_targets.cmake
  NAMESPACE sen::
  DESTINATION "${CMAKE_INSTALL_CMAKEDIR}"
)

# Export used when the package is being consumed in conan editable mode
export(
  EXPORT sen_targets
  FILE "${CMAKE_BINARY_DIR}/sen_targets.cmake"
  NAMESPACE sen::
)

# -------------------------------------------------------------------------------------------------------------
# configuration file for CMake-based user consumption
# -------------------------------------------------------------------------------------------------------------

# configure and install the -config.cmake.in files.
configure_exportable_packages(INTERFACES_CONFIG_DIRS ${CMAKE_CURRENT_LIST_DIR}/interfaces)

# The version file beside the config file. find_package pairs sen-config.cmake with
# sen-config-version.cmake only; under any other name it finds the config, reports the version
# as unknown, and refuses every find_package(sen <version>).
include(CMakePackageConfigHelpers)

write_basic_package_version_file(
  ${CMAKE_CURRENT_BINARY_DIR}/sen-config-version.cmake
  VERSION ${sen_VERSION}
  COMPATIBILITY AnyNewerVersion
)

install(FILES ${CMAKE_CURRENT_BINARY_DIR}/sen-config-version.cmake DESTINATION ${CMAKE_INSTALL_CMAKEDIR})

# Install required sen utils cmake files
install(FILES ${CMAKE_UTILS_FILES} DESTINATION ${CMAKE_INSTALL_CMAKEDIR}/util)
install(FILES ${CMAKE_TEMPLATE_FILES} DESTINATION ${CMAKE_INSTALL_CMAKEDIR}/templates)

# Install spdlog
install(FILES ${PROJECT_SOURCE_DIR}/cmake/util/Findspdlog.cmake DESTINATION ${CMAKE_INSTALL_CMAKEDIR})

# We need the sen utils cmake files in the binary dir when working in conan editable mode
file(COPY ${CMAKE_UTILS_FILES} DESTINATION ${CMAKE_BINARY_DIR}/util)
file(COPY ${CMAKE_TEMPLATE_FILES} DESTINATION ${CMAKE_BINARY_DIR}/templates)

# We need the Findspdlog cmake file in the binary dir when working in conan editable mode
file(COPY ${PROJECT_SOURCE_DIR}/cmake/util/Findspdlog.cmake DESTINATION ${CMAKE_BINARY_DIR})

# -------------------------------------------------------------------------------------------------------------
# licenses
# -------------------------------------------------------------------------------------------------------------

# our license
install(FILES ${PROJECT_SOURCE_DIR}/LICENSE.txt DESTINATION .)

# Third-party shared objects the installed binaries need, resolved from the binaries rather than
# listed, so nothing ships by being remembered or is missed by being forgotten. The exclusions name
# the directories the target system provides.
#
# Not attempted on Windows: it would need DIRECTORIES naming where the DLLs live and
# PRE_EXCLUDE_REGEXES for the api-ms-* stubs, neither of which is supplied here.
#
# The framework and homebrew entries are load-bearing on macOS. Without them the resolver finds
# Python's framework binary, has no FRAMEWORK DESTINATION for it, and the install fails.
if(NOT WIN32)
  install(
    RUNTIME_DEPENDENCY_SET
    sen_runtime_deps
    POST_EXCLUDE_REGEXES
    "^/lib"
    "^/usr/lib"
    "^/usr/local/lib"
    "^/opt/rh"
    "^/nix/store"
    "^/System/Library"
    "^/Library/Frameworks"
    "^/opt/homebrew"
    "^/opt/local"
    RUNTIME
    DESTINATION
    ${CMAKE_INSTALL_BINDIR}
    LIBRARY
    DESTINATION
    ${CMAKE_INSTALL_LIBDIR}
  )
endif()

# FOSS licenses
if(EXISTS "${CMAKE_BINARY_DIR}/foss_licenses")
  install(DIRECTORY "${CMAKE_BINARY_DIR}/foss_licenses" DESTINATION .)
endif()

# -------------------------------------------------------------------------------------------------------------
# resources
# -------------------------------------------------------------------------------------------------------------

# syntax highlighting
install(DIRECTORY "${CMAKE_SOURCE_DIR}/resources/syntax_highlighting" DESTINATION "resources/")

# -------------------------------------------------------------------------------------------------------------
# CPack configuration
# -------------------------------------------------------------------------------------------------------------

if(WIN32)
  set(CPACK_GENERATOR ZIP)
else()
  set(CPACK_GENERATOR TGZ)
endif()
set(CPACK_PACKAGE_NAME "sen")
set(CPACK_PACKAGE_VENDOR "Airbus")
get_git_tags(tags_of_current_commit)
list(LENGTH tags_of_current_commit num_tags)
if(num_tags EQUAL 0)
  set(SEN_ZIP_VERSION "latest")
else()
  list(
    GET
    tags_of_current_commit
    0
    selected_tag
  )
  set(SEN_ZIP_VERSION ${selected_tag})
endif()

# Shared by both archive names, so the symbols one is not a second copy of this.
string(
  TOLOWER
    "${CPACK_PACKAGE_NAME}-${SEN_ZIP_VERSION}-${CMAKE_HOST_SYSTEM_PROCESSOR}-${CMAKE_SYSTEM_NAME}-${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}"
    SEN_ARCHIVE_STEM
)
string(TOLOWER "${SEN_ARCHIVE_STEM}-${CMAKE_BUILD_TYPE}" CPACK_PACKAGE_FILE_NAME)
set(CPACK_COMPONENTS_GROUPING ALL_COMPONENTS_IN_ONE)
set(CPACK_VERBATIM_VARIABLES YES)

# RPM specifics.
#
# To create the rpm via command line we need to set following variables via cpack:
#   -DCPACK_PACKAGING_INSTALL_PREFIX=/opt/sen
#   -DCPACK_COMPONENTS_ALL='Unspecified;rpm'
#   -DCPACK_PACKAGE_RELOCATABLE=0
set(CPACK_RPM_COMPONENT_INSTALL ON)
set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_GROUP "Utilities/Simulation")
set(CPACK_RPM_PACKAGE_LICENSE "Apache-2.0")
set(CPACK_RPM_PACKAGE_DESCRIPTION "For more information about Sen please visit the specified URL")

# This suppresses the automatic installation of linker build-id information under /usr/lib/
# This seems to be some Fedora feature also enabled by default for Debian rpmbuild (as of Debian 12)
set(CPACK_RPM_SPEC_MORE_DEFINE "%define _build_id_links none")

# The debug information is split out of the installed binaries instead of shipping inside
# them: what ships keeps the same code and loses the sections describing it, and those go to
# a file named by the binary's build id, which is how a debugger finds them again. Windows
# needs no split, since MSVC already writes a .pdb, but the .pdb still has to leave the tree
# that gets packaged, which is the same rule doing the same job.
#
# Registered here, in the top-level directory, because CMake runs subdirectory install rules
# before the top-level ones, so every binary is in place by the time this runs.
if(SEN_RELEASE_SYMBOLS)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  # symbols takes the build type's place: install.sh splits this name by counting segments from
  # the end, so a two-segment build type breaks it.
  file(WRITE "${CMAKE_BINARY_DIR}/symbols/archive-name" "${SEN_ARCHIVE_STEM}-symbols")
  install(
    CODE "
      if(\"\${CMAKE_INSTALL_CONFIG_NAME}\" STREQUAL \"Release\")
        execute_process(
          COMMAND \"${Python3_EXECUTABLE}\" \"${CMAKE_CURRENT_LIST_DIR}/split_debug_symbols.py\"
                  \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}\" \"${CMAKE_BINARY_DIR}/symbols\"
                  --objcopy \"${CMAKE_OBJCOPY}\"
          RESULT_VARIABLE sen_split_result
        )
        if(NOT sen_split_result EQUAL 0)
          message(FATAL_ERROR \"splitting debug symbols failed: \${sen_split_result}\")
        endif()
      endif()
    "
  )
endif()

include(CPack)
