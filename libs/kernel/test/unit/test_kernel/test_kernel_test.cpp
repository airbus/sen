// === test_kernel_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "message_dispatcher.h"
#include "object_access.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/hash32.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/native_object.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_list.h"
#include "sen/core/obj/object_source.h"
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"
#include "sen/kernel/tracer.h"

// generated code
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

//--------------------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------------------

/// Dummy class to test the concept of instantiating objects in tests.
class MyClassImpl: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(MyClassImpl)

public:
  using MyClassBase::MyClassBase;

  ~MyClassImpl() override = default;

  using MyClassBase::somethingHappened;
};

/// Logs its name on each update.
class UpdateLogger: public MyClassImpl
{
public:
  SEN_NOCOPY_NOMOVE(UpdateLogger)

public:
  UpdateLogger(const std::string& name, bool needsUpdate, std::vector<std::string>& log)
    : MyClassImpl(name, sen::VarMap {}), needsUpdate_(needsUpdate), log_(log)
  {
  }

  ~UpdateLogger() override = default;

  [[nodiscard]] bool needsUpdate() const noexcept override { return needsUpdate_; }

  void update(sen::kernel::RunApi& api) override
  {
    MyClassImpl::update(api);
    log_.emplace_back(getName());
  }

private:
  bool needsUpdate_;
  std::vector<std::string>& log_;
};

/// Counts its updates.
class CountedUpdate: public MyClassImpl
{
public:
  SEN_NOCOPY_NOMOVE(CountedUpdate)

public:
  CountedUpdate(const std::string& name, const sen::VarMap& args): MyClassImpl(name, args) {}
  ~CountedUpdate() override = default;

  void update(sen::kernel::RunApi& api) override
  {
    MyClassImpl::update(api);
    ++updates_;
  }

  [[nodiscard]] int timesUpdated() const noexcept { return updates_; }

private:
  std::atomic<int> updates_ = 0;
};

SEN_EXPORT_CLASS(CountedUpdate)

/// Overrides update() as a protected member.
class ProtectedUpdate: public MyClassImpl
{
public:
  SEN_NOCOPY_NOMOVE(ProtectedUpdate)

public:
  ProtectedUpdate(const std::string& name, const sen::VarMap& args): MyClassImpl(name, args) {}
  ~ProtectedUpdate() override = default;

  [[nodiscard]] int timesUpdated() const noexcept { return updates_; }

protected:
  void update(sen::kernel::RunApi& api) override
  {
    MyClassImpl::update(api);
    ++updates_;
  }

private:
  std::atomic<int> updates_ = 0;
};

/// Inherits an override of update().
class InheritedUpdate: public CountedUpdate
{
public:
  SEN_NOCOPY_NOMOVE(InheritedUpdate)

public:
  InheritedUpdate(const std::string& name, const sen::VarMap& args): CountedUpdate(name, args) {}
  ~InheritedUpdate() override = default;
};

/// Does not override update(), and counts the calls to needsUpdate().
class AskedCounter: public MyClassImpl
{
public:
  SEN_NOCOPY_NOMOVE(AskedCounter)

public:
  AskedCounter(const std::string& name, const sen::VarMap& args): MyClassImpl(name, args) {}
  ~AskedCounter() override = default;

  [[nodiscard]] bool needsUpdate() const noexcept override
  {
    ++asked_;
    return true;
  }

  [[nodiscard]] int timesAsked() const noexcept { return asked_; }

private:
  mutable std::atomic<int> asked_ = 0;
};

SEN_EXPORT_CLASS(AskedCounter)

/// Adds objects to local.test, then runs a few cycles.
void addAndRun(const std::function<void(sen::ObjectSource&)>& addObjects)
{
  sen::kernel::TestComponent component;
  std::shared_ptr<sen::ObjectSource> source;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source = api.getSource("local.test");
      addObjects(*source);
      return sen::kernel::done();
    });
  component.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });

  sen::kernel::TestKernel kernel(&component);
  kernel.step(3);
  source.reset();
}

/// A callback that notes the second its event or change was sent at.
[[nodiscard]] auto noteSecondIn(std::vector<int64_t>& seconds)
{
  return [&seconds](const sen::EventInfo& info)
  {
    seconds.push_back(
      std::chrono::duration_cast<std::chrono::seconds>(info.creationTime.sinceEpoch().toChrono()).count());
  };
}

void runKernelStepAndDestroy(sen::kernel::TestComponent& component)
{
  sen::kernel::TestKernel kernel(&component);
  kernel.step();
}

/// A component that runs its own cycle instead of calling execLoop, as a bridge to a system with
/// its own clock does. Real-time only, so the kernel leaves it out of the set it advances. The
/// kernel waits only for a component that is inside execLoop.
class SelfDrivenComponent: public sen::kernel::TestComponent
{
public:
  SEN_NOCOPY_NOMOVE(SelfDrivenComponent)

public:
  SelfDrivenComponent() = default;
  ~SelfDrivenComponent() override = default;

  [[nodiscard]] bool isRealTimeOnly() const noexcept override { return true; }
};

/// Makes an object with the id of another.
std::shared_ptr<MyClassImpl> makeWithIdOf(const std::string& name, const sen::NativeObject& other)
{
  auto object = std::make_shared<MyClassImpl>(name, sen::VarMap {});
  sen::NativeObjectTestAccess::setId(*object, other.getId());
  return object;
}

/// Runs a component that calls `atInit` once and `atCycle` in every cycle, counted from one.
/// Returns the sorted names of the objects a reader of the bus sees in the last cycle.
std::vector<std::string> namesSeenOnTheBus(std::size_t cycles,
                                           const std::function<void(sen::ObjectSource&)>& atInit,
                                           const std::function<void(sen::ObjectSource&, std::size_t)>& atCycle)
{
  std::vector<std::string> names;
  std::shared_ptr<sen::ObjectSource> source;
  std::shared_ptr<sen::Subscription<test::MyClassInterface>> subscription;

  sen::kernel::TestComponent component;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source = api.getSource("local.test");
      atInit(*source);
      return sen::kernel::done();
    });
  component.onRun(
    [&](sen::kernel::RunApi& api)
    {
      subscription = api.selectAllFrom<test::MyClassInterface>("local.test");
      std::size_t cycle = 0U;
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            atCycle(*source, ++cycle);
                            names.clear();
                            for (const auto* object: subscription->list.getObjects())
                            {
                              names.push_back(object->asObject().getName());
                            }
                          });
    });

  {
    sen::kernel::TestKernel kernel(&component);
    kernel.step(cycles);
    subscription.reset();
    source.reset();
  }

  std::sort(names.begin(), names.end());
  return names;
}

//--------------------------------------------------------------------------------------------------------------
// Tests
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Creates a virtual-time kernel from an empty yaml string without throwing.
/// @requirements(SEN-361)
TEST(TestKernel, emptyConfig) { EXPECT_NO_THROW(auto kernel = sen::kernel::TestKernel::fromYamlString("")); }

/// @test
/// A configuration that is not valid YAML is refused with an error, in one line that names the file and the line.
TEST(TestKernel, invalidYamlIsAnError)
{
  const auto path = std::filesystem::temp_directory_path() / "sen_invalid_yaml_test.yaml";
  {
    std::ofstream file(path);
    file << "kernel:\n  sleepMin: 1\nload:\n  - name: first\n   group: [3, 4\n";
  }

  std::string error;
  try
  {
    auto kernel = sen::kernel::TestKernel::fromYamlFile(path);
  }
  catch (const std::runtime_error& err)
  {
    error = err.what();
  }
  std::filesystem::remove(path);

  EXPECT_NE(error.find("invalid YAML in '" + path.generic_string() + "' at line 5: "), std::string::npos) << error;
  EXPECT_EQ(error.find('\n'), std::string::npos) << error;
  EXPECT_EQ(error.find("ERROR"), std::string::npos) << error;
}

