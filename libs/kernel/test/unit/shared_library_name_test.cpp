// === shared_library_name_test.cpp ====================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// kernel
#include "operating_system.h"

// google test
#include <gtest/gtest.h>

// std
#include <exception>
#include <filesystem>
#include <string>
#include <string_view>
#include <tuple>

namespace
{

/// Whether opening `name` in a folder that does not exist looks for the file `expected` there.
[[nodiscard]] ::testing::AssertionResult looksFor(std::string_view name, std::string_view expected)
{
  const std::filesystem::path folder("no.such.folder");
  try
  {
    std::ignore = sen::kernel::makeNativeOS()->openSharedLibrary((folder / name).string());
  }
  catch (const std::exception& error)
  {
    const std::string message = error.what();
    if (message.find((folder / expected).string()) != std::string::npos)
    {
      return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << message;
  }
  return ::testing::AssertionFailure() << "it was opened";
}

/// @test
/// The file of a package is found by its whole name, dots included.
TEST(SharedLibraryName, KeepsTheDotsOfAName)
{
#if defined(_WIN32)
  EXPECT_TRUE(looksFor("animals", "animals.dll"));
  EXPECT_TRUE(looksFor("bench.animals", "bench.animals.dll"));
  EXPECT_TRUE(looksFor("a.b.c", "a.b.c.dll"));
#elif defined(__APPLE__)
  EXPECT_TRUE(looksFor("animals", "libanimals.dylib: "));
  EXPECT_TRUE(looksFor("bench.animals", "libbench.animals.dylib: "));
  EXPECT_TRUE(looksFor("a.b.c", "liba.b.c.dylib: "));
#else
  EXPECT_TRUE(looksFor("animals", "libanimals.so: "));
  EXPECT_TRUE(looksFor("bench.animals", "libbench.animals.so: "));
  EXPECT_TRUE(looksFor("a.b.c", "liba.b.c.so: "));
#endif
}

/// @test
/// A name given with a library's ending does not get a second one.
TEST(SharedLibraryName, TakesALibrarysEnding)
{
#if defined(_WIN32)
  EXPECT_TRUE(looksFor("bench.animals.dll", "bench.animals.dll"));
  EXPECT_FALSE(looksFor("animals.DLL", "animals.DLL.dll"));
#elif defined(__APPLE__)
  EXPECT_TRUE(looksFor("animals.so", "libanimals.dylib: "));
  EXPECT_TRUE(looksFor("bench.animals.dylib", "libbench.animals.dylib: "));
#else
  EXPECT_TRUE(looksFor("animals.so", "libanimals.so: "));
  EXPECT_TRUE(looksFor("bench.animals.dll", "libbench.animals.so: "));
#endif
}

}  // namespace
