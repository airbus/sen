// === event_delivery_test.cpp =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "../support/memory_network.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/object_source.h"
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <utility>

namespace
{

class Emitter final: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(Emitter)

public:
  explicit Emitter(const std::string& name): MyClassBase(name, sen::VarMap {}) {}
  ~Emitter() override = default;

  using MyClassBase::somethingElseHappened;
};

/// Looks at one object by its name, from the given cycle on, and counts and adds up the events it gets from it.
class Reader
{
public:
  SEN_NOCOPY_NOMOVE(Reader)

public:
  Reader(const std::string& objectName, int subscribingCycle)
    : query_("SELECT test.MyClass FROM session.bus WHERE name = \"" + objectName + "\"")
    , subscribingCycle_(subscribingCycle)
  {
    component_.onInit(
      [](sen::kernel::InitApi&& api)
      {
        api.getTypes().add(test::MyClassInterface::meta());
        return sen::kernel::done();
      });
    component_.onRun(
      [this](auto& api)
      {
        source_ = api.getSource("session.bus");
        return api.execLoop(std::chrono::milliseconds(10),
                            [this, &api]()
                            {
                              if (++cycle_ == subscribingCycle_)
                              {
                                subscribe(api);
                              }
                            });
      });
    component_.onUnload(
      [this](auto&& /*api*/)
      {
        subscription_.reset();
        source_.reset();
        return sen::kernel::done();
      });
  }
  ~Reader() = default;

  [[nodiscard]] sen::kernel::TestComponent& getComponent() noexcept { return component_; }
  [[nodiscard]] bool hasFoundItsObject() const noexcept { return found_; }
  [[nodiscard]] int getEventCount() const noexcept { return events_; }
  [[nodiscard]] int getEventSum() const noexcept { return sum_; }

private:
  void subscribe(sen::kernel::RunApi& api)
  {
    subscription_ = api.selectFrom<test::MyClassInterface>(
      "session.bus",
      query_,
      [this, queue = api.getWorkQueue()](const auto& added)
      {
        for (auto* object: added)
        {
          object->onSomethingElseHappened({queue, [this](int arg) { take(arg); }}).keep();
          found_ = true;
        }
      });
  }

  void take(int arg)
  {
    sum_ += arg;
    ++events_;
  }

private:
  std::string query_;
  int subscribingCycle_;
  int cycle_ = 0;
  sen::kernel::TestComponent component_;
  std::shared_ptr<sen::ObjectSource> source_;
  std::shared_ptr<sen::Subscription<test::MyClassInterface>> subscription_;
  std::atomic<bool> found_ {false};
  std::atomic<int> events_ {0};
  std::atomic<int> sum_ {0};
};

void addComponent(sen::kernel::KernelConfig& config,
                  sen::kernel::Component& component,
                  const char* name,
                  const sen::kernel::ComponentConfig& componentConfig = {})
{
  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.component.instance = &component;
  toLoad.component.info.name = name;
  toLoad.config = componentConfig;
  toLoad.config.group = 2;
  config.addToLoad(std::move(toLoad));
}

/// Steps both kernels until the condition holds. Messages between them are handled on other threads.
template <typename Condition>
[[nodiscard]] bool stepUntil(sen::kernel::TestKernel& one, sen::kernel::TestKernel& other, Condition&& condition)
{
  constexpr int maxSteps = 2000;
  for (int i = 0; i < maxSteps && !condition(); ++i)
  {
    one.step();
    other.step();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return condition();
}

/// Emits 1, 2 and 4 in one cycle with room for two of them, and returns the sum of what another kernel gets.
[[nodiscard]] int sumOfTwoSentEvents(sen::kernel::QueueEvictionPolicy outgoing,
                                     sen::kernel::QueueEvictionPolicy incoming)
{
  sen::kernel::test::MemoryNetwork network;
  auto object = std::make_shared<Emitter>("north");
  std::shared_ptr<sen::ObjectSource> source;
  std::atomic<bool> emit {false};

  sen::kernel::TestComponent owner;
  owner.onRun(
    [&](auto& api)
    {
      source = api.getSource("session.bus");
      source->add(object);
      return api.execLoop(std::chrono::milliseconds(10),
                          [&]()
                          {
                            if (emit.exchange(false))
                            {
                              for (const int arg: {1, 2, 4})
                              {
                                object->somethingElseHappened(arg);
                              }
                            }
                          });
    });
  owner.onUnload(
    [&](auto&& /*api*/)
    {
      source.reset();
      return sen::kernel::done();
    });

  sen::kernel::ComponentConfig queues;
  queues.outQueue = {outgoing, 2U};
  queues.inQueue = {incoming, 0U};
  sen::kernel::test::MemoryNetwork::Connector ownerConnector(network, 1U);
  sen::kernel::KernelConfig ownerConfig;
  addComponent(ownerConfig, ownerConnector, "network");
  addComponent(ownerConfig, owner, "owner", queues);

  Reader reader("north", 50);
  sen::kernel::test::MemoryNetwork::Connector readerConnector(network, 2U);
  sen::kernel::KernelConfig readerConfig;
  addComponent(readerConfig, readerConnector, "network");
  addComponent(readerConfig, reader.getComponent(), "reader");

  sen::kernel::TestKernel ownerKernel(std::move(ownerConfig));
  sen::kernel::TestKernel readerKernel(std::move(readerConfig));
  EXPECT_TRUE(stepUntil(ownerKernel, readerKernel, [&]() { return reader.hasFoundItsObject(); }));

  emit = true;
  EXPECT_TRUE(stepUntil(ownerKernel, readerKernel, [&]() { return reader.getEventCount() == 2; }));
  return reader.getEventSum();
}

}  // namespace