// Distinct from std::abort so the check below cannot pass by the two being folded together.
volatile int terminateHandlerCalls = 0;

[[noreturn]] void testTerminateHandler()
{
  terminateHandlerCalls++;
  std::abort();
}

/// @test
/// Destroying a kernel must leave crash reporting alone. It is armed once for the whole process by
/// whoever owns the process, so a kernel that never armed it must not disarm it on the way out.
/// @requirements(SEN-361)
TEST(TestKernel, destroyingAKernelLeavesTheProcessTerminateHandlerAlone)
{
  // Installing our own first, rather than reading whatever is there: a kernel destroyed by an
  // earlier test in this binary would already have changed it, and the check would then hold
  // whether or not the defect is present.
  auto* const previous = std::set_terminate(testTerminateHandler);

  {
    auto kernel = sen::kernel::TestKernel::fromYamlString("");
  }

  auto* const after = std::get_terminate();
  std::set_terminate(previous);

  EXPECT_EQ(after, testTerminateHandler);
}

/// @test
/// Steps a one-component kernel in virtual time: each step runs exactly one cycle, the cycle sees the time before
/// the advance while the kernel ends one period ahead, a property set in a cycle is readable after that step, and
/// event and property-change callbacks arrive one step later.
/// @requirements(SEN-363)
TEST(TestKernel, oneComponent)
{
  // --8<-- [start:setup]
  // to track the evolution of the test
  int32_t counter = 0;
  int32_t eventCount = 0;
  int32_t propCount = 0;
  sen::TimeStamp lastTime;

  // the object that we will stimulate
  auto object = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});

  // set up a component that will hold our object
  sen::kernel::TestComponent component;

  // on init we register the object and set a callback to track event counts
  std::shared_ptr<sen::ObjectSource> source;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source = api.getSource("local.test");
      source->add(object);
      return sen::kernel::done();
    });

  // on each iteration we track the count and last simulation time
  bool emitEvent = true;
  bool emitProp = true;
  component.onRun(
    [&](auto& api)
    {
      object->onSomethingHappened({api.getWorkQueue(), [&]() { ++eventCount; }}).keep();
      object->onPropChanged({api.getWorkQueue(), [&]() { ++propCount; }}).keep();
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            ++counter;
                            lastTime = api.getTime();
                            if (emitEvent)
                            {
                              object->somethingHappened();
                            }
                            if (emitProp)
                            {
                              object->setNextProp(object->getProp() + 1);
                            }
                          });
    });

  // create the kernel holding only our simple component
  sen::kernel::TestKernel kernel(&component);
  // --8<-- [end:setup]

  // iteration 0, time is 0
  emitEvent = false;
  emitProp = false;
  kernel.step();
  EXPECT_EQ(1, counter);
  EXPECT_EQ(0, eventCount);
  EXPECT_EQ(0, object->getProp());
  EXPECT_EQ(0, propCount);
  EXPECT_EQ(std::chrono::seconds(0), lastTime.sinceEpoch().toChrono());
  EXPECT_EQ(std::chrono::seconds(1), kernel.getTime().sinceEpoch().toChrono());

  // --8<-- [start:delay]
  // iteration 1, sim time was 1s, we have executed 2s, we emit the event
  emitEvent = true;
  emitProp = true;
  kernel.step();
  EXPECT_EQ(2, counter);
  EXPECT_EQ(0, eventCount);
  EXPECT_EQ(1, object->getProp());
  EXPECT_EQ(0, propCount);
  EXPECT_EQ(std::chrono::seconds(1), lastTime.sinceEpoch().toChrono());
  EXPECT_EQ(std::chrono::seconds(2), kernel.getTime().sinceEpoch().toChrono());

  // iteration 2, sim time was 2s, we have executed 3s, we received the event
  emitEvent = false;
  emitProp = false;
  kernel.step();
  EXPECT_EQ(3, counter);
  EXPECT_EQ(1, eventCount);
  EXPECT_EQ(1, object->getProp());
  EXPECT_EQ(1, propCount);
  EXPECT_EQ(std::chrono::seconds(2), lastTime.sinceEpoch().toChrono());
  EXPECT_EQ(std::chrono::seconds(3), kernel.getTime().sinceEpoch().toChrono());
  // --8<-- [end:delay]

  for (std::size_t i = counter; i < 10; ++i)
  {
    emitEvent = false;
    emitProp = false;
    kernel.step();
    EXPECT_EQ(i + 1, counter);
    EXPECT_EQ(1, eventCount);
    EXPECT_EQ(1, object->getProp());
    EXPECT_EQ(1, propCount);
    EXPECT_EQ(std::chrono::seconds(counter - 1), lastTime.sinceEpoch().toChrono());
    EXPECT_EQ(std::chrono::seconds(counter), kernel.getTime().sinceEpoch().toChrono());
  }

  // iteration n
  emitEvent = true;
  emitProp = true;
  kernel.step();
  EXPECT_EQ(1, eventCount);
  EXPECT_EQ(2, object->getProp());
  EXPECT_EQ(1, propCount);
  EXPECT_EQ(std::chrono::seconds(counter - 1), lastTime.sinceEpoch().toChrono());
  EXPECT_EQ(std::chrono::seconds(counter), kernel.getTime().sinceEpoch().toChrono());

  // iteration n+1 we should receive the event
  emitEvent = false;
  emitProp = false;
  kernel.step();
  EXPECT_EQ(2, eventCount);
  EXPECT_EQ(2, object->getProp());
  EXPECT_EQ(2, propCount);
  EXPECT_EQ(std::chrono::seconds(counter - 1), lastTime.sinceEpoch().toChrono());
  EXPECT_EQ(std::chrono::seconds(counter), kernel.getTime().sinceEpoch().toChrono());

  source.reset();
}

/// @test
/// Delivers a property-change callback that was subscribed before the object was added to a bus.
/// @requirements(SEN-363)
TEST(TestKernel, aCallbackSubscribedBeforeTheAddStillArrives)
{
  int32_t propCount = 0;

  auto object = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});

  // Subscribed before any kernel exists, so the object still holds the shared default queue.
  auto guard = object->onPropChanged({object.get(), [&]() { ++propCount; }});

  sen::kernel::TestComponent component;

  std::shared_ptr<sen::ObjectSource> source;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source = api.getSource("local.test");
      source->add(object);
      return sen::kernel::done();
    });

  bool emitProp = false;
  component.onRun(
    [&](auto& api)
    {
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            if (emitProp)
                            {
                              object->setNextProp(object->getProp() + 1);
                            }
                          });
    });

  sen::kernel::TestKernel kernel(&component);

  // iteration 0: registered, nothing written yet
  kernel.step();
  EXPECT_EQ(0, object->getProp());
  EXPECT_EQ(0, propCount);

  // iteration 1: the property changes, and the callback is one step behind
  emitProp = true;
  kernel.step();
  EXPECT_EQ(1, object->getProp());
  EXPECT_EQ(0, propCount);

  // iteration 2: the callback arrives
  emitProp = false;
  kernel.step();
  EXPECT_EQ(1, object->getProp());
  EXPECT_EQ(1, propCount);

  source.reset();
}

/// @test
/// Refuses a second object whose name an object on the same bus already holds, the add returning false.
/// @requirements(SEN-580)
TEST(TestKernel, repeatedNames)
{
  // the object that we will stimulate
  auto object1 = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});
  auto object2 = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});

  // set up a component that will hold our object
  sen::kernel::TestComponent component;

  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      auto source = api.getSource("local.test");
      source->add(object1);
      EXPECT_FALSE(source->add(object2));
      return sen::kernel::done();
    });

  component.onRun([&](auto& api) { return api.execLoop(std::chrono::seconds(1), [&]() {}); });

  sen::kernel::TestKernel kernel(&component);
  kernel.step();
}

