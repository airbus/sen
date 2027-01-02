// === program_leaves_test.cpp =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "../support/memory_network.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/detail/proxy_object.h"
#include "sen/core/obj/detail/remote_object.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_source.h"
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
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
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <utility>

namespace
{

//--------------------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------------------

/// The record of a program counts as gone when its end begins. This is long enough for the rest of it.
constexpr std::chrono::milliseconds untilItsEndIsOver {200};

template <typename Condition>
[[nodiscard]] bool waitUntil(Condition&& condition)
{
  constexpr int maxWaits = 10000;
  for (int i = 0; i < maxWaits && !condition(); ++i)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return condition();
}

class Published final: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(Published)

public:
  explicit Published(const std::string& name): MyClassBase(name, sen::VarMap {}) {}
  ~Published() override = default;
};

/// A program on the network with one component, which does in its next cycle what it is given.
class Program
{
public:
  SEN_NOCOPY_NOMOVE(Program)

public:
  Program(sen::kernel::test::MemoryNetwork& network, uint32_t processId): connector_(network, processId)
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
                              if (auto task = std::exchange(task_, nullptr); task)
                              {
                                task(api, *source_);
                              }
                            });
      });
    component_.onUnload(
      [this](auto&& /*api*/)
      {
        source_.reset();
        return sen::kernel::done();
      });

    sen::kernel::KernelConfig config;
    add(config, connector_, "network");
    add(config, component_, "component");
    kernel_ = std::make_unique<sen::kernel::TestKernel>(std::move(config));
  }
  ~Program() = default;

public:
  using Task = std::function<void(sen::kernel::RunApi&, sen::ObjectSource&)>;

  /// Runs one cycle with this in it.
  void run(Task task)
  {
    task_ = std::move(task);
    kernel_->step();
  }

  void step(int cycles)
  {
    for (int i = 0; i < cycles; ++i)
    {
      kernel_->step();
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }

private:
  static void add(sen::kernel::KernelConfig& config, sen::kernel::Component& component, const char* name)
  {
    sen::kernel::KernelConfig::ComponentToLoad toLoad;
    toLoad.component.instance = &component;
    toLoad.component.info.name = name;
    toLoad.config.group = 2;
    config.addToLoad(std::move(toLoad));
  }

private:
  sen::kernel::test::MemoryNetwork::Connector connector_;
  sen::kernel::TestComponent component_;
  Task task_;
  std::shared_ptr<sen::ObjectSource> source_;
  std::unique_ptr<sen::kernel::TestKernel> kernel_;
};

/// Held by a callback of an object, so it ends in the middle of the object's end, and waits there.
class HalfWay
{
public:
  SEN_NOCOPY_NOMOVE(HalfWay)

public:
  struct State
  {
    std::atomic_bool isReached {false};
    std::atomic_bool mayGoOn {false};
  };

public:
  explicit HalfWay(std::shared_ptr<State> state): state_(std::move(state)) {}
  ~HalfWay()
  {
    state_->isReached = true;
    std::ignore = waitUntil([this]() { return state_->mayGoOn.load(); });
  }

private:
  std::shared_ptr<State> state_;
};

void publish(Program& owner, const std::string& name)
{
  owner.run([&](auto& /*api*/, auto& source) { source.add(std::make_shared<Published>(name)); });
}

using Found = std::shared_ptr<sen::Subscription<test::MyClassInterface>>;

/// Opens a query for all objects, and does this with each one that is found.
template <typename F>
void find(Program& reader, Found& found, F onFound)
{
  reader.run(
    [&found, onFound](auto& api, auto& /*source*/)
    {
      found = api.template selectFrom<test::MyClassInterface>("session.bus",
                                                              "SELECT test.MyClass FROM session.bus",
                                                              [&api, onFound](const auto& added)
                                                              {
                                                                for (auto* elem: added)
                                                                {
                                                                  onFound(api, *elem);
                                                                }
                                                              });
    });
}

/// Ends when the program of this object has left.
[[nodiscard]] std::weak_ptr<sen::kernel::impl::RemoteParticipant> programOf(const sen::Object& object)
{
  return object.asProxyObject()->asRemoteObject()->getParticipant();
}

/// Whether a reader is shown an object that was published just before its program left, or just before its
/// program stood still.
[[nodiscard]] bool isLastObjectShown(bool ownerLeaves)
{
  sen::kernel::test::MemoryNetwork network;
  auto owner = std::make_unique<Program>(network, 1U);
  Program reader(network, 2U);
  publish(*owner, "first");

  int shown = 0;
  std::weak_ptr<sen::kernel::impl::RemoteParticipant> program;
  Found found;
  find(reader,
       found,
       [&](auto& /*api*/, auto& elem)
       {
         ++shown;
         program = programOf(elem.asObject());
       });
  EXPECT_TRUE(waitUntil(
    [&]()
    {
      owner->step(1);
      reader.step(1);
      return shown == 1;
    }));

  publish(*owner, "last");
  owner->step(2);

  if (ownerLeaves)
  {
    // the network keeps the order, so the last object has arrived as well
    owner.reset();
    EXPECT_TRUE(waitUntil([&]() { return program.expired(); }));
    reader.step(10);
  }
  else
  {
    std::ignore = waitUntil(
      [&]()
      {
        reader.step(1);
        return shown == 2;
      });
  }

  reader.run([&](auto& /*api*/, auto& /*source*/) { found.reset(); });
  return shown == 2;
}

}  // namespace