/// @test
/// A kernel drops messages that it cannot read and delivers the next ones.
TEST(EventDelivery, aMessageThatCannotBeReadIsDropped)
{
  constexpr uint8_t categories = 8U;
  constexpr int emissions = 5;
  sen::kernel::test::MemoryNetwork network;

  auto object = std::make_shared<Emitter>("north");
  std::shared_ptr<sen::ObjectSource> source;
  std::atomic<int> toEmit {0};

  sen::kernel::TestComponent owner;
  owner.onRun(
    [&](auto& api)
    {
      source = api.getSource("session.bus");
      source->add(object);
      return api.execLoop(std::chrono::milliseconds(10),
                          [&]()
                          {
                            if (toEmit > 0)
                            {
                              --toEmit;
                              object->somethingElseHappened(1);
                            }
                          });
    });
  owner.onUnload(
    [&](auto&& /*api*/)
    {
      source.reset();
      return sen::kernel::done();
    });

  sen::kernel::test::MemoryNetwork::Connector ownerConnector(network, 1U);
  sen::kernel::KernelConfig ownerConfig;
  addComponent(ownerConfig, ownerConnector, "network");
  addComponent(ownerConfig, owner, "owner");

  Reader reader("north", 50);
  sen::kernel::test::MemoryNetwork::Connector readerConnector(network, 2U);
  sen::kernel::KernelConfig readerConfig;
  addComponent(readerConfig, readerConnector, "network");
  addComponent(readerConfig, reader.getComponent(), "reader");

  sen::kernel::TestKernel ownerKernel(std::move(ownerConfig));
  sen::kernel::TestKernel readerKernel(std::move(readerConfig));
  ASSERT_TRUE(stepUntil(ownerKernel, readerKernel, [&]() { return reader.hasFoundItsObject(); }));

  network.broadcast("bus", {});
  for (uint8_t category = 0U; category < categories; ++category)
  {
    network.broadcast("bus", {category});
    network.broadcast("bus", {category, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU});
  }

  toEmit = emissions;
  EXPECT_TRUE(stepUntil(ownerKernel, readerKernel, [&]() { return reader.getEventCount() == emissions; }));
}

/// @test
/// Two components of a process that look at different objects each get the events of theirs.
TEST(EventDelivery, eachComponentOfAProcessGetsTheEventsItLooksAt)
{
  constexpr int emissions = 50;
  sen::kernel::test::MemoryNetwork network;

  auto north = std::make_shared<Emitter>("north");
  auto south = std::make_shared<Emitter>("south");
  std::shared_ptr<sen::ObjectSource> source;
  std::atomic<bool> emitting {false};
  int emitted = 0;

  sen::kernel::TestComponent owner;
  owner.onRun(
    [&](auto& api)
    {
      source = api.getSource("session.bus");
      source->add(north);
      source->add(south);
      return api.execLoop(std::chrono::milliseconds(10),
                          [&]()
                          {
                            if (emitting && emitted < emissions)
                            {
                              ++emitted;
                              north->somethingElseHappened(emitted);
                              south->somethingElseHappened(emitted);
                            }
                          });
    });
  owner.onUnload(
    [&](auto&& /*api*/)
    {
      source.reset();
      return sen::kernel::done();
    });

  sen::kernel::test::MemoryNetwork::Connector ownerConnector(network, 1U);
  sen::kernel::KernelConfig ownerConfig;
  addComponent(ownerConfig, ownerConnector, "network");
  addComponent(ownerConfig, owner, "owner");

  // One after the other, and not before the kernels know each other.
  Reader northReader("north", 50);
  Reader southReader("south", 60);
  sen::kernel::test::MemoryNetwork::Connector readerConnector(network, 2U);
  sen::kernel::KernelConfig readerConfig;
  addComponent(readerConfig, readerConnector, "network");
  addComponent(readerConfig, northReader.getComponent(), "northReader");
  addComponent(readerConfig, southReader.getComponent(), "southReader");

  sen::kernel::TestKernel ownerKernel(std::move(ownerConfig));
  sen::kernel::TestKernel readerKernel(std::move(readerConfig));

  ASSERT_TRUE(stepUntil(
    ownerKernel, readerKernel, [&]() { return northReader.hasFoundItsObject() && southReader.hasFoundItsObject(); }));

  emitting = true;
  std::ignore =
    stepUntil(ownerKernel,
              readerKernel,
              [&]() { return northReader.getEventCount() == emissions && southReader.getEventCount() == emissions; });
  EXPECT_EQ(northReader.getEventCount(), emissions);
  EXPECT_EQ(southReader.getEventCount(), emissions);
}

/// @test
/// A full queue of outgoing events drops by its own policy, whatever the policy of the incoming queue is.
/// @requirements(SEN-369)
TEST(EventDelivery, aFullOutgoingQueueDropsByItsOwnPolicy)
{
  using sen::kernel::QueueEvictionPolicy;
  EXPECT_EQ(sumOfTwoSentEvents(QueueEvictionPolicy::dropOldest, QueueEvictionPolicy::dropNewest), 6);
  EXPECT_EQ(sumOfTwoSentEvents(QueueEvictionPolicy::dropNewest, QueueEvictionPolicy::dropOldest), 3);
}