/// @test
/// A component starts when the code that configures the kernel does not give it a group.
TEST(TestKernel, startsAComponentWithoutAGroup)
{
  std::promise<void> started;
  auto startedFuture = started.get_future();

  sen::kernel::TestComponent component;
  component.onRun(
    [&](auto& api)
    {
      started.set_value();
      return api.execLoop(std::chrono::milliseconds(10), []() {});
    });

  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.component.instance = &component;
  toLoad.component.info.name = "withoutGroup";

  sen::kernel::KernelConfig config;
  auto params = config.getParams();
  params.crashReportDisabled = true;
  config.setParams(std::move(params));
  config.addToLoad(std::move(toLoad));

  sen::kernel::Kernel kernel(std::move(config));
  std::ignore = kernel.run(sen::kernel::KernelBlockMode::doNotBlock);
  EXPECT_EQ(startedFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);
  kernel.requestStop();
}

/// @test
/// A component driving its own cycle can stamp what it sends with the time its data came from
/// instead of the kernel's, which is what a bridge to a system with its own clock needs.
TEST(TestKernel, commitStampsTheObjectsWithTheTimeGiven)
{
  const sen::TimeStamp originTime {sen::Duration {std::chrono::seconds {1234}}};

  auto object = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});

  SelfDrivenComponent component;
  std::shared_ptr<sen::ObjectSource> source;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source = api.getSource("local.test");
      source->add(object);
      return sen::kernel::done();
    });

  // The cycle a component runs for itself, as the python binding does. With no execLoop nothing
  // commits after this, so this stamp is the one subscribers receive.
  std::promise<void> cycleRan;
  auto cycleDone = cycleRan.get_future();
  sen::TimeStamp senTime;
  component.onRun(
    [&](auto& api)
    {
      api.drainInputs();
      api.update();
      object->setNextProp(object->getProp() + 1);
      senTime = api.getTime();
      api.commit(originTime);
      cycleRan.set_value();
      return sen::kernel::done();
    });

  sen::kernel::TestKernel kernel(&component);

  // The component has its own thread and the kernel does not step it, so wait for its cycle and
  // not for a step. The wait is bounded so a regression fails here instead of hanging the suite.
  ASSERT_EQ(std::future_status::ready, cycleDone.wait_for(std::chrono::seconds {10}));

  EXPECT_EQ(object->getLastCommitTime(), originTime);

  // The kernel kept its own time while the component tagged its data.
  EXPECT_NE(senTime, originTime);
}

/// @test
/// commit() with no argument stamps the kernel's time, so a component that does not ask for the
/// overload sees no change.
TEST(TestKernel, commitWithoutATimeStampsTheKernelsOwn)
{
  auto object = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});

  SelfDrivenComponent component;
  std::shared_ptr<sen::ObjectSource> source;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source = api.getSource("local.test");
      source->add(object);
      return sen::kernel::done();
    });

  std::promise<void> cycleRan;
  auto cycleDone = cycleRan.get_future();
  sen::TimeStamp senTime;
  component.onRun(
    [&](auto& api)
    {
      api.drainInputs();
      api.update();
      object->setNextProp(object->getProp() + 1);
      senTime = api.getTime();
      api.commit();
      cycleRan.set_value();
      return sen::kernel::done();
    });

  sen::kernel::TestKernel kernel(&component);
  ASSERT_EQ(std::future_status::ready, cycleDone.wait_for(std::chrono::seconds {10}));

  EXPECT_EQ(object->getLastCommitTime(), senTime);
}

/// @test
/// Updates only the objects that need it, in the order they were added, and none after its removal.
TEST(TestKernel, onlyTheObjectsThatNeedAnUpdateAreUpdated)
{
  std::vector<std::string> log;
  auto first = std::make_shared<UpdateLogger>("first", true, log);
  auto quiet = std::make_shared<UpdateLogger>("quiet", false, log);
  auto last = std::make_shared<UpdateLogger>("last", true, log);

  sen::kernel::TestComponent component;
  std::shared_ptr<sen::ObjectSource> source;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source = api.getSource("local.test");
      source->add(first);
      source->add(quiet);
      source->add(last);
      return sen::kernel::done();
    });

  bool removeFirst = false;
  component.onRun(
    [&](auto& api)
    {
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            if (removeFirst)
                            {
                              removeFirst = false;
                              source->remove(first);
                            }
                          });
    });

  sen::kernel::TestKernel kernel(&component);
  kernel.step(5);
  log.clear();
  kernel.step();
  EXPECT_EQ(log, (std::vector<std::string> {"first", "last"}));

  removeFirst = true;
  kernel.step();
  log.clear();
  kernel.step();
  EXPECT_EQ(log, (std::vector<std::string> {"last"}));

  source.reset();
}

/// @test
/// Tells at compile time whether a class overrides update().
TEST(TestKernel, aClassKeepsTheDefaultUpdateUnlessItOrABaseOverridesIt)
{
  EXPECT_TRUE(sen::impl::KeepsDefaultUpdate<MyClassImpl>::value);
  EXPECT_TRUE(sen::impl::KeepsDefaultUpdate<AskedCounter>::value);
  EXPECT_FALSE(sen::impl::KeepsDefaultUpdate<CountedUpdate>::value);
  EXPECT_FALSE(sen::impl::KeepsDefaultUpdate<InheritedUpdate>::value);
  EXPECT_FALSE(sen::impl::KeepsDefaultUpdate<ProtectedUpdate>::value);
}

/// @test
/// Does not ask an object added through its own class when that class does not override update().
TEST(TestKernel, anObjectAddedThroughItsClassWithoutAnUpdateIsNotAsked)
{
  auto object = std::make_shared<AskedCounter>("object", sen::VarMap {});
  addAndRun([&](sen::ObjectSource& source) { source.add(object); });
  EXPECT_EQ(object->timesAsked(), 0);
}

/// @test
/// The same, for a vector of objects.
TEST(TestKernel, objectsAddedInAVectorOfTheirClassWithoutAnUpdateAreNotAsked)
{
  std::vector<std::shared_ptr<AskedCounter>> objects {std::make_shared<AskedCounter>("first", sen::VarMap {}),
                                                      std::make_shared<AskedCounter>("second", sen::VarMap {})};
  addAndRun([&](sen::ObjectSource& source) { source.add(objects); });
  EXPECT_EQ(objects[0]->timesAsked(), 0);
  EXPECT_EQ(objects[1]->timesAsked(), 0);
}

/// @test
/// Asks an object added as a NativeObject, and updates one that overrides update().
TEST(TestKernel, objectsAddedAsNativeObjectsAreUpdated)
{
  auto quiet = std::make_shared<AskedCounter>("quiet", sen::VarMap {});
  auto updating = std::make_shared<CountedUpdate>("updating", sen::VarMap {});
  addAndRun(
    [&](sen::ObjectSource& source)
    {
      source.add(std::static_pointer_cast<sen::NativeObject>(quiet));
      source.add(std::static_pointer_cast<sen::NativeObject>(updating));
    });
  EXPECT_EQ(quiet->timesAsked(), 1);
  EXPECT_GT(updating->timesUpdated(), 0);
}

