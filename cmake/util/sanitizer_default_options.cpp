// === sanitizer_default_options.cpp ===================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The sanitizer runtimes call these at startup and take what they return as their defaults.
// They are for a program that is started by hand: ctest gives the tests theirs in the environment,
// though before CMake 3.31 only the first. Compiled into each binary, never offered from a library:
// the linker drops an unreferenced one silently.

#if defined(SEN_ASAN_DEFAULT_OPTIONS)
extern "C" const char* __asan_default_options() { return SEN_ASAN_DEFAULT_OPTIONS; }
#endif

#if defined(SEN_LSAN_DEFAULT_OPTIONS)
extern "C" const char* __lsan_default_options() { return SEN_LSAN_DEFAULT_OPTIONS; }
#endif

#if defined(SEN_UBSAN_DEFAULT_OPTIONS)
extern "C" const char* __ubsan_default_options() { return SEN_UBSAN_DEFAULT_OPTIONS; }
#endif

#if defined(SEN_TSAN_DEFAULT_OPTIONS)
extern "C" const char* __tsan_default_options() { return SEN_TSAN_DEFAULT_OPTIONS; }
#endif
