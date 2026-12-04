# === cpptrace.cmake ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

include_guard()

find_package(cpptrace REQUIRED)

# libdwarf is linked shared off Windows, so the loader needs the file at run time. The build-tree
# rpath points into the conan cache, which the integration containers do not mount, so it is copied
# beside Sen's own libraries. Same rule and same reason as cmake/tps/spdlog.cmake.
if(NOT WIN32)
  string(TOUPPER "${CMAKE_BUILD_TYPE}" _cpptrace_config)
  foreach(_dir IN LISTS libdwarf_LIB_DIRS_${_cpptrace_config} libdwarf_LIB_DIRS_RELEASE)
    file(
      GLOB
      _libdwarf_runtime
      "${_dir}/libdwarf*.so*"
      "${_dir}/libdwarf*.dylib*"
    )
    if(_libdwarf_runtime)
      break()
    endif()
  endforeach()
  if(NOT _libdwarf_runtime)
    message(STATUS "libdwarf: no shared library to carry into the build tree")
  endif()
  # Compared by content, for the reason spdlog gives: a test run re-runs this file, and the copy
  # may be loaded. Default permissions, because conan marks its cache read-only.
  foreach(_file IN LISTS _libdwarf_runtime)
    get_filename_component(_name "${_file}" NAME)
    set(_dest "${PROJECT_BINARY_DIR}/lib/${_name}")
    set(_dest_hash "")
    if(EXISTS "${_dest}")
      file(SHA256 "${_dest}" _dest_hash)
    endif()
    file(SHA256 "${_file}" _source_hash)
    if(NOT
       _source_hash
       STREQUAL
       _dest_hash
    )
      message(STATUS "libdwarf: carrying ${_name} into the build tree")
      file(
        COPY "${_file}"
        DESTINATION "${PROJECT_BINARY_DIR}/lib"
        NO_SOURCE_PERMISSIONS
      )
    endif()
  endforeach()
endif()