/// @test
/// Does not ask an object made by the factory of SEN_EXPORT_CLASS when its class does not override update().
TEST(TestKernel, theFactoryTellsWhetherAClassOverridesUpdate)
{
  sen::InstanceStorageType quiet;
  makeAskedCounter("quiet", {}, quiet);
  sen::InstanceStorageType updating;
  makeCountedUpdate("updating", {}, updating);

  addAndRun(
    [&](sen::ObjectSource& source)
    {
      source.add(quiet);
      source.add(updating);
    });

  EXPECT_EQ(std::dynamic_pointer_cast<AskedCounter>(quiet)->timesAsked(), 0);
  EXPECT_GT(std::dynamic_pointer_cast<CountedUpdate>(updating)->timesUpdated(), 0);
}

/// @test
/// Updates an object added through a base class when its own class overrides update().
TEST(TestKernel, anObjectAddedThroughABaseClassIsUpdated)
{
  auto object = std::make_shared<CountedUpdate>("object", sen::VarMap {});
  addAndRun([&](sen::ObjectSource& source) { source.add(std::shared_ptr<MyClassImpl>(object)); });
  EXPECT_GT(object->timesUpdated(), 0);
}

/// @test
/// Updates an object whose update() is protected.
TEST(TestKernel, aProtectedUpdateIsCalled)
{
  auto object = std::make_shared<ProtectedUpdate>("object", sen::VarMap {});
  addAndRun([&](sen::ObjectSource& source) { source.add(object); });
  EXPECT_GT(object->timesUpdated(), 0);
}

/// @test
/// Updates an object that inherits an override of update().
TEST(TestKernel, anInheritedUpdateIsCalled)
{
  auto object = std::make_shared<InheritedUpdate>("object", sen::VarMap {});
  addAndRun([&](sen::ObjectSource& source) { source.add(object); });
  EXPECT_GT(object->timesUpdated(), 0);
}

/// @test
/// An event has the time that was given to the commit that sends it, as the changes of that commit
/// do, also when it is the first commit of its component.
/// @requirements(TODO)
TEST(TestKernel, commitStampsTheEventsWithTheTimeGiven)
{
  auto object = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});

  SelfDrivenComponent component;
  std::vector<int64_t> eventSeconds;
  std::vector<int64_t> changeSeconds;
  std::promise<void> cyclesRan;
  auto cyclesDone = cyclesRan.get_future();
  component.onRun(
    [&](auto& api)
    {
      auto source = api.getSource("local.test");
      source->add(object);
      object->onSomethingHappened({api.getWorkQueue(), noteSecondIn(eventSeconds)}).keep();
      object->onPropChanged({api.getWorkQueue(), noteSecondIn(changeSeconds)}).keep();
      for (const int64_t second: {1000, 1200, 1100})
      {
        object->somethingHappened();
        object->setNextProp(object->getProp() + 1);
        api.commit(sen::TimeStamp {sen::Duration {std::chrono::seconds {second}}});
        api.drainInputs();
      }
      source.reset();
      cyclesRan.set_value();
      return sen::kernel::done();
    });

  sen::kernel::TestKernel kernel(&component);
  ASSERT_EQ(std::future_status::ready, cyclesDone.wait_for(std::chrono::seconds {10}));

  EXPECT_EQ(eventSeconds, (std::vector<int64_t> {1000, 1200, 1100}));
  EXPECT_EQ(eventSeconds, changeSeconds);
}

/// @test
/// In a stepped run an event has the time of the cycle that sent it, as the changes of that cycle do.
/// @requirements(TODO)
TEST(TestKernel, eventsHaveTheTimeOfTheirCycle)
{
  auto object = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});

  sen::kernel::TestComponent component;
  std::shared_ptr<sen::ObjectSource> source;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source = api.getSource("local.test");
      source->add(object);
      return sen::kernel::done();
    });

  std::vector<int64_t> eventSeconds;
  std::vector<int64_t> changeSeconds;
  component.onRun(
    [&](auto& api)
    {
      object->onSomethingHappened({api.getWorkQueue(), noteSecondIn(eventSeconds)}).keep();
      object->onPropChanged({api.getWorkQueue(), noteSecondIn(changeSeconds)}).keep();
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            object->somethingHappened();
                            object->setNextProp(object->getProp() + 1);
                          });
    });

  sen::kernel::TestKernel kernel(&component);
  kernel.step(4);

  // what a cycle sends is told in the next one
  EXPECT_EQ(eventSeconds, (std::vector<int64_t> {0, 1, 2}));
  EXPECT_EQ(eventSeconds, changeSeconds);
  source.reset();
}

/// @test
/// execLoop commits at the end of every cycle, so a stamp given inside its work function is
/// replaced by the kernel's. The overload is for a component that runs its own cycle.
TEST(TestKernel, execLoopReplacesAStampGivenInsideIt)
{
  const sen::TimeStamp originTime {sen::Duration {std::chrono::seconds {1234}}};

  auto object = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});

  sen::kernel::TestComponent component;
  std::shared_ptr<sen::ObjectSource> source;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source = api.getSource("local.test");
      source->add(object);
      return sen::kernel::done();
    });

  component.onRun(
    [&](auto& api)
    {
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            object->setNextProp(object->getProp() + 1);
                            api.commit(originTime);
                          });
    });

  sen::kernel::TestKernel kernel(&component);
  kernel.step();

  EXPECT_NE(object->getLastCommitTime(), originTime);
}

/// @test
/// A pipeline object whose bus address leaves the segment after the dot empty is rejected at
/// configuration load, and the error names the incomplete bus address.
TEST(TestKernel, busAddressMustBeFullySpecified)
{
  const auto* yaml = R"yaml(
build:
  - name: comp
    group: 1
    freqHz: 100
    imports: [my_package]
    objects:
      - name: obj
        class: my_package.MyClass
        bus: "session."
)yaml";
  try
  {
    sen::kernel::TestKernel::fromYamlString(yaml);
    FAIL() << "an incomplete bus address should have been rejected";
  }
  catch (const std::runtime_error& e)
  {
    // Not merely that something threw: loading throws runtime_error for an unregistered
    // class or a bad field too, so only the message pins the path this test is about.
    EXPECT_NE(std::string(e.what()).find("incomplete bus address"), std::string::npos) << e.what();
  }
}

/// @test
/// Refuses a duplicate object name on the same bus across two local participants, both while the first object is
/// still pending and after it is published.
/// @requirements(SEN-580)
TEST(TestKernel, repeatedNamesAcrossLocalParticipants)
{
  auto object1 = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});
  auto object2 = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});

  std::shared_ptr<sen::ObjectSource> source1;
  std::shared_ptr<sen::ObjectSource> source2;
  bool object1Added = false;
  bool object2Added = true;

  sen::kernel::TestComponent component1;
  component1.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source1 = api.getSource("local.test");
      object1Added = source1->add(object1);
      return sen::kernel::done();
    });
  component1.onRun([&](auto& api) { return api.execLoop(std::chrono::seconds(1), [&]() {}); });

  sen::kernel::TestComponent component2;
  component2.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source2 = api.getSource("local.test");
      object2Added = source2->add(object2);
      return sen::kernel::done();
    });
  component2.onRun([&](auto& api) { return api.execLoop(std::chrono::seconds(1), [&]() {}); });

  // Keep the first object pending during both initializations
  sen::kernel::KernelConfig config;
  sen::kernel::KernelConfig::ComponentToLoad component1ToLoad;
  component1ToLoad.component.instance = &component1;
  component1ToLoad.component.info.name = "component1";
  component1ToLoad.config.group = 2U;
  config.addToLoad(std::move(component1ToLoad));

  sen::kernel::KernelConfig::ComponentToLoad component2ToLoad;
  component2ToLoad.component.instance = &component2;
  component2ToLoad.component.info.name = "component2";
  component2ToLoad.config.group = 2U;
  config.addToLoad(std::move(component2ToLoad));

  sen::kernel::TestKernel kernel(std::move(config));

  // Check the pending object
  EXPECT_TRUE(object1Added);
  EXPECT_FALSE(object2Added);
  EXPECT_NE(source2, nullptr);

  if (object1Added && source2 != nullptr)
  {
    // Publish the first object
    kernel.step();

    // Check again with a new object when first object is already published
    auto object3 = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});
    EXPECT_FALSE(source2->add(object3));
  }

  source1.reset();
  source2.reset();
}

