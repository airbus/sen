// === checked_property_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object_list.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "test_kernel/stl/checked.stl.h"

// google test
#include <gtest/gtest.h>

// spdlog
#include <spdlog/common.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/ringbuffer_sink.h>
#include <spdlog/spdlog.h>

// std
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace
{

/// Refuses every value set from outside.
class Guarded final: public test::CheckedBase
{
public:
  SEN_NOCOPY_NOMOVE(Guarded)

public:
  explicit Guarded(const std::string& name): CheckedBase(name, sen::VarMap {}) {}
  ~Guarded() override = default;

protected:
  [[nodiscard]] bool levelAcceptsSet(int32_t /*val*/) const override { return false; }
};

/// Keeps the warnings of the default logger while it lives.
class Warnings
{
public:
  SEN_NOCOPY_NOMOVE(Warnings)

public:
  Warnings()
  {
    ring_->set_level(spdlog::level::warn);
    logger_->sinks().push_back(ring_);
  }

  ~Warnings()
  {
    auto& sinks = logger_->sinks();
    sinks.erase(std::remove(sinks.begin(), sinks.end(), ring_), sinks.end());
  }

public:
  [[nodiscard]] bool contain(const std::string& text) const
  {
    const auto lines = ring_->last_formatted();
    return std::any_of(
      lines.begin(), lines.end(), [&](const auto& line) { return line.find(text) != std::string::npos; });
  }

private:
  std::shared_ptr<spdlog::logger> logger_ = spdlog::default_logger();
  std::shared_ptr<spdlog::sinks::ringbuffer_sink_mt> ring_ = std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(64);
};

void addComponent(sen::kernel::KernelConfig& config, sen::kernel::Component& component, const char* name)
{
  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.component.instance = &component;
  toLoad.component.info.name = name;
  toLoad.config.group = 2;
  config.addToLoad(std::move(toLoad));
}

}  // namespace

/// @test
/// A component sets a property of an object that another component of the same process owns, and the owner
/// refuses the value. The value is not applied, and the refusal is logged.
TEST(CheckedProperty, aValueRefusedInTheSameProcessIsLogged)
{
  constexpr int maxSteps = 200;
  const Warnings warnings;  // before the kernel's threads start

  auto object = std::make_shared<Guarded>("guarded");
  std::shared_ptr<sen::ObjectSource> ownerSource;
  sen::kernel::TestComponent owner;
  owner.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      ownerSource = api.getSource("local.test");
      ownerSource->add(object);
      return sen::kernel::done();
    });
  owner.onRun([](auto& api) { return api.execLoop(std::chrono::milliseconds(10), []() {}); });
  owner.onUnload(
    [&](auto&& /*api*/)
    {
      ownerSource.reset();
      return sen::kernel::done();
    });

  std::shared_ptr<sen::ObjectSource> writerSource;
  std::shared_ptr<sen::Interest> interest;
  sen::ObjectList<test::CheckedInterface> objects;
  std::atomic<bool> written {false};
  sen::kernel::TestComponent writer;
  writer.onRun(
    [&](auto& api)
    {
      api.getTypes().add(test::CheckedInterface::meta());
      writerSource = api.getSource("local.test");
      interest = sen::Interest::make("SELECT test.Checked FROM local.test", api.getTypes());
      writerSource->addSubscriber(interest, &objects, true);

      // A few cycles in, so the owner's thread runs and its queue takes work.
      int cycles = 0;
      return api.execLoop(std::chrono::milliseconds(10),
                          [&objects, &written, cycles]() mutable
                          {
                            if (written || objects.getObjects().empty() || ++cycles < 3)
                            {
                              return;
                            }
                            objects.getObjects().front()->setNextLevel(1);
                            written = true;
                          });
    });
  writer.onUnload(
    [&](auto&& /*api*/)
    {
      writerSource->removeSubscriber(interest, &objects, true);
      writerSource.reset();
      return sen::kernel::done();
    });

  sen::kernel::KernelConfig config;
  addComponent(config, owner, "owner");
  addComponent(config, writer, "writer");
  sen::kernel::TestKernel kernel(std::move(config));

  for (int i = 0; i < maxSteps && !written; ++i)
  {
    kernel.step();
  }
  ASSERT_TRUE(written);

  for (int i = 0; i < maxSteps && !warnings.contain("invalid value for property level"); ++i)
  {
    kernel.step();
  }
  EXPECT_TRUE(warnings.contain("invalid value for property level"));

  kernel.step(2U);
  EXPECT_EQ(object->getLevel(), 0);
}
