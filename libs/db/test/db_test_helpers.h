// === db_test_helpers.h ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// === db_test_helpers.h ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_DB_TEST_HELPERS_H
#define SEN_DB_TEST_HELPERS_H

// shared test helpers
#include "sen/test_support/archive_test_helpers.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "stl/db_test_class.stl.h"

// std
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <memory>
#include <stdexcept>
#include <string>

namespace sen::db::test
{

using sen::test::firstEventId;
using sen::test::firstPropertyId;
using sen::test::makeArchivePath;
using sen::test::makeArchiveSettings;
using sen::test::makeObjectInfo;
using sen::test::makeTime;
using sen::test::TempDir;

class TestObjImpl: public db_test::TestObjBase
{
public:
  SEN_NOCOPY_NOMOVE(TestObjImpl)
  using TestObjBase::TestObjBase;
  ~TestObjImpl() override = default;
  using TestObjBase::valueChanged;
};

/// Where the first entry of an archive file starts: behind the magic number, the version and the kind of the file.
constexpr std::streamoff firstEntryOffset = 9;

/// A bound for a single request while a test reads an archive.
constexpr std::size_t requestBound = 2U * 1024U * 1024U;

/// Reads the number that an archive file holds at some place.
[[nodiscard]] inline uint32_t readUInt32At(const std::filesystem::path& filePath, std::streamoff offset)
{
  std::array<char, 4U> bytes {};
  std::ifstream file(filePath, std::ios::binary);
  file.seekg(offset);
  if (!file.read(bytes.data(), bytes.size()))
  {
    throw std::runtime_error("the file ends before that place");
  }

  uint32_t value = 0U;
  for (auto byte = bytes.rbegin(); byte != bytes.rend(); ++byte)
  {
    value = (value << 8U) | static_cast<uint8_t>(*byte);
  }
  return value;
}

/// Damages an archive file: replaces the number that it holds at some place.
inline void writeUInt32At(const std::filesystem::path& filePath, std::streamoff offset, uint32_t value)
{
  std::array<char, 4U> bytes {};
  for (auto& byte: bytes)
  {
    byte = static_cast<char>(value & 0xffU);
    value >>= 8U;
  }

  std::fstream file(filePath, std::ios::binary | std::ios::in | std::ios::out);
  file.seekp(offset);
  if (!file.write(bytes.data(), bytes.size()))
  {
    throw std::runtime_error("the file could not be changed");
  }
}

struct SingleClassSetup
{
  std::shared_ptr<TestObjImpl> object;              // NOLINT(misc-non-private-member-variables-in-classes)
  sen::kernel::TestComponent component;             // NOLINT(misc-non-private-member-variables-in-classes)
  std::unique_ptr<sen::kernel::TestKernel> kernel;  // NOLINT(misc-non-private-member-variables-in-classes)

  SingleClassSetup()
  {
    object = std::make_shared<TestObjImpl>("testObj", sen::VarMap {});
    component.onInit(
      [this](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        auto source = api.getSource("local.test");
        source->add(object);
        return sen::kernel::done();
      });
    component.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });
    kernel = std::make_unique<sen::kernel::TestKernel>(&component);
    kernel->step();
  }
};

class OtherObjImpl: public db_test::OtherObjBase
{
public:
  SEN_NOCOPY_NOMOVE(OtherObjImpl)
  using OtherObjBase::OtherObjBase;
  ~OtherObjImpl() override = default;
};

struct DualClassSetup
{
  std::shared_ptr<TestObjImpl> testObject;          // NOLINT(misc-non-private-member-variables-in-classes)
  std::shared_ptr<OtherObjImpl> otherObject;        // NOLINT(misc-non-private-member-variables-in-classes)
  sen::kernel::TestComponent component;             // NOLINT(misc-non-private-member-variables-in-classes)
  std::unique_ptr<sen::kernel::TestKernel> kernel;  // NOLINT(misc-non-private-member-variables-in-classes)

  DualClassSetup()
  {
    testObject = std::make_shared<TestObjImpl>("testObj", sen::VarMap {});
    otherObject = std::make_shared<OtherObjImpl>("otherObj", sen::VarMap {});
    component.onInit(
      [this](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        auto source = api.getSource("local.test");
        source->add(testObject);
        source->add(otherObject);
        return sen::kernel::done();
      });
    component.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });
    kernel = std::make_unique<sen::kernel::TestKernel>(&component);
    kernel->step();
  }
};
}  // namespace sen::db::test

#endif  // SEN_DB_TEST_HELPERS_H