/// @test
/// Accepts objects with the same name from different local participants when they sit on different buses, both
/// adds succeeding.
/// @requirements(SEN-580)
TEST(TestKernel, sameNameDifferentBuses)
{
  auto object1 = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});
  auto object2 = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});

  std::shared_ptr<sen::ObjectSource> source1;
  std::shared_ptr<sen::ObjectSource> source2;
  bool object1Added = false;
  bool object2Added = false;

  sen::kernel::TestComponent component1;
  component1.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source1 = api.getSource("local.first");
      object1Added = source1->add(object1);
      return sen::kernel::done();
    });

  sen::kernel::TestComponent component2;
  component2.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source2 = api.getSource("local.second");
      object2Added = source2->add(object2);
      return sen::kernel::done();
    });

  sen::kernel::KernelConfig config;
  sen::kernel::KernelConfig::ComponentToLoad component1ToLoad;
  component1ToLoad.component.instance = &component1;
  component1ToLoad.component.info.name = "component1";
  component1ToLoad.config.group = 2U;
  config.addToLoad(std::move(component1ToLoad));

  sen::kernel::KernelConfig::ComponentToLoad component2ToLoad;
  component2ToLoad.component.instance = &component2;
  component2ToLoad.component.info.name = "component2";
  component2ToLoad.config.group = 2U;
  config.addToLoad(std::move(component2ToLoad));

  sen::kernel::TestKernel kernel(std::move(config));

  // Both objects are valid
  EXPECT_TRUE(object1Added);
  EXPECT_TRUE(object2Added);

  source1.reset();
  source2.reset();
}

/// @test
/// One list is given to two queries that find the same object. It holds the object once and tells of it once, also
/// when one of the queries ends, and lets it go when the object is gone.
/// @requirements(SEN-362)
TEST(TestKernel, aListOfTwoQueriesHoldsAnObjectOnce)
{
  auto object = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});
  std::shared_ptr<sen::ObjectSource> ownerSource;
  std::shared_ptr<sen::ObjectSource> readerSource;
  std::shared_ptr<sen::Interest> everything;
  bool removeNow = false;
  bool endOneQuery = false;
  std::ptrdiff_t added = 0;
  std::ptrdiff_t removed = 0;
  sen::ObjectList<test::MyClassInterface> list;
  std::ignore = list.onAdded([&](const auto& objects) { added += std::distance(objects.begin(), objects.end()); });
  std::ignore = list.onRemoved([&](const auto& objects) { removed += std::distance(objects.begin(), objects.end()); });

  sen::kernel::TestComponent owner;
  owner.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      ownerSource = api.getSource("local.test");
      ownerSource->add(object);
      return sen::kernel::done();
    });
  owner.onRun(
    [&](auto& api)
    {
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            if (std::exchange(removeNow, false))
                            {
                              ownerSource->remove(object);
                            }
                          });
    });

  sen::kernel::TestComponent reader;
  reader.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      api.getTypes().add(test::MyClassInterface::meta());
      readerSource = api.getSource("local.test");
      everything = sen::Interest::make("SELECT * FROM local.test", api.getTypes());
      readerSource->addSubscriber(everything, &list, true);
      readerSource->addSubscriber(
        sen::Interest::make("SELECT * FROM local.test WHERE name = \"myObject\"", api.getTypes()), &list, true);
      return sen::kernel::done();
    });
  reader.onRun(
    [&](auto& api)
    {
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            if (std::exchange(endOneQuery, false))
                            {
                              readerSource->removeSubscriber(everything, &list, true);
                            }
                          });
    });

  sen::kernel::KernelConfig config;
  sen::kernel::KernelConfig::ComponentToLoad ownerToLoad;
  ownerToLoad.component.instance = &owner;
  ownerToLoad.component.info.name = "owner";
  ownerToLoad.config.group = 2U;
  config.addToLoad(std::move(ownerToLoad));

  sen::kernel::KernelConfig::ComponentToLoad readerToLoad;
  readerToLoad.component.instance = &reader;
  readerToLoad.component.info.name = "reader";
  readerToLoad.config.group = 2U;
  config.addToLoad(std::move(readerToLoad));

  sen::kernel::TestKernel kernel(std::move(config));
  kernel.step(5);
  EXPECT_EQ(list.getObjects().size(), 1U);
  EXPECT_EQ(list.getUntypedObjects().size(), 1U);
  EXPECT_EQ(added, 1);

  endOneQuery = true;
  kernel.step(3);
  EXPECT_EQ(list.getObjects().size(), 1U);
  EXPECT_EQ(removed, 0);

  removeNow = true;
  kernel.step(3);
  EXPECT_TRUE(list.getObjects().empty());
  EXPECT_EQ(added, 1);
  EXPECT_EQ(removed, 1);

  readerSource->removeSubscriber(&list, false);
  ownerSource.reset();
  readerSource.reset();
}

/// @test
/// Refuses an object whose id is already on the bus. The first object stays.
TEST(TestKernel, repeatedIds)
{
  auto first = std::make_shared<MyClassImpl>("first", sen::VarMap {});
  auto second = makeWithIdOf("second", *first);
  bool firstAdded = false;
  bool secondAdded = true;

  const auto names = namesSeenOnTheBus(
    3U,
    [&](sen::ObjectSource& source)
    {
      firstAdded = source.add(first);
      secondAdded = source.add(second);
    },
    [](sen::ObjectSource& /*source*/, std::size_t /*cycle*/) {});

  ASSERT_TRUE(firstAdded);
  EXPECT_FALSE(secondAdded);
  EXPECT_EQ(names, std::vector<std::string> {"first"});
}

/// @test
/// Refuses only the object that repeats an id when several are added at once.
TEST(TestKernel, repeatedIdsInOneAdd)
{
  auto first = std::make_shared<MyClassImpl>("first", sen::VarMap {});
  auto second = makeWithIdOf("second", *first);
  auto third = std::make_shared<MyClassImpl>("third", sen::VarMap {});
  bool added = true;

  const auto names = namesSeenOnTheBus(
    3U,
    [&](sen::ObjectSource& source)
    { added = source.add(std::vector<std::shared_ptr<MyClassImpl>> {first, second, third}); },
    [](sen::ObjectSource& /*source*/, std::size_t /*cycle*/) {});

  EXPECT_FALSE(added);
  EXPECT_EQ(names, (std::vector<std::string> {"first", "third"}));
}

