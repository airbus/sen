// === shared_library_needs_test.cpp ===================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// kernel
#include "operating_system.h"
#include "shared_library.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace
{

/// Opens libraries for one test; at its end they are closed, and the PATH and the current folder are as before.
class SharedLibraryNeeds: public ::testing::Test
{
protected:
  void TearDown() override
  {
    for (auto library = opened_.rbegin(); library != opened_.rend(); ++library)
    {
      system_->closeSharedLibrary(*library);
    }
    std::filesystem::current_path(folder_);
#if defined(_WIN32)
    ASSERT_EQ(_putenv_s("PATH", path_.c_str()), 0);
#endif
  }

  [[nodiscard]] sen::kernel::SharedLibrary open(const std::string& name)
  {
    return opened_.emplace_back(system_->openSharedLibrary(name));
  }

  [[nodiscard]] bool has(const std::string& name, const std::string& function)
  {
    return system_->getSymbol(open(name), function) != nullptr;
  }

  /// What the library opened by `name` gives, taken from the library it needs.
  [[nodiscard]] int givenBy(const std::string& name)
  {
    const auto needed = reinterpret_cast<int (*)()>(system_->getSymbol(open(name), "neededEnergy"));  // NOLINT
    return needed == nullptr ? 0 : needed();
  }

#if defined(_WIN32)
  /// Puts `folder` last on the PATH, behind Windows's own.
  void putLastOnThePath(const std::string& folder) { setPath(path_ + ";" + folder); }

  void setPath(const std::string& path) { ASSERT_EQ(_putenv_s("PATH", path.c_str()), 0); }

private:
  [[nodiscard]] static std::string pathNow()
  {
    const char* path = std::getenv("PATH");  // NOLINT(concurrency-mt-unsafe)
    return path == nullptr ? "" : path;
  }

  std::string path_ = pathNow();
#endif

private:
  std::filesystem::path folder_ = std::filesystem::current_path();
  std::shared_ptr<sen::kernel::OperatingSystem> system_ = sen::kernel::makeNativeOS();
  std::vector<sen::kernel::SharedLibrary> opened_;
};

/// @test
/// A library is opened with the one beside it that it needs, though Windows has one of that name.
TEST_F(SharedLibraryNeeds, AreTakenFromBesideIt) { EXPECT_EQ(givenBy(NEEDING_LIBRARIES_DIR "/needs_energy"), 7); }

#if defined(_WIN32)

/// @test
/// The same for a library found through the PATH.
TEST_F(SharedLibraryNeeds, AreTakenFromBesideOneOnThePath)
{
  putLastOnThePath(NEEDING_LIBRARIES_DIR);
  EXPECT_EQ(givenBy("needs_energy"), 7);
}

/// @test
/// What a library needs may lie beside the program alone, wherever the program was started.
TEST_F(SharedLibraryNeeds, AreTakenFromBesideTheProgram)
{
  std::filesystem::current_path(std::filesystem::temp_directory_path());
  EXPECT_EQ(givenBy(NEEDING_LIBRARIES_DIR "/needs_beside_program"), 7);
}

/// @test
/// A library asked for by its name alone is the one on the PATH, though Windows has one of that name.
TEST_F(SharedLibraryNeeds, ALibraryOnThePathComesBeforeOneOfWindows)
{
  putLastOnThePath(NEEDING_LIBRARIES_DIR);
  EXPECT_TRUE(has("energy", "storedEnergy"));
}

/// @test
/// The same where the name is one of the Windows folder's, which the PATH names first.
TEST_F(SharedLibraryNeeds, ALibraryOnThePathComesBeforeOneOfTheWindowsFolder)
{
  const char* root = std::getenv("SystemRoot");  // NOLINT(concurrency-mt-unsafe)
  ASSERT_NE(root, nullptr);
  std::filesystem::path named;
  for (const auto& entry: std::filesystem::directory_iterator(root))
  {
    if (entry.is_regular_file() && entry.path().extension() == ".dll")
    {
      named = entry.path().filename();
    }
  }
  if (named.empty())
  {
    GTEST_SKIP() << "no library lies in " << root;
  }
  const auto ours = std::filesystem::path(NEEDING_LIBRARIES_DIR) / "named_as_windows";
  std::filesystem::create_directories(ours);
  std::filesystem::copy_file(
    NEEDING_LIBRARIES_DIR "/energy.dll", ours / named, std::filesystem::copy_options::overwrite_existing);
  setPath(std::string(root) + ";" + ours.string());
  EXPECT_TRUE(has(named.stem().string(), "storedEnergy")) << named;
}

/// @test
/// One in the current folder does not, and an empty entry of the PATH does not name that folder.
TEST_F(SharedLibraryNeeds, ALibraryOfWindowsComesBeforeTheCurrentFolder)
{
  putLastOnThePath(";");
  std::filesystem::current_path(NEEDING_LIBRARIES_DIR);
  EXPECT_FALSE(has("energy", "storedEnergy"));
}

/// @test
/// One that only Windows has is still found.
TEST_F(SharedLibraryNeeds, ALibraryOfWindowsIsStillFound) { EXPECT_TRUE(has("version", "GetFileVersionInfoSizeA")); }

/// @test
/// A library that is open already is not opened again from another folder.
TEST_F(SharedLibraryNeeds, AnOpenLibraryIsTakenBeforeAnotherOnThePath)
{
  const auto copies = std::filesystem::path(NEEDING_LIBRARIES_DIR) / "copies";
  std::filesystem::create_directories(copies);
  std::filesystem::copy_file(
    NEEDING_LIBRARIES_DIR "/energy.dll", copies / "energy.dll", std::filesystem::copy_options::overwrite_existing);
  putLastOnThePath(copies.string());
  const auto first = open(NEEDING_LIBRARIES_DIR "/energy");
  EXPECT_EQ(open("energy").nativeHandle, first.nativeHandle);
}

#endif

}  // namespace
