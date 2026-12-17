// === test_support.h ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// What every suite of the C library's tests shares: the constants, the byte helpers, the model's glue as a package's
// link entry hands it over, a plain Sen component added beside the library's own, a captured logger and a temporary
// folder.

#ifndef SEN_C_TEST_TEST_SUPPORT_H
#define SEN_C_TEST_TEST_SUPPORT_H

#include "sen/c/glue.h"
#include "sen/c/sen.h"

// implementation
#include "handles.h"

// generated
#include "stl/sen_c_model.stl.h"

// sen
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/var.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel_config.h"

// google test
#include <gtest/gtest.h>

// spdlog
#include <spdlog/common.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/ostream_sink.h>

// std
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace sen_c_fixture
{

constexpr uint64_t modelToken = 7002U;  // any value both sides agree on; a generated one is a hash
constexpr int64_t oneMillisecond = 1000000;
constexpr auto patience = std::chrono::seconds(10) * SEN_TEST_SLOWDOWN;
constexpr size_t roomEnough = 4096U;
inline const char* const bus = "local.test";

// The component's host, which the host entries take; nullptr for a null component, which they refuse as such.
[[nodiscard]] inline sen_host hostOf(sen_component component)
{
  sen_host host = nullptr;
  return sen_component_host(component, &host) == SEN_OK ? host : nullptr;
}

[[nodiscard]] inline uint32_t idOf(const sen::ClassType& type) { return type.getId().get(); }

[[nodiscard]] inline uint32_t memberId(sen_member_kind kind, const char* name)
{
  uint32_t id = 0U;
  EXPECT_EQ(sen_member_id(kind, name, &id), SEN_OK) << sen_last_error();
  return id;
}

[[nodiscard]] inline std::vector<uint8_t> littleEndian(uint32_t value)
{
  return {static_cast<uint8_t>(value & 0xffU),
          static_cast<uint8_t>((value >> 8U) & 0xffU),
          static_cast<uint8_t>((value >> 16U) & 0xffU),
          static_cast<uint8_t>((value >> 24U) & 0xffU)};
}

[[nodiscard]] inline std::vector<uint8_t> wireF64(double value)
{
  std::vector<uint8_t> bytes(sizeof(double));
  std::memcpy(bytes.data(), &value, sizeof(double));
  return bytes;
}

/// A string's wire form: its byte count, then its bytes.
[[nodiscard]] inline std::vector<uint8_t> wireString(const std::string& text)
{
  std::vector<uint8_t> bytes = littleEndian(static_cast<uint32_t>(text.size()));
  for (const char ch: text)
  {
    bytes.push_back(static_cast<uint8_t>(ch));
  }
  return bytes;
}

[[nodiscard]] inline uint32_t readU32(const uint8_t* bytes)
{
  uint32_t value = 0U;
  std::memcpy(&value, bytes, sizeof(value));
  return value;
}

/// Waits until a predicate holds, checking every few milliseconds, or until the limit; answers whether it held.
[[nodiscard]] inline bool eventually(const std::function<bool()>& holds,
                                     std::chrono::milliseconds limit = std::chrono::milliseconds(5000) *
                                                                       SEN_TEST_SLOWDOWN)
{
  const auto deadline = std::chrono::steady_clock::now() + limit;
  while (std::chrono::steady_clock::now() < deadline)
  {
    if (holds())
    {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return holds();
}

[[nodiscard]] inline sen_counts readCounts()
{
  sen_counts counts {};
  counts.size = static_cast<uint32_t>(sizeof(sen_counts));
  EXPECT_EQ(sen_counts_read(&counts), SEN_OK) << sen_last_error();
  return counts;
}

/// A component of the C library at group 2, with the period given.
[[nodiscard]] inline sen_component_desc descriptorFor(const char* name, int64_t cycleNs = 5 * oneMillisecond)
{
  sen_component_desc desc {};
  desc.size = static_cast<uint32_t>(sizeof(sen_component_desc));
  desc.name = name;
  desc.group = 2U;
  desc.cycle_ns = cycleNs;
  return desc;
}

/// Adds a plain Sen component to a configuration this library holds, with the defaults Sen's loader gives one: a
/// zero-filled config would answer otherwise for the eviction and the sleep policies.
inline void addCppComponent(sen_config config, sen::kernel::Component& instance, const char* name, uint32_t group)
{
  sen::kernel::ComponentConfig componentConfig {};
  componentConfig.priority = sen::kernel::Priority::nominalMin;
  componentConfig.group = group;
  componentConfig.inQueue = {sen::kernel::QueueEvictionPolicy::dropNewest, 0U};
  componentConfig.outQueue = componentConfig.inQueue;
  componentConfig.sleepPolicy = sen::kernel::SystemSleep {};

  sen::kernel::KernelConfig::ComponentToLoad entry;
  entry.component.instance = &instance;
  entry.component.info.name = name;
  entry.component.config = componentConfig;
  entry.config = componentConfig;
  sen::c::impl::toConfigRecord(config)->config.addToLoad(std::move(entry));
}

//--------------------------------------------------------------------------------------------------------------
// The model's glue, as a package's generated link entry hands it over
//--------------------------------------------------------------------------------------------------------------

inline void makePlain(const std::string& name, const sen::VarMap& args, sen::InstanceStorageType& out)
{
  out = std::make_shared<sen_c_model::PlainBase>(name, args);
}

/// A package's glue built by hand, with its own storage so it outlives the link call.
struct Glue
{
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  std::vector<sen::c::GlueClass> classes;
  sen::ExportedTypesList types;
  std::string name;
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  [[nodiscard]] sen::c::GluePackage describe(uint64_t token = modelToken, uint64_t expected = modelToken) const
  {
    sen::c::GluePackage package {};
    package.size = static_cast<uint32_t>(sizeof(sen::c::GluePackage));
    package.glueVersion = sen::c::currentGlueVersion;
    package.packageName = name.c_str();
    package.token = token;
    package.expectedToken = expected;
    package.classes = classes.empty() ? nullptr : classes.data();
    package.classCount = classes.size();
    package.types = &types;
    return package;
  }
};

[[nodiscard]] inline sen::c::GlueClass classEntry(uint32_t classId, const char* qualifiedName)
{
  sen::c::GlueClass entry {};
  entry.size = static_cast<uint32_t>(sizeof(sen::c::GlueClass));
  entry.classId = classId;
  entry.qualifiedName = qualifiedName;
  return entry;
}

[[nodiscard]] inline sen::c::GlueClass classEntryFor(const sen::ClassType& type, const char* qualifiedName)
{
  return classEntry(idOf(type), qualifiedName);
}

//--------------------------------------------------------------------------------------------------------------
// A logger and a folder a test borrows and gives back
//--------------------------------------------------------------------------------------------------------------

/// A logger reached through Sen's getOrCreateLogger, at the level given, with a sink a test reads back; its sinks and
/// level are put back when this goes. This binary and the C library each have spdlog's registry, so only Sen's function
/// makes both name one logger.
class CapturedLogger
{
public:
  CapturedLogger(std::string name, spdlog::level::level_enum level)
    : name_(std::move(name))
    , logger_(sen::kernel::KernelApi::getOrCreateLogger(name_))
    , kept_(logger_->sinks())
    , level_(logger_->level())
  {
    logger_->sinks().assign(1U, std::make_shared<spdlog::sinks::ostream_sink_mt>(captured_));
    logger_->set_level(level);
  }

  ~CapturedLogger()
  {
    logger_->sinks() = kept_;
    logger_->set_level(level_);
  }

  CapturedLogger(const CapturedLogger&) = delete;
  CapturedLogger& operator=(const CapturedLogger&) = delete;
  CapturedLogger(CapturedLogger&&) = delete;
  CapturedLogger& operator=(CapturedLogger&&) = delete;

  [[nodiscard]] const char* name() const noexcept { return name_.c_str(); }
  [[nodiscard]] std::string text() const { return captured_.str(); }
  void setLevel(spdlog::level::level_enum level) { logger_->set_level(level); }

private:
  std::string name_;
  std::ostringstream captured_;
  std::shared_ptr<spdlog::logger> logger_;
  std::vector<spdlog::sink_ptr> kept_;
  spdlog::level::level_enum level_;
};

/// A folder of its own under the system's temporary one, removed with everything in it when this goes.
class TempFolder
{
public:
  TempFolder()
  {
    std::random_device seed;
    path_ = std::filesystem::temp_directory_path() / ("sen_c_test_" + std::to_string(seed()));
    std::filesystem::create_directories(path_);
  }

  TempFolder(const TempFolder&) = delete;
  TempFolder& operator=(const TempFolder&) = delete;
  TempFolder(TempFolder&&) = delete;
  TempFolder& operator=(TempFolder&&) = delete;

  ~TempFolder()
  {
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
  }

  [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
  std::filesystem::path path_;
};

}  // namespace sen_c_fixture

#endif  // SEN_C_TEST_TEST_SUPPORT_H