/// @test
/// Refuses an id held by a pending or published object of another participant, and accepts it on another bus.
TEST(TestKernel, repeatedIdsAcrossLocalParticipants)
{
  auto first = std::make_shared<MyClassImpl>("first", sen::VarMap {});
  auto second = makeWithIdOf("second", *first);
  auto third = makeWithIdOf("third", *first);

  std::shared_ptr<sen::ObjectSource> source1;
  std::shared_ptr<sen::ObjectSource> source2;
  std::shared_ptr<sen::ObjectSource> otherBus;
  bool firstAdded = false;
  bool secondAdded = true;
  bool thirdAdded = true;
  bool thirdAddedToOtherBus = false;

  sen::kernel::TestComponent component1;
  component1.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source1 = api.getSource("local.test");
      firstAdded = source1->add(first);
      return sen::kernel::done();
    });
  component1.onRun([&](auto& api) { return api.execLoop(std::chrono::seconds(1), [&]() {}); });

  sen::kernel::TestComponent component2;
  component2.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      source2 = api.getSource("local.test");
      otherBus = api.getSource("local.other");
      secondAdded = source2->add(second);
      return sen::kernel::done();
    });
  component2.onRun(
    [&](sen::kernel::RunApi& api)
    {
      std::size_t cycle = 0U;
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            // the first cycle's commit published the first object
                            if (++cycle == 2U)
                            {
                              thirdAdded = source2->add(third);
                              thirdAddedToOtherBus = otherBus->add(third);
                            }
                          });
    });

  // Keep the first object pending during both initializations
  sen::kernel::KernelConfig config;
  sen::kernel::KernelConfig::ComponentToLoad component1ToLoad;
  component1ToLoad.component.instance = &component1;
  component1ToLoad.component.info.name = "component1";
  component1ToLoad.config.group = 2U;
  config.addToLoad(std::move(component1ToLoad));

  sen::kernel::KernelConfig::ComponentToLoad component2ToLoad;
  component2ToLoad.component.instance = &component2;
  component2ToLoad.component.info.name = "component2";
  component2ToLoad.config.group = 2U;
  config.addToLoad(std::move(component2ToLoad));

  {
    sen::kernel::TestKernel kernel(std::move(config));
    kernel.step(3U);
    source1.reset();
    source2.reset();
    otherBus.reset();
  }

  ASSERT_TRUE(firstAdded);
  EXPECT_FALSE(secondAdded) << "an id held by a pending object of another participant was given again";
  EXPECT_FALSE(thirdAdded) << "an id held by a published object of another participant was given again";
  EXPECT_TRUE(thirdAddedToOtherBus) << "an id is held per bus, and the other bus has no object with it";
}

/// @test
/// Removing an object that was refused for its id leaves the one holding that id on the bus.
TEST(TestKernel, removingAnObjectRefusedForItsIdKeepsTheOneHoldingIt)
{
  auto first = std::make_shared<MyClassImpl>("first", sen::VarMap {});
  auto second = makeWithIdOf("second", *first);
  bool secondAdded = true;

  const auto names = namesSeenOnTheBus(
    4U,
    [&](sen::ObjectSource& source) { std::ignore = source.add(first); },
    [&](sen::ObjectSource& source, std::size_t cycle)
    {
      if (cycle == 2U)
      {
        secondAdded = source.add(second);
        source.remove(second);
      }
    });

  ASSERT_FALSE(secondAdded) << "the second object was taken, so its removal says nothing about the first";
  EXPECT_EQ(names, std::vector<std::string> {"first"}) << "removing the refused object took out the one holding its id";
}

/// @test
/// An id is free again once the object holding it has gone.
TEST(TestKernel, anIdIsFreeOnceItsObjectHasGone)
{
  auto first = std::make_shared<MyClassImpl>("first", sen::VarMap {});
  auto second = makeWithIdOf("second", *first);
  bool secondAddedWhileHeld = true;
  bool secondAddedAfter = false;

  const auto names = namesSeenOnTheBus(
    4U,
    [&](sen::ObjectSource& source) { std::ignore = source.add(first); },
    [&](sen::ObjectSource& source, std::size_t cycle)
    {
      if (cycle == 2U)
      {
        secondAddedWhileHeld = source.add(second);
        source.remove(first);
      }
      else if (cycle == 3U)
      {
        secondAddedAfter = source.add(second);
      }
    });

  ASSERT_FALSE(secondAddedWhileHeld) << "the id was given again while the first object held it";
  EXPECT_TRUE(secondAddedAfter) << "the id stayed taken after the object holding it had gone";
  EXPECT_EQ(names, std::vector<std::string> {"second"});
}

/// @test
/// A removed object holds its id until the cycle's commit, and can itself be added again before it.
TEST(TestKernel, aRemovedObjectHoldsItsIdUntilTheCommit)
{
  auto first = std::make_shared<MyClassImpl>("first", sen::VarMap {});
  auto second = makeWithIdOf("second", *first);
  bool firstAddedAgain = false;
  bool secondAddedInTheCycle = true;
  bool secondAddedAfter = false;

  const auto names = namesSeenOnTheBus(
    5U,
    [&](sen::ObjectSource& source) { std::ignore = source.add(first); },
    [&](sen::ObjectSource& source, std::size_t cycle)
    {
      if (cycle == 2U)
      {
        source.remove(first);
        firstAddedAgain = source.add(first);
        source.remove(first);
        secondAddedInTheCycle = source.add(second);
      }
      else if (cycle == 3U)
      {
        secondAddedAfter = source.add(second);
      }
    });

  ASSERT_TRUE(firstAddedAgain) << "an object removed and added again in one cycle was refused its own id";
  EXPECT_FALSE(secondAddedInTheCycle) << "the id was given again before the removal of the object holding it took "
                                         "effect";
  EXPECT_TRUE(secondAddedAfter) << "the id stayed taken after the removal took effect";
  EXPECT_EQ(names, std::vector<std::string> {"second"});
}

/// @test
/// Destroying a MessageDispatcher with a buffer-owning work item still queued clears the pending work before the
/// internal ByteBufferManager is torn down.
/// IMPORTANT NOTE: This test only fails with Asan enabled in the call to dispatcher.reset(). It does not fail without
/// sanitizers enabled.
/// @requirements(SEN-1613)
TEST(TestKernel, SafeTeardownWithPendingWork)
{
  auto tracer = [](std::string_view) { return std::unique_ptr<sen::kernel::Tracer>(nullptr); };
  auto dispatcher = std::make_unique<sen::kernel::impl::MessageDispatcher>(std::move(tracer));
  auto buffer = dispatcher->getByteBufferManager().getBuffer(1024);

  sen::kernel::impl::MessageDispatcher::WorkItem work([buf = std::move(buffer)]() mutable {}, true);
  dispatcher->enqueueMessage(std::move(work));
  dispatcher.reset();
}

/// @test
/// Runs work in the order it arrived. The first item waits up to 200 ms for another worker to run a later one.
/// @requirements(SEN-369)
TEST(TestKernel, MessageDispatcherKeepsArrivalOrder)
{
  constexpr int itemCount = 16;
  constexpr auto timeForAnotherWorker = std::chrono::milliseconds(200);

  std::mutex mutex;
  std::condition_variable ran;
  std::vector<int> order;

  sen::kernel::impl::MessageDispatcher dispatcher(sen::kernel::getDefaultTracerFactory());

  for (int i = 0; i < itemCount; ++i)
  {
    sen::kernel::impl::MessageDispatcher::WorkItem work(
      [&mutex, &ran, &order, i, timeForAnotherWorker]()
      {
        std::unique_lock lock(mutex);
        if (i == 0)
        {
          ran.wait_for(lock, timeForAnotherWorker, [&order]() { return !order.empty(); });
        }
        order.push_back(i);
        ran.notify_all();
      },
      true);
    dispatcher.enqueueMessage(std::move(work));
  }

  dispatcher.start();

  {
    std::unique_lock lock(mutex);
    ASSERT_TRUE(ran.wait_for(
      lock, std::chrono::seconds(10), [&order]() { return order.size() == static_cast<std::size_t>(itemCount); }));
  }

  dispatcher.stop();

  std::vector<int> expected(itemCount);
  std::iota(expected.begin(), expected.end(), 0);
  EXPECT_EQ(order, expected);
}

