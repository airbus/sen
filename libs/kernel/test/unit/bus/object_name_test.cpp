// === object_name_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "../support/memory_network.h"

// implementation
#include "bus_protocol.stl.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/span.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object_list.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace
{

constexpr uint32_t firstProcess = 1U;
constexpr uint32_t secondProcess = 2U;

// The first byte of a message between kernels, as the bus numbers it (MessageCategory).
constexpr uint8_t controlMessage = 0U;

class Published final: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(Published)

public:
  using MyClassBase::MyClassBase;
  ~Published() override = default;
};

/// Looks at every object of the class, and does something of its own in each cycle.
class Member
{
public:
  SEN_NOCOPY_NOMOVE(Member)

public:
  explicit Member(std::function<void(sen::ObjectSource&)> cycle): cycle_(std::move(cycle))
  {
    component_.onRun(
      [this](auto& api)
      {
        api.getTypes().add(test::MyClassInterface::meta());
        std::ignore = objects_.onAdded(
          [this](const auto& added)
          {
            for (const auto* object: added)
            {
              lastFound_ = object->asObject().getId().get();
            }
          });
        source_ = api.getSource("session.bus");
        interest_ = sen::Interest::make("SELECT test.MyClass FROM session.bus", api.getTypes());
        source_->addSubscriber(interest_, &objects_, true);
        return api.execLoop(std::chrono::milliseconds(10), [this]() { cycle_(*source_); });
      });
    component_.onUnload(
      [this](auto&& /*api*/)
      {
        source_->removeSubscriber(interest_, &objects_, true);
        source_.reset();
        return sen::kernel::done();
      });
  }
  ~Member() = default;

  [[nodiscard]] sen::kernel::TestComponent& getComponent() noexcept { return component_; }
  [[nodiscard]] uint32_t getLastFound() const noexcept { return lastFound_; }

private:
  sen::kernel::TestComponent component_;
  std::function<void(sen::ObjectSource&)> cycle_;
  std::shared_ptr<sen::Interest> interest_;
  std::shared_ptr<sen::ObjectSource> source_;
  sen::ObjectList<test::MyClassInterface> objects_;
  std::atomic<uint32_t> lastFound_ {0U};
};

void addComponent(sen::kernel::KernelConfig& config, sen::kernel::Component& component, const char* name)
{
  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.component.instance = &component;
  toLoad.component.info.name = name;
  toLoad.config.group = 2;
  config.addToLoad(std::move(toLoad));
}

/// Whether the bytes answer the announcement of an object, by taking it or by refusing it.
[[nodiscard]] bool answersAnAnnouncement(const std::vector<uint8_t>& bytes)
{
  if (bytes.empty() || bytes.front() != controlMessage)
  {
    return false;
  }

  sen::InputStream in(sen::makeConstSpan(bytes).subspan(1U));
  sen::kernel::ControlMessage message;
  sen::SerializationTraits<sen::kernel::ControlMessage>::read(in, message);
  return std::holds_alternative<sen::kernel::PublicationRejection>(message) ||
         std::holds_alternative<sen::kernel::ObjectsStateRequest>(message);
}

/// Waits until the condition holds, for five seconds at most.
template <typename Condition>
[[nodiscard]] bool waitUntil(Condition&& condition)
{
  constexpr int maxWaits = 5000;
  for (int i = 0; i < maxWaits && !condition(); ++i)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return condition();
}

}  // namespace

/// @test
/// A component removes an object, and another program publishes one with the same name before the cycle ends.
/// The new object is taken.
TEST(ObjectName, isFreeAsSoonAsItsObjectIsRemoved)
{
  sen::kernel::test::MemoryNetwork network;

  auto oldObject = std::make_shared<Published>("north", sen::VarMap {});
  auto newObject = std::make_shared<Published>("north", sen::VarMap {});
  std::atomic<bool> leave {false};
  std::atomic<bool> left {false};
  std::atomic<bool> answered {false};
  std::atomic<bool> answeredInTime {false};
  std::atomic<bool> stop {false};

  network.setFilter(
    [&](uint32_t from, const std::vector<uint8_t>& bytes)
    {
      if (left && from == firstProcess && answersAnAnnouncement(bytes))
      {
        answered = true;
      }
      return false;
    });

  bool published = false;
  Member first(
    [&](sen::ObjectSource& source)
    {
      if (!published)
      {
        source.add(oldObject);
        published = true;
      }
      if (leave && !left)
      {
        source.remove(oldObject);
        left = true;
        answeredInTime = waitUntil([&]() { return answered.load(); });
      }
    });
  sen::kernel::test::MemoryNetwork::Connector firstConnector(network, firstProcess);
  sen::kernel::KernelConfig firstConfig;
  addComponent(firstConfig, firstConnector, "network");
  addComponent(firstConfig, first.getComponent(), "first");

  bool replaced = false;
  Member second(
    [&](sen::ObjectSource& source)
    {
      if (left && !replaced)
      {
        source.add(newObject);
        replaced = true;
      }
    });
  sen::kernel::test::MemoryNetwork::Connector secondConnector(network, secondProcess);
  sen::kernel::KernelConfig secondConfig;
  addComponent(secondConfig, secondConnector, "network");
  addComponent(secondConfig, second.getComponent(), "second");

  sen::kernel::TestKernel firstKernel(std::move(firstConfig));
  sen::kernel::TestKernel secondKernel(std::move(secondConfig));

  // The first kernel waits inside a cycle for the second one, so each is stepped on a thread of its own.
  const auto stepUntilStopped = [&stop](sen::kernel::TestKernel& kernel)
  {
    while (!stop)
    {
      kernel.step();
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  };
  std::thread firstThread([&]() { stepUntilStopped(firstKernel); });
  std::thread secondThread([&]() { stepUntilStopped(secondKernel); });

  EXPECT_TRUE(waitUntil([&]() { return second.getLastFound() == oldObject->getId().get(); }));
  leave = true;
  EXPECT_TRUE(waitUntil([&]() { return first.getLastFound() == newObject->getId().get(); }));

  stop = true;
  firstThread.join();
  secondThread.join();
  EXPECT_TRUE(answeredInTime);
}
