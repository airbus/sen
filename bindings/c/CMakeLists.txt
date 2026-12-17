# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

include(tps/spdlog)

set(sen_c_public_headers include/sen/c/glue.h include/sen/c/sen.h)

set(sen_c_sources
    src/abi.cpp
    src/bounded_writer.cpp
    src/bounded_writer.h
    src/calls.cpp
    src/calls.h
    src/component.cpp
    src/config.cpp
    src/counts.cpp
    src/counts.h
    src/dr.cpp
    src/dr.h
    src/exports.cpp
    src/exports.h
    src/handles.cpp
    src/handles.h
    src/held_handles.cpp
    src/held_handles.h
    src/intrusive_list.h
    src/kernel.cpp
    src/last_error.cpp
    src/last_error.h
    src/log.cpp
    src/objects.cpp
    src/objects.h
    src/owned.cpp
    src/owned.h
    src/packages.cpp
    src/packages.h
    src/recordings.cpp
    src/registrations.cpp
    src/registrations.h
    src/sources.cpp
    src/sources.h
    src/store.cpp
    src/store.h
    src/subscriptions.cpp
    src/subscriptions.h
    src/types.cpp
)

# -------------------------------------------------------------------------------------------------------------
# library
# -------------------------------------------------------------------------------------------------------------

add_library(sen_c SHARED ${sen_c_public_headers} ${sen_c_sources})

add_library(sen::c ALIAS sen_c)
sen_internal_configure_lib(sen_c)
sen_enable_static_analysis(sen_c)

if(WIN32)
  set_property(TARGET sen_c PROPERTY WINDOWS_EXPORT_ALL_SYMBOLS 1)
endif()

target_include_directories(
  sen_c
  PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/bindings/c/include>"
  PUBLIC "$<INSTALL_INTERFACE:bindings/c/include>"
  PRIVATE src
)

# PRIVATE: sen.h is C and names nothing of Sen's, so a binding needs neither Sen's headers nor its targets. A
# generated glue reaches the Sen headers glue.h names through the package it is built beside. sen::util serves the
# dead reckoning entries, sen::db the recording entries, spdlog the log entries and this library's own logs.
target_link_libraries(
  sen_c
  PRIVATE sen::kernel
          sen::util
          sen::db
          spdlog::spdlog
)

# -------------------------------------------------------------------------------------------------------------
# IDE grouping
# -------------------------------------------------------------------------------------------------------------

source_group("public headers" FILES ${sen_c_public_headers})
source_group("sources" FILES ${sen_c_sources})

# -------------------------------------------------------------------------------------------------------------
# install
# -------------------------------------------------------------------------------------------------------------

install(FILES ${sen_c_public_headers} DESTINATION bindings/c/include/sen/c)

sen_internal_install(sen_c)

# -------------------------------------------------------------------------------------------------------------
# testing
# -------------------------------------------------------------------------------------------------------------

if(SEN_BINDINGS_TESTS)
  add_subdirectory(test)
endif()
