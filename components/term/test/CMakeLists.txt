# === CMakeLists.txt ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================

include(tps/ftxui)
include(tps/spdlog)

set(term_test_deps
    sen::core
    sen::kernel
    ftxui::component
    spdlog::spdlog
    term_for_testing
)

add_sen_unit_test_suite(
  term_test
  unit/completer_test.cpp
  unit/scope_test.cpp
  unit/parse_utils_test.cpp
  unit/value_formatter_test.cpp
  unit/signature_renderer_test.cpp
  unit/output_pane_test.cpp
  unit/log_levels_test.cpp
  unit/signal_stack_test.cpp
  unit/object_store_test.cpp
  unit/suggester_test.cpp
  unit/completer_incremental_test.cpp
  unit/input_pane_test.cpp
  unit/arg_form_test.cpp
  unit/banner_test.cpp
  unit/text_table_test.cpp
  unit/text_wrap_test.cpp
  unit/tree_view_test.cpp
  unit/clipboard_test.cpp
  unit/ansi_text_test.cpp
  unit/command_engine_test.cpp
  unit/theme_test.cpp
  unit/byte_format_test.cpp
  unit/output_capture_test.cpp
  unit/app_renderers_test.cpp
  unit/type_peel_test.cpp
  LINK_DEPS
  ${term_test_deps}
  # One at a time, for one test in here: TreeNode.BusSiblingLookupIsNotScanned times two builds of
  # the same size and compares them, and a ratio of two measured phases cannot share a machine. Taking
  # the minimum of several runs throws away a hiccup inside one phase and not a change in load
  # between them, which is what the ratio is made of. It read 3.05 against a bound of 3.0 on main
  # once the suite began running four at a time, and 3.19 in the nightly's flake hunt, which has
  # always run at every processor.
  #
  # The whole suite is about 207 cases and 2.5 seconds, against 197 seconds of wall clock for the
  # run, so serialising all of it to isolate one measurement costs nothing worth counting.
  EXTRA_PROPERTIES
  RUN_SERIAL
  TRUE
)

add_subdirectory(integration/packages/term_showcase)
add_subdirectory(integration/repl_session)
add_subdirectory(integration/ls_sources)
add_subdirectory(integration/output_capture)

sen_generate_cpp(
  TARGET term_test
  STL_FILES unit/stl/test_object.stl
  BASE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/unit
  GEN_HDR_FILES public_generated_files
)

target_include_directories(term_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)

sen_enable_static_analysis(term_test)

set_target_properties(
  term_test PROPERTIES FOLDER "test" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
