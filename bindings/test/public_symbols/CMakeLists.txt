# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

# sen_generate_cs refuses a package built without PUBLIC_SYMBOLS when CMake runs. The test configures a small project
# with a package without the flag, with it, and with a target that does not record it: the first must stop on the
# refusal, the other two must pass it and stop at the next check, which wants the C bindings the project lacks.
add_configure_check(sen_cs_package_needs_public_symbols check_refusal.cmake 120)
