# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# The FOM module of test/util/fom_extension and the file that adds an attribute to its class. The module is copied
# into a directory of its own name, so its package is site and not that fixture's hla. Only the C# model tests use it,
# so it is built where they are.
if(SEN_BUILD_CS_BINDINGS AND DOTNET_EXEC)
  set(_fixture ${PROJECT_SOURCE_DIR}/test/util/fom_extension)
  configure_file(${_fixture}/hla/site.xml ${CMAKE_CURRENT_BINARY_DIR}/site/site.xml COPYONLY)
  add_sen_cs_package(
    TARGET
    site_extension
    ASSEMBLY
    SiteExtension
    HLA_FOM_DIRS
    ${CMAKE_CURRENT_BINARY_DIR}/site
    HLA_EXTENSIONS_FILE
    ${_fixture}/extensions/site_sensor.xml
  )
  set_target_properties(site_extension site_extension_cs site_extension_c PROPERTIES FOLDER "test")
endif()