/// @test
/// A subscription attached and released during init leaves nothing behind: the kernel step and tear-down that
/// follow complete without throwing.
/// @requirements(SEN-362)
TEST(TestKernel, SafeSubscriptionLifecycle)
{
  sen::kernel::TestComponent component;

  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      auto source = api.getSource("local.test");
      sen::Subscription<sen::Object> tempSub;
      auto interest = sen::Interest::make("SELECT * FROM local.test", api.getTypes());
      tempSub.attachTo(source, interest, false);
      return sen::kernel::done();
    });

  component.onRun([&](auto& api) { return api.execLoop(std::chrono::seconds(1), [&]() {}); });

  EXPECT_NO_THROW(runKernelStepAndDestroy(component));
}

/// @test
/// A listener still attached at shutdown aborts a debug build, while a release build completes shutdown and
/// ignores the late cleanup.
/// @requirements(SEN-362)
TEST(TestKernel, LateSubscriptionDestructionLifecycle)
{
  sen::kernel::TestComponent component;
  sen::ObjectList<sen::Object> leakedList;

  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      auto source = api.getSource("local.test");
      auto interest = sen::Interest::make("SELECT * FROM local.test", api.getTypes());
      source->addSubscriber(interest, &leakedList, false);
      return sen::kernel::done();
    });

  component.onRun([&](auto& api) { return api.execLoop(std::chrono::seconds(1), [&]() {}); });

#if defined(DEBUG)
  EXPECT_DEATH(runKernelStepAndDestroy(component), ".*");
#else
  EXPECT_NO_THROW(runKernelStepAndDestroy(component));
#endif
}

/// @test
/// An explicit release after the kernel is destroyed throws nothing, and the destructor that follows is a safe
/// no-op.
/// @requirements(SEN-362)
TEST(TestKernel, SubscriptionTornDownTwice)
{
  sen::kernel::TestComponent component;
  auto sub = std::make_shared<sen::Subscription<sen::Object>>();

  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      auto source = api.getSource("local.test");
      auto interest = sen::Interest::make("SELECT * FROM local.test", api.getTypes());
      sub->attachTo(source, interest, false);
      return sen::kernel::done();
    });

  component.onRun([&](auto& api) { return api.execLoop(std::chrono::seconds(1), [&]() {}); });

  runKernelStepAndDestroy(component);

  EXPECT_NO_THROW(sub->release(true));
}

/// @test
/// Releases and destroys a subscription on a second thread while the kernel tears down, and both complete without
/// a crash.
/// @requirements(SEN-362)
TEST(TestKernel, ConcurrentSubscriptionDestruction)
{
  sen::kernel::TestComponent component;
  auto sub = std::make_shared<sen::Subscription<sen::Object>>();

  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      auto source = api.getSource("local.test");
      auto interest = sen::Interest::make("SELECT * FROM local.test", api.getTypes());
      sub->attachTo(source, interest, false);
      return sen::kernel::done();
    });

  component.onRun([&](auto& api) { return api.execLoop(std::chrono::milliseconds(10), [&]() {}); });

  auto kernel = std::make_unique<sen::kernel::TestKernel>(&component);
  kernel->step();

  std::thread destroyerThread(
    [&sub]()
    {
      std::this_thread::yield();
      sub->release(true);
      sub.reset();
    });

  kernel.reset();
  destroyerThread.join();

  SUCCEED();
}

/// @test
/// A subscription moved by construction and then by assignment keeps its objects: an object that another component
/// publishes afterwards reaches the last list, once, and neither list it was moved from, and its removal follows.
/// @requirements(SEN-362)
TEST(TestKernel, aMovedSubscriptionKeepsItsObjects)
{
  constexpr int maxSteps = 20;
  auto object = std::make_shared<MyClassImpl>("published", sen::VarMap {});

  std::shared_ptr<sen::ObjectSource> publisherSource;
  std::atomic<bool> publish {false};
  std::atomic<bool> unpublish {false};
  sen::kernel::TestComponent publisher;
  publisher.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      publisherSource = api.getSource("local.test");
      return sen::kernel::done();
    });
  publisher.onRun(
    [&](auto& api)
    {
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            if (publish.exchange(false))
                            {
                              publisherSource->add(object);
                            }
                            if (unpublish.exchange(false))
                            {
                              publisherSource->remove(object);
                            }
                          });
    });
  publisher.onUnload(
    [&](auto&& /*api*/)
    {
      publisherSource.reset();
      return sen::kernel::done();
    });

  sen::Subscription<test::MyClassInterface> first;
  std::optional<sen::Subscription<test::MyClassInterface>> second;
  sen::Subscription<test::MyClassInterface> third;
  sen::kernel::TestComponent reader;
  reader.onRun(
    [&](auto& api)
    {
      api.getTypes().add(test::MyClassInterface::meta());
      first.attachTo(
        api.getSource("local.test"), sen::Interest::make("SELECT test.MyClass FROM local.test", api.getTypes()), true);
      second.emplace(std::move(first));
      third = std::move(*second);
      return api.execLoop(std::chrono::seconds(1), []() {});
    });
  reader.onUnload(
    [&](auto&& /*api*/)
    {
      third.release();
      return sen::kernel::done();
    });

  sen::kernel::KernelConfig config;
  for (auto [component, name]: {std::pair {&publisher, "publisher"}, std::pair {&reader, "reader"}})
  {
    sen::kernel::KernelConfig::ComponentToLoad toLoad;
    toLoad.component.instance = component;
    toLoad.component.info.name = name;
    toLoad.config.group = 2U;
    config.addToLoad(std::move(toLoad));
  }
  sen::kernel::TestKernel kernel(std::move(config));
  kernel.step();

  publish = true;
  for (int i = 0; i < maxSteps && third.list.getObjects().empty(); ++i)
  {
    kernel.step();
  }
  kernel.step(2U);
  EXPECT_EQ(third.list.getObjects().size(), 1U);
  EXPECT_TRUE(first.list.getObjects().empty());
  EXPECT_TRUE(second->list.getObjects().empty());

  unpublish = true;
  for (int i = 0; i < maxSteps && !third.list.getObjects().empty(); ++i)
  {
    kernel.step();
  }
  EXPECT_TRUE(third.list.getObjects().empty());
}

/// @test
/// Monitoring is readable from a component thread while the kernel shuts down.
///
/// The kernel holds one lock across stopping and joining the component threads. A reader that waits
/// on that same lock never returns, so the join never completes and the process hangs rather than
/// failing. This test has no assertion of its own: if the deadlock comes back it stops finishing,
/// which is why the suite carries a timeout.
TEST(TestKernel, MonitoringDuringShutdownDoesNotDeadlock)
{
  sen::kernel::TestComponent component;

  std::atomic<bool> polling {true};

  component.onRun(
    [&](auto& api)
    {
      // A thread of the component's own, reading without pause. Inside the work function the read
      // only happens between cycles, which is never the moment the kernel stops.
      std::thread poller(
        [&]()
        {
          while (polling.load())
          {
            std::ignore = api.fetchMonitoringInfo();
          }
        });

      auto result = api.execLoop(std::chrono::milliseconds(1), []() {});

      polling.store(false);
      poller.join();
      return result;
    });

  auto kernel = std::make_unique<sen::kernel::TestKernel>(&component);
  kernel->step(5U);

  // The destructor requests the stop, which joins the component while that thread is still reading.
  kernel.reset();

  SUCCEED();
}

/// @test
/// Virtual-time runners report the host CPU cost of a completed cycle, but do not report real-time overruns.
/// @requirements(SEN-361)
TEST(TestKernel, VirtualTimeMonitoringDistinguishesCpuTimeFromOverruns)
{
  sen::kernel::TestComponent component;
  std::size_t cycleCount = 0U;

  component.onRun(
    [&](auto& api)
    {
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            ++cycleCount;
                            if (cycleCount == 2U)
                            {
                              const auto info = api.fetchComponentMonitoringInfo();

                              EXPECT_TRUE(info.lastCycleExecutionCpuTime.has_value());
                              EXPECT_FALSE(info.overrunCount.has_value());
                            }
                          });
    });

  sen::kernel::TestKernel kernel(&component);
  kernel.step(2U);
}