//--------------------------------------------------------------------------------------------------------------
// Tests
//--------------------------------------------------------------------------------------------------------------

/// @test
/// An object of another program that has arrived is shown at the reader's next cycle, and not at all when its
/// program has left by then.
TEST(ProgramLeaves, anObjectIsNotShownOnceItsProgramHasLeft)
{
  EXPECT_TRUE(isLastObjectShown(false));
  EXPECT_FALSE(isLastObjectShown(true));
}

/// @test
/// A component lets go of an object of another program while that program leaves.
TEST(ProgramLeaves, anObjectCanEndWhileItsProgramLeaves)
{
  const auto end = std::make_shared<HalfWay::State>();

  sen::kernel::test::MemoryNetwork network;
  auto owner = std::make_unique<Program>(network, 1U);
  Program reader(network, 2U);
  publish(*owner, "object");

  std::weak_ptr<sen::kernel::impl::RemoteParticipant> program;
  Found found;
  find(reader,
       found,
       [&](auto& api, auto& elem)
       {
         auto halfWay = std::make_shared<HalfWay>(end);
         elem.onSomethingHappened({api.getWorkQueue(), [halfWay = std::move(halfWay)]() {}}).keep();
         program = programOf(elem.asObject());
       });
  ASSERT_TRUE(waitUntil(
    [&]()
    {
      owner->step(1);
      reader.step(1);
      return !program.expired();
    }));

  // what a closed query held is freed some cycles later
  auto cycles = std::async(std::launch::async,
                           [&]()
                           {
                             reader.run([&](auto& /*api*/, auto& /*source*/) { found.reset(); });
                             return waitUntil(
                               [&]()
                               {
                                 reader.step(1);
                                 return end->isReached.load();
                               });
                           });
  EXPECT_TRUE(waitUntil([&]() { return end->isReached.load(); }));

  owner.reset();
  EXPECT_TRUE(waitUntil([&]() { return program.expired(); }));
  std::this_thread::sleep_for(untilItsEndIsOver);

  end->mayGoOn = true;
  EXPECT_TRUE(cycles.get());
}

/// @test
/// A component holds the record of another program when that program leaves. The objects are removed all the same.
TEST(ProgramLeaves, theObjectsAreRemovedWhileAComponentHoldsTheirProgram)
{
  sen::kernel::test::MemoryNetwork network;
  auto owner = std::make_unique<Program>(network, 1U);
  Program reader(network, 2U);
  publish(*owner, "object");

  std::shared_ptr<sen::kernel::impl::RemoteParticipant> held;
  int removals = 0;
  Found found;
  reader.run(
    [&](auto& api, auto& /*source*/)
    {
      found = api.template selectFrom<test::MyClassInterface>(
        "session.bus",
        "SELECT test.MyClass FROM session.bus",
        [&](const auto& added)
        {
          for (auto* elem: added)
          {
            held = programOf(elem->asObject()).lock();
          }
        },
        [&](const auto& /*removed*/) { ++removals; });
    });
  ASSERT_TRUE(waitUntil(
    [&]()
    {
      owner->step(1);
      reader.step(1);
      return held != nullptr;
    }));

  owner.reset();
  EXPECT_TRUE(waitUntil(
    [&]()
    {
      reader.step(1);
      return removals == 1;
    }));

  held.reset();
  reader.run([&](auto& /*api*/, auto& /*source*/) { found.reset(); });
}

/// @test
/// The process of an object that is kept is known until its program leaves.
TEST(ProgramLeaves, theProcessOfAKeptObjectIsNotKnownAfterwards)
{
  sen::kernel::test::MemoryNetwork network;
  auto owner = std::make_unique<Program>(network, 1U);
  Program reader(network, 2U);
  publish(*owner, "object");

  std::shared_ptr<sen::Object> kept;
  Found found;
  find(reader, found, [&](auto& /*api*/, auto& elem) { kept = elem.asObject().shared_from_this(); });
  ASSERT_TRUE(waitUntil(
    [&]()
    {
      owner->step(1);
      reader.step(1);
      return kept != nullptr;
    }));

  reader.run(
    [&](auto& api, auto& /*source*/)
    {
      const auto* process = api.fetchOwnerInfo(kept.get());
      ASSERT_NE(process, nullptr);
      EXPECT_EQ(process->processId, 1U);
    });

  owner.reset();
  EXPECT_TRUE(waitUntil([&]() { return programOf(*kept).expired(); }));
  reader.run(
    [&](auto& api, auto& /*source*/)
    {
      EXPECT_EQ(api.fetchOwnerInfo(kept.get()), nullptr);
      kept.reset();
      found.reset();
    });
}