/// @test
/// Two queries of one component whose texts differ and whose ids are the same each find their own
/// object of another component, and closing and opening one again leaves the other as it was.
/// @requirements(SEN-363)
TEST(TestKernel, twoQueriesWithTheSameIdFindTheirOwnObjects)
{
  // Two texts with the same hash. A compiler may take them for one if they are written out as literals.
  const auto makeQuery = [](const std::string& name)
  { return "SELECT test.MyClass FROM local.test WHERE name = \"" + name + "\""; };
  const std::string firstQuery = makeQuery("glckdcb");
  const std::string secondQuery = makeQuery("tqartam");
  ASSERT_NE(firstQuery, secondQuery);
  ASSERT_EQ(sen::crc32(firstQuery), sen::crc32(secondQuery));

  std::shared_ptr<sen::ObjectSource> publisherSource;
  sen::kernel::TestComponent publisher;
  publisher.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      publisherSource = api.getSource("local.test");
      publisherSource->add(std::make_shared<MyClassImpl>("glckdcb", sen::VarMap {}));
      publisherSource->add(std::make_shared<MyClassImpl>("tqartam", sen::VarMap {}));
      return sen::kernel::done();
    });
  publisher.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });

  std::shared_ptr<sen::Subscription<test::MyClassInterface>> first;
  std::shared_ptr<sen::Subscription<test::MyClassInterface>> second;
  std::size_t secondChanges = 0U;
  bool wantFirst = true;
  bool wantSecond = true;

  sen::kernel::TestComponent subscriber;
  subscriber.onRun(
    [&](auto& api)
    {
      return api.execLoop(
        std::chrono::seconds(1),
        [&]()
        {
          if (wantFirst != (first != nullptr))
          {
            first = wantFirst ? api.template selectFrom<test::MyClassInterface>("local.test", firstQuery) : nullptr;
          }
          if (wantSecond != (second != nullptr))
          {
            const auto count = [&](const auto& /*objects*/) { ++secondChanges; };
            second = wantSecond
                       ? api.template selectFrom<test::MyClassInterface>("local.test", secondQuery, count, count)
                       : nullptr;
          }
        });
    });

  sen::kernel::KernelConfig config;
  sen::kernel::KernelConfig::ComponentToLoad publisherToLoad;
  publisherToLoad.component.instance = &publisher;
  publisherToLoad.component.info.name = "publisher";
  publisherToLoad.config.group = 2U;
  config.addToLoad(std::move(publisherToLoad));

  sen::kernel::KernelConfig::ComponentToLoad subscriberToLoad;
  subscriberToLoad.component.instance = &subscriber;
  subscriberToLoad.component.info.name = "subscriber";
  subscriberToLoad.config.group = 2U;
  config.addToLoad(std::move(subscriberToLoad));

  sen::kernel::TestKernel kernel(std::move(config));

  const auto expectOnly = [](const auto& subscription, const std::string& name)
  {
    ASSERT_NE(subscription, nullptr);
    ASSERT_EQ(subscription->list.getUntypedObjects().size(), 1U);
    EXPECT_EQ(subscription->list.getUntypedObjects().front()->getName(), name);
  };

  kernel.step(5U);
  expectOnly(first, "glckdcb");
  expectOnly(second, "tqartam");
  EXPECT_EQ(secondChanges, 1U);

  wantFirst = false;
  kernel.step(5U);
  EXPECT_EQ(first, nullptr);
  expectOnly(second, "tqartam");

  wantFirst = true;
  kernel.step(5U);
  expectOnly(first, "glckdcb");
  expectOnly(second, "tqartam");
  EXPECT_EQ(secondChanges, 1U);

  wantFirst = false;
  wantSecond = false;
  kernel.step(2U);
  EXPECT_EQ(first, nullptr);
  EXPECT_EQ(second, nullptr);
  publisherSource.reset();
}

/// @test
/// Objects removed and added again under their names between two cycles of a subscriber are shown to the subscriber as
/// removed, then as added, each time all in one call. Two interests of the subscriber end with the same proxies.
TEST(TestKernel, objectsRemovedAndAddedAgainBetweenTwoCyclesOfAReaderEndShown)
{
  // an object's id is drawn when it is made, so the same object is added again to keep its id
  const std::vector<std::shared_ptr<MyClassImpl>> owned {std::make_shared<MyClassImpl>("first", sen::VarMap {}),
                                                         std::make_shared<MyClassImpl>("second", sen::VarMap {}),
                                                         std::make_shared<MyClassImpl>("third", sen::VarMap {})};

  // the owner runs ten cycles to the reader's one, so the removal and the new addition reach the reader together
  std::shared_ptr<sen::ObjectSource> ownerSource;
  std::size_t ownerCycle = 0U;

  sen::kernel::TestComponent owner;
  owner.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      ownerSource = api.getSource("local.test");
      ownerSource->add(owned);
      return sen::kernel::done();
    });
  owner.onRun(
    [&](auto& api)
    {
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            ++ownerCycle;
                            if (ownerCycle == 13U)
                            {
                              ownerSource->remove(owned);
                            }
                            if (ownerCycle == 14U)
                            {
                              ownerSource->add(owned);
                            }
                          });
    });

  std::vector<std::string> told;
  auto subscription = std::make_shared<sen::Subscription<sen::Object>>();
  auto overlapping = std::make_shared<sen::Subscription<sen::Object>>();

  sen::kernel::TestComponent reader;
  reader.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      const auto count = [](const auto& objects)
      { return std::to_string(std::distance(objects.untypedBegin, objects.untypedEnd)); };
      std::ignore = subscription->list.onAdded([&](const auto& added) { told.push_back("added " + count(added)); });
      std::ignore =
        subscription->list.onRemoved([&](const auto& removed) { told.push_back("removed " + count(removed)); });
      subscription->attachTo(
        api.getSource("local.test"), sen::Interest::make("SELECT * FROM local.test", api.getTypes()), false);
      overlapping->attachTo(api.getSource("local.test"),
                            sen::Interest::make("SELECT * FROM local.test WHERE 30 > 0", api.getTypes()),
                            false);
      return sen::kernel::done();
    });
  reader.onRun([&](auto& api) { return api.execLoop(std::chrono::seconds(10), [&]() {}); });

  sen::kernel::KernelConfig config;
  sen::kernel::KernelConfig::ComponentToLoad ownerToLoad;
  ownerToLoad.component.instance = &owner;
  ownerToLoad.component.info.name = "owner";
  ownerToLoad.component.config.group = 2U;
  ownerToLoad.config.group = 2U;
  config.addToLoad(std::move(ownerToLoad));

  sen::kernel::KernelConfig::ComponentToLoad readerToLoad;
  readerToLoad.component.instance = &reader;
  readerToLoad.component.info.name = "reader";
  readerToLoad.component.config.group = 2U;
  readerToLoad.config.group = 2U;
  config.addToLoad(std::move(readerToLoad));

  {
    sen::kernel::TestKernel kernel(std::move(config));
    kernel.step(35U);

    const std::vector<std::string> expected {"added 3", "removed 3", "added 3"};
    EXPECT_EQ(told, expected);

    const auto& objects = subscription->list.getUntypedObjects();
    const auto& overlappingObjects = overlapping->list.getUntypedObjects();
    EXPECT_EQ(objects.size(), owned.size());
    EXPECT_TRUE(
      std::is_permutation(objects.begin(), objects.end(), overlappingObjects.begin(), overlappingObjects.end()));

    ownerSource.reset();
  }
}
