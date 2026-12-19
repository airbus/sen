// === pipeline_test.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// An object a pipeline builds from its YAML, with this file in the binding's place: hosting.PipeShip is exported, the
// kernel's pipeline builds it, and its hooks use the host the C library hands it. It takes sources and subscriptions,
// makes, publishes and releases objects of its own, calls, requests and registers, all on the pipeline's thread, and
// is refused off it and outside its registered life. A plain C++ component on the same bus reads and calls it.

// test support
#include "publishing_support.h"

// generated code
#include "stl/hosting.stl.h"

// the C library
#include "counts.h"
#include "objects.h"
#include "owned.h"
#include "sen/c/glue.h"
#include "sen/c/sen.h"

// sen
#include "sen/core/base/timestamp.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/kernel/component_api.h"

// google test
#include <gtest/gtest.h>

// std
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::bindings::publishing
{
namespace
{

constexpr const char* bus = "local.pipes";
constexpr const char* shipQuery = "SELECT hosting.Ship FROM local.pipes";

//--------------------------------------------------------------------------------------------------------------
// The binding: one side per object, the pipeline's own and each of its children
//--------------------------------------------------------------------------------------------------------------

/// A call's completion, as the binding records it.
struct Done
{
  std::atomic<int> count {0};
  std::atomic<int32_t> outcome {SEN_CALL_UNKNOWN};
  std::string message;  ///< written before count, read after it
  std::vector<uint8_t> result;
};

/// One object's binding side; the bodies' record is its base. Its hooks and bodies run on the pipeline's thread; the
/// test reads what they wrote after a sync point: a posted task's return, a counter it waits for, or the kernel's join.
struct Side: Bodies
{
  using Task = std::function<void(Side&, sen_object)>;

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  bool root = false;  ///< the pipeline's own object, whose update runs the test's tasks
  std::atomic<int> registered {0};
  std::atomic<int> updates {0};
  std::atomic<int> unregistered {0};
  std::atomic<int> released {0};
  std::atomic<int> freed {0};
  std::thread::id builder;
  sen_object self = nullptr;
  sen_host host = nullptr;

  Task whenBuilt;         ///< inside the export's make, once the object is built
  Task whenRegistered;    ///< inside registered
  Task whenUnregistered;  ///< inside unregistered
  Task whenReleased;      ///< inside released
  Task whenFreed;         ///< inside user_free

  TaskQueue<Side&, sen_object> tasks;  ///< the test's tasks, run by the root's update
  int freedAtReleased = -1;
  uint64_t heldAtReleased = 0U;  ///< the process's held answers when released ran
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  /// Keeps an entry's status and the library's last error under a name the test reads back.
  void note(const std::string& what, sen_status status)
  {
    const char* text = sen_last_error();
    const std::scoped_lock lock(mutex_);
    statuses_[what] = status;
    texts_[what] = text == nullptr ? std::string() : std::string(text);
  }

  [[nodiscard]] sen_status statusOf(const std::string& what)
  {
    const std::scoped_lock lock(mutex_);
    const auto found = statuses_.find(what);
    return found == statuses_.end() ? SEN_E_INTERNAL : found->second;
  }

  [[nodiscard]] std::string textOf(const std::string& what)
  {
    const std::scoped_lock lock(mutex_);
    const auto found = texts_.find(what);
    return found == texts_.end() ? std::string("(not tried)") : found->second;
  }

private:
  std::mutex mutex_;
  std::map<std::string, sen_status> statuses_;
  std::map<std::string, std::string> texts_;
};

extern "C"
{

static void sideRegistered(void* user, sen_object self)
{
  auto& side = recordOf<Side>(user);
  if (side.root)
  {
    side.runner = std::this_thread::get_id();
  }
  side.onHookThread();
  if (side.whenRegistered)
  {
    side.whenRegistered(side, self);
  }
  ++side.registered;
}

static void sideUpdate(void* user, sen_object self)
{
  auto& side = recordOf<Side>(user);
  side.onHookThread();
  if (side.root)
  {
    side.tasks.runAll(side, self);
  }
  ++side.updates;
}

static void sideUnregistered(void* user, sen_object self)
{
  auto& side = recordOf<Side>(user);
  side.onHookThread();
  if (side.whenUnregistered)
  {
    side.whenUnregistered(side, self);
  }
  ++side.unregistered;
}

static sen_status sideReleased(void* user, sen_object self)
{
  auto& side = recordOf<Side>(user);
  side.onHookThread();
  side.freedAtReleased = side.freed.load();
  side.heldAtReleased = sen::c::impl::counts().heldAnswers.load();
  if (side.whenReleased)
  {
    side.whenReleased(side, self);
  }
  ++side.released;
  return SEN_OK;
}

static void freeSide(void* user)
{
  auto& side = recordOf<Side>(user);
  if (side.whenFreed)
  {
    side.whenFreed(side, side.self);
  }
  ++side.freed;
}

static void recordDone(void* user,
                       sen_call call,
                       int32_t outcome,
                       const uint8_t* result,
                       size_t resultLen,
                       const char* message)
{
  std::ignore = call;
  auto* done = static_cast<Done*>(user);
  done->outcome = outcome;
  done->message = message == nullptr ? std::string() : std::string(message);
  done->result.assign(result, result + resultLen);  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
  ++done->count;
}

}  // extern "C"

/// A table for a Ship with the side's hooks and the shared bodies; the pipeline's own object also gets released.
[[nodiscard]] Table tableFor(Side& side)
{
  Table result = tableWithBodies(ship(), side);
  result.table.user_free = &freeSide;
  result.table.registered = &sideRegistered;
  result.table.update = &sideUpdate;
  result.table.unregistered = &sideUnregistered;
  result.table.released = side.root ? &sideReleased : nullptr;
  return result;
}

extern "C"
{

static sen_status makePiped(void* user, const char* name, const uint8_t* ctor, size_t ctorLen)
{
  auto* side = static_cast<Side*>(user);
  side->builder = std::this_thread::get_id();
  Table table = tableFor(*side);
  sen_object made = nullptr;
  if (const sen_status status = sen_owned_take_exported(ship().getId().get(), name, ctor, ctorLen, &table.table, &made);
      status != SEN_OK)
  {
    return status;
  }
  side->self = made;
  side->note("owned_host", sen_owned_host(made, &side->host));
  if (side->whenBuilt)
  {
    side->whenBuilt(*side, made);
  }
  return SEN_OK;
}

}  // extern "C"

//--------------------------------------------------------------------------------------------------------------
// The fixture
//--------------------------------------------------------------------------------------------------------------

class PipelineObject: public ::testing::Test
{
protected:
  static void SetUpTestSuite() { linkTheGlue(); }

  void SetUp() override
  {
    piped_.root = true;
    // Before any kernel holds the types; the export of a name and class a second time replaces its make and user.
    ASSERT_EQ(sen_export_class(ship().getId().get(), "hosting", "PipeShip", &makePiped, &piped_), SEN_OK)
      << sen_last_error();
  }

  void TearDown() override
  {
    stop();
    if (kernel_ != nullptr)
    {
      std::ignore = sen_kernel_release(kernel_);
      kernel_ = nullptr;
    }
    if (piped_.host != nullptr && !hostReleased_)
    {
      std::ignore = sen_host_release(piped_.host);
    }
  }

  /// The configuration of a pipeline that builds one hosting.PipeShip on the bus, with the entry's further lines.
  [[nodiscard]] static std::string pipeYaml(const std::string& objectBus, const std::string& moreEntryLines = "")
  {
    return std::string("kernel:\n  appName: sen_pipeline_tests\n") +
           "build:\n"
           "  - name: pipe\n"
           "    group: 3\n"
           "    freqHz: 200\n"
           "    imports: []\n"
           "    objects:\n"
           "      - class: hosting.PipeShip\n"
           "        name: piped\n"
           "        bus: " +
           objectBus +
           "\n"
           "        hull: oak\n" +
           moreEntryLines;
  }

  /// A kernel whose pipeline builds one hosting.PipeShip on the bus, or another, beside the C++ consumer, which reads
  /// the bus; returns once the object has run its first update.
  void start(const std::string& objectBus = bus)
  {
    sen_config config = nullptr;
    ASSERT_EQ(sen_config_take_from_yaml_string(pipeYaml(objectBus).c_str(), &config), SEN_OK) << sen_last_error();
    addCppComponent(config, consumer_, "cpp-consumer", 1U);
    ASSERT_EQ(sen_kernel_take_new(config, &kernel_), SEN_OK) << sen_last_error();
    baseline_ = readCounts();  // what earlier tests left in this process counts too
    ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
    ASSERT_TRUE(eventually([this] { return piped_.updates.load() > 0; })) << "the pipeline's object never updated";
    callerQueue_.enable();
  }

  /// Stops and joins the kernel and reads the counts after the join.
  void stop()
  {
    if (kernel_ == nullptr || joined_)
    {
      return;
    }
    std::ignore = sen_kernel_request_stop(kernel_, 0);
    std::ignore = sen_kernel_join(kernel_, nullptr);
    joined_ = true;
    counts_ = readCounts();
  }

  /// Runs the task inside the pipeline's object's next update, on the pipeline's thread.
  [[nodiscard]] bool onPiped(Side::Task task)
  {
    if (kernel_ == nullptr || joined_)
    {
      ADD_FAILURE() << "a task for a pipeline that is not running";
      return false;
    }
    return piped_.tasks.post(std::move(task), "the pipeline's object");
  }

  [[nodiscard]] bool onConsumer(CppConsumer::Task task) { return consumer_.post(std::move(task)); }

  /// A ship the pipeline's object builds as its own, its side kept by the fixture.
  [[nodiscard]] static sen_object makeChild(Side& self, const std::string& name, Side& child)
  {
    child.root = false;
    child.runner = self.runner;
    Table table = tableFor(child);
    const auto ctor = encode(std::string("pine"));
    sen_object made = nullptr;
    self.note("child_take " + name,
              sen_host_owned_take_new(
                self.host, ship().getId().get(), name.c_str(), ctor.data(), ctor.size(), &table.table, &made));
    return made;
  }

protected:
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  std::vector<std::promise<std::string>> keptPromises_;  // the C++ ship's unanswered plots, freed after the kernel
  sen::impl::WorkQueue callerQueue_ {0U, false};         // a typed caller's queue, drained by the test
  CppConsumer consumer_ {bus};
  sen_kernel kernel_ = nullptr;
  bool joined_ = false;
  bool hostReleased_ = false;
  sen_counts counts_ {};
  sen_counts baseline_ {};

  // What the tests' hooks write and read, kept here: a hook runs on the pipeline's thread until the kernel's join,
  // after the test body.
  Side piped_;    // the pipeline's own object, the export's user
  Side child_;    // a ship it builds as its own
  Side sibling_;  // and a second one
  sen_source source_ = nullptr;
  sen_object made_ = nullptr;
  std::array<sen_object, 2> children_ {};
  sen_subscription subscription_ = nullptr;
  sen_subscription childSubscription_ = nullptr;
  sen_status childEnded_ = SEN_E_INTERNAL;
  std::array<Done, 3> done_ {};
  std::array<sen_call, 3> calls_ {};
  std::array<sen_registration, 2> registrations_ {};
  std::atomic<int> changes_ {0};
  std::atomic<int> events_ {0};
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

//--------------------------------------------------------------------------------------------------------------
// Tests
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the export's make stages the object and makes nothing: a source, a subscription and an object of its own
/// are refused there, and the value staged reaches a C++ reader; the hooks then run on the pipeline's thread.
TEST_F(PipelineObject, itsMakeStagesItAndMakesNothing)
{
  piped_.whenBuilt = [this](Side& side, sen_object self)
  {
    sen_source source = nullptr;
    side.note("build source", sen_host_source_take(side.host, bus, &source));
    sen_subscription sub = nullptr;
    side.note("build subscription",
              sen_host_subscription_take_new(side.host, nullptr, shipQuery, nullptr, nullptr, 0U, &sub));
    const auto ctor = encode(std::string("pine"));
    Table table = tableFor(child_);
    sen_object child = nullptr;
    side.note("build child",
              sen_host_owned_take_new(
                side.host, ship().getId().get(), "early", ctor.data(), ctor.size(), &table.table, &child));
    const auto berth = encode(uint32_t {1U});
    sen_call call = nullptr;
    side.note(
      "build call",
      sen_object_call(
        self, methodId(ship(), "dock"), berth.data(), berth.size(), nullptr, &recordDone, &done_[0], nullptr, &call));
    const auto speed = encode(3.5);
    side.note("build stage", sen_owned_stage(self, propertyId(ship(), "speed"), speed.data(), speed.size()));
  };
  ASSERT_NO_FATAL_FAILURE(start());

  EXPECT_EQ(piped_.statusOf("owned_host"), SEN_OK);
  EXPECT_EQ(piped_.statusOf("build source"), SEN_E_STATE) << piped_.textOf("build source");
  EXPECT_EQ(piped_.statusOf("build subscription"), SEN_E_STATE) << piped_.textOf("build subscription");
  EXPECT_EQ(piped_.statusOf("build child"), SEN_E_STATE) << piped_.textOf("build child");
  EXPECT_EQ(piped_.statusOf("build call"), SEN_E_STATE) << piped_.textOf("build call");
  for (const char* what: {"build source", "build subscription", "build child", "build call"})
  {
    EXPECT_NE(piped_.textOf(what).find("in its make"), std::string::npos)
      << what << ": refused for being in the make, not for something else: " << piped_.textOf(what);
  }
  EXPECT_EQ(piped_.statusOf("build stage"), SEN_OK) << piped_.textOf("build stage");

  std::optional<double> speed;
  ASSERT_TRUE(eventually(
    [&]
    {
      std::ignore = onConsumer(
        [&](sen::kernel::RunApi&, CppConsumer& consumer)
        {
          if (auto* object = consumer.shipNamed("piped"); object != nullptr)
          {
            speed = object->getSpeed();
          }
        });
      return speed.has_value();
    }))
    << "the C++ consumer never saw the pipeline's ship";
  EXPECT_DOUBLE_EQ(*speed, 3.5) << "the value staged in the make";
  EXPECT_NE(piped_.runner, piped_.builder) << "the make runs on the kernel's thread, the hooks on the pipeline's";
  EXPECT_FALSE(piped_.offRunner.load()) << "every hook and body ran on the pipeline's thread";
}

/// @test
/// Verifies its read-only static is staged in its make and in its registered hook, and refused once registered has
/// returned, which leaves the value staged in registered.
TEST_F(PipelineObject, itsReadOnlyStaticIsSetUntilItsRegisteredReturns)
{
  piped_.whenBuilt = [](Side& side, sen_object self)
  {
    const auto flag = encode(std::string("ES"));
    side.note("make flag", sen_owned_stage(self, propertyId(ship(), "flag"), flag.data(), flag.size()));
  };
  piped_.whenRegistered = [](Side& side, sen_object self)
  {
    const auto flag = encode(std::string("PT"));
    side.note("registered flag", sen_owned_stage(self, propertyId(ship(), "flag"), flag.data(), flag.size()));
  };
  ASSERT_NO_FATAL_FAILURE(start());
  EXPECT_EQ(piped_.statusOf("make flag"), SEN_OK) << piped_.textOf("make flag");
  EXPECT_EQ(piped_.statusOf("registered flag"), SEN_OK) << piped_.textOf("registered flag");

  sen_status late = SEN_E_INTERNAL;
  std::string lateText;
  std::string staged;
  ASSERT_TRUE(onPiped(
    [&](Side&, sen_object self)
    {
      const auto flag = encode(std::string("FR"));
      late = sen_owned_stage(self, propertyId(ship(), "flag"), flag.data(), flag.size());
      lateText = sen_last_error();
      uint8_t out[16] = {};
      size_t needed = 0U;
      if (sen_owned_staged(self, propertyId(ship(), "flag"), out, sizeof(out), &needed) == SEN_OK)
      {
        staged = decode<std::string>(out, needed);
      }
    }));
  EXPECT_EQ(late, SEN_E_STATE) << "a set in an update, after registered returned: " << lateText;
  EXPECT_EQ(staged, "PT") << "the refused set staged nothing";
}

/// @test
/// Verifies an entry's value that does not convert to its property's type fails the kernel's start, naming the
/// property, and that no object is built. A component of the binding in a later group makes the start wait for the
/// pipeline's group, so the start answers the failure.
TEST_F(PipelineObject, anEntryValueOfTheWrongTypeFailsTheStartAndNamesTheProperty)
{
  sen_config config = nullptr;
  ASSERT_EQ(sen_config_take_from_yaml_string(pipeYaml(bus, "        speed: fast\n").c_str(), &config), SEN_OK)
    << sen_last_error();
  sen_component_desc desc {};
  desc.size = static_cast<uint32_t>(sizeof(sen_component_desc));
  desc.name = "after-the-pipe";
  desc.group = 4U;
  desc.cycle_ns = cycleNs;
  sen_component_hooks hooks {};
  hooks.size = static_cast<uint32_t>(sizeof(sen_component_hooks));
  sen_component later = nullptr;
  ASSERT_EQ(sen_config_add_component(config, &desc, &hooks, &later), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_kernel_take_new(config, &kernel_), SEN_OK) << sen_last_error();

  EXPECT_EQ(sen_kernel_start(kernel_), SEN_E_INTERNAL);
  const std::string message = sen_last_error();
  EXPECT_NE(message.find("the value of speed"), std::string::npos) << message;
  EXPECT_FALSE(piped_.updates.load() > 0) << "the object was built and ran";

  stop();
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
  EXPECT_EQ(sen_component_release(later), SEN_OK) << sen_last_error();
}

/// @test
/// Verifies a pipeline's object reads its pipeline's period through its host, in an update.
TEST_F(PipelineObject, itsHostAnswersItsPipelinesPeriod)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_status status = SEN_E_INTERNAL;
  sen_duration_ns period = 0;
  sen_bool present = 0;
  ASSERT_TRUE(
    onPiped([&](Side& inside, sen_object) { status = sen_host_target_cycle(inside.host, &period, &present); }));
  EXPECT_EQ(status, SEN_OK);
  EXPECT_EQ(present, 1);
  EXPECT_EQ(period, 5000000) << "the build entry's freqHz of 200";
}

/// @test
/// Verifies its registered hook subscribes and takes a source, and its updates see the rows: its own and a C++ ship
/// published later.
TEST_F(PipelineObject, itSubscribesInRegisteredAndSeesTheRows)
{
  piped_.whenRegistered = [this](Side& side, sen_object)
  {
    side.note("subscription",
              sen_host_subscription_take_new(side.host, nullptr, shipQuery, nullptr, nullptr, 0U, &subscription_));
  };
  ASSERT_NO_FATAL_FAILURE(start());
  ASSERT_EQ(piped_.statusOf("subscription"), SEN_OK) << piped_.textOf("subscription");

  ASSERT_TRUE(onConsumer([this](sen::kernel::RunApi& api, CppConsumer&)
                         { EXPECT_TRUE(api.getSource(bus)->add(std::make_shared<CppShip>("cpp-1", keptPromises_))); }));
  sen_status borrow = SEN_E_INTERNAL;
  size_t count = 0U;
  ASSERT_TRUE(eventually(
    [&]
    {
      std::ignore = onPiped(
        [&](Side&, sen_object)
        {
          sen_object borrowed = nullptr;
          borrow = sen_subscription_object_borrow_by_name(subscription_, "cpp-1", &borrowed);
          std::ignore = sen_subscription_count(subscription_, &count);
        });
      return borrow == SEN_OK;
    }))
    << "the pipeline's object never saw the C++ ship; it saw " << count;
  EXPECT_GE(count, 1U);

  stop();
  EXPECT_EQ(counts_.subscriptions, baseline_.subscriptions) << "the release ended the subscription";
}

/// @test
/// Verifies it makes, publishes, removes and releases a ship of its own, which the C++ consumer sees come and go;
/// that its own object is refused in a publish batch and in sen_owned_release; and that the child's removal during the
/// run leaves its subscription and its own handle answering.
TEST_F(PipelineObject, itPublishesRemovesAndReleasesAnObjectOfItsOwn)
{
  piped_.whenRegistered = [this](Side& side, sen_object)
  {
    side.note("source", sen_host_source_take(side.host, bus, &source_));
    side.note("subscription",
              sen_host_subscription_take_new(side.host, nullptr, shipQuery, nullptr, nullptr, 0U, &subscription_));
    made_ = makeChild(side, "child-1", child_);
    side.note("publish", sen_source_add(source_, &made_, 1U));
  };
  ASSERT_NO_FATAL_FAILURE(start());
  ASSERT_EQ(piped_.statusOf("source"), SEN_OK) << piped_.textOf("source");
  ASSERT_EQ(piped_.statusOf("child_take child-1"), SEN_OK) << piped_.textOf("child_take child-1");
  ASSERT_EQ(piped_.statusOf("publish"), SEN_OK) << piped_.textOf("publish");
  ASSERT_TRUE(eventually([this] { return consumer_.seesShip("child-1"); })) << "the C++ consumer never saw the child";

  sen_host childHost = nullptr;
  sen_status selfBatch = SEN_E_INTERNAL;
  sen_status selfRelease = SEN_E_INTERNAL;
  ASSERT_TRUE(onPiped(
    [&](Side& inside, sen_object self)
    {
      std::ignore = sen_owned_host(made_, &childHost);
      selfBatch = sen_source_add(source_, &self, 1U);
      inside.note("self batch", selfBatch);
      selfRelease = sen_owned_release(self);
      inside.note("child fail_hook", sen_owned_fail_hook(made_, "outside its hooks"));
    }));
  EXPECT_EQ(childHost, piped_.host) << "a child shares its parent's host";
  EXPECT_EQ(selfBatch, SEN_E_REFUSED) << piped_.textOf("self batch");
  EXPECT_EQ(selfRelease, SEN_E_UNSUPPORTED);
  EXPECT_EQ(piped_.statusOf("child fail_hook"), SEN_E_STATE)
    << "a child reports a hook's failure as its parent does, from inside a hook: " << piped_.textOf("child fail_hook");

  sen_status removed = SEN_E_INTERNAL;
  sen_status childReleased = SEN_E_INTERNAL;
  ASSERT_TRUE(onPiped(
    [&](Side&, sen_object)
    {
      removed = sen_source_remove(source_, &made_, 1U);
      childReleased = sen_owned_release(made_);
    }));
  EXPECT_EQ(removed, SEN_OK) << sen_last_error();
  EXPECT_EQ(childReleased, SEN_OK) << sen_last_error();
  ASSERT_TRUE(eventually([this] { return !consumer_.seesShip("child-1"); })) << "the child never left the bus";
  EXPECT_EQ(child_.unregistered.load(), 1);
  EXPECT_TRUE(eventually([this] { return child_.freed.load() == 1; })) << "the child's binding side never ended";

  size_t count = 0U;
  sen_status counted = SEN_E_INTERNAL;
  sen_status staged = SEN_E_INTERNAL;
  ASSERT_TRUE(onPiped(
    [&](Side&, sen_object self)
    {
      counted = sen_subscription_count(subscription_, &count);
      const auto speed = encode(2.0);
      staged = sen_owned_stage(self, propertyId(ship(), "speed"), speed.data(), speed.size());
    }));
  EXPECT_EQ(counted, SEN_OK) << "the parent's subscription outlives its child";
  EXPECT_EQ(staged, SEN_OK) << "the parent's own handle still answers";

  stop();
  EXPECT_EQ(counts_.owned_objects, baseline_.owned_objects);
}

/// @test
/// Verifies a child's registered that fails inside the add fails it with the hook's text and leaves nothing published:
/// the child runs unregistered and stays the binding's, unpublished, and the C++ consumer never sees it.
TEST_F(PipelineObject, aChildsRegisteredThatFailsInsideAnAddLeavesNothingPublished)
{
  child_.whenRegistered = [](Side&, sen_object self)
  { std::ignore = sen_owned_fail_hook(self, "the child's registered failed"); };
  piped_.whenRegistered = [this](Side& side, sen_object)
  {
    side.note("source", sen_host_source_take(side.host, bus, &source_));
    made_ = makeChild(side, "child-6", child_);
    side.note("publish", sen_source_add(source_, &made_, 1U));
  };
  ASSERT_NO_FATAL_FAILURE(start());
  ASSERT_EQ(piped_.statusOf("source"), SEN_OK) << piped_.textOf("source");
  ASSERT_EQ(piped_.statusOf("child_take child-6"), SEN_OK) << piped_.textOf("child_take child-6");
  EXPECT_EQ(piped_.statusOf("publish"), SEN_E_INTERNAL);
  EXPECT_EQ(piped_.textOf("publish"), "the child's registered failed");
  EXPECT_EQ(child_.registered.load(), 1);
  EXPECT_EQ(child_.unregistered.load(), 1) << "the add took the child back";
  EXPECT_EQ(child_.freed.load(), 0) << "the child's binding side is kept";

  // The library's record of the child is the pipeline's thread's to read. A second ship, published after the failed
  // add, reaches the consumer after anything that add left on the bus.
  bool published = true;
  bool removed = true;
  sen_status marked = SEN_E_INTERNAL;
  ASSERT_TRUE(onPiped(
    [&](Side& inside, sen_object)
    {
      const sen::c::impl::OwnedState* state = sen::c::impl::toObjectRecord(made_)->owned();
      published = state->source != nullptr;
      removed = state->removed;
      const sen_object later = makeChild(inside, "marker-6", sibling_);
      marked = sen_source_add(source_, &later, 1U);
    }));
  EXPECT_FALSE(published) << "the library holds the child unpublished";
  EXPECT_FALSE(removed) << "and not removed";
  ASSERT_EQ(marked, SEN_OK) << piped_.textOf("child_take marker-6");
  ASSERT_TRUE(eventually([this] { return consumer_.seesShip("marker-6"); }))
    << "the C++ consumer never saw the second ship";
  EXPECT_FALSE(consumer_.seesShip("child-6")) << "the child reached the bus";

  stop();
  EXPECT_EQ(counts_.owned_objects, baseline_.owned_objects);
}

/// @test
/// Verifies a child's unregistered that fails inside the remove fails it with the hook's text and leaves the batch
/// removed: the child and the sibling after it run unregistered and end, the C++ consumer sees both go, and a second
/// remove or a publish of the child answers as for any removed object.
TEST_F(PipelineObject, aChildsUnregisteredThatFailsInsideARemoveLeavesItRemoved)
{
  child_.whenUnregistered = [](Side&, sen_object self)
  { std::ignore = sen_owned_fail_hook(self, "the child's unregistered failed"); };
  piped_.whenRegistered = [this](Side& side, sen_object)
  {
    side.note("source", sen_host_source_take(side.host, bus, &source_));
    children_ = {makeChild(side, "child-7", child_), makeChild(side, "sibling-7", sibling_)};
    side.note("publish", sen_source_add(source_, children_.data(), children_.size()));
  };
  ASSERT_NO_FATAL_FAILURE(start());
  ASSERT_EQ(piped_.statusOf("publish"), SEN_OK) << piped_.textOf("publish");
  ASSERT_TRUE(eventually([this] { return consumer_.seesShip("child-7") && consumer_.seesShip("sibling-7"); }))
    << "the C++ consumer never saw both children";

  sen_status removed = SEN_E_INTERNAL;
  std::string removedText;
  bool published = true;
  bool markedRemoved = false;
  bool recordRemoved = false;
  sen_status removedAgain = SEN_E_INTERNAL;
  sen_status publishedAgain = SEN_E_INTERNAL;
  std::array<sen_status, 2> released {SEN_E_INTERNAL, SEN_E_INTERNAL};
  ASSERT_TRUE(onPiped(
    [&](Side&, sen_object)
    {
      removed = sen_source_remove(source_, children_.data(), children_.size());
      removedText = sen_last_error();
      const sen::c::impl::OwnedState* state = sen::c::impl::toObjectRecord(children_[0])->owned();
      published = state->source != nullptr;
      markedRemoved = state->removed;
      recordRemoved = state->record->isRemoved();
      removedAgain = sen_source_remove(source_, children_.data(), 1U);
      publishedAgain = sen_source_add(source_, children_.data(), 1U);
      released = {sen_owned_release(children_[0]), sen_owned_release(children_[1])};
    }));
  EXPECT_EQ(removed, SEN_E_INTERNAL);
  EXPECT_EQ(removedText, "the child's unregistered failed");
  EXPECT_FALSE(published) << "the library holds the child unpublished";
  EXPECT_TRUE(markedRemoved) << "and removed, as a remove that succeeds leaves it";
  EXPECT_TRUE(recordRemoved) << "its handle answers as removed on any thread";
  EXPECT_EQ(child_.unregistered.load(), 1);
  EXPECT_EQ(sibling_.unregistered.load(), 1) << "the sibling after the failing child was unregistered too";
  EXPECT_EQ(child_.freed.load(), 1) << "the child's binding side ended";
  EXPECT_EQ(sibling_.freed.load(), 1) << "the sibling's binding side ended";
  EXPECT_EQ(removedAgain, SEN_E_DETACHED) << "a removed object is not removed again";
  EXPECT_EQ(publishedAgain, SEN_E_DETACHED) << "a removed object is not published again";
  EXPECT_EQ(released[0], SEN_OK);
  EXPECT_EQ(released[1], SEN_OK);
  ASSERT_TRUE(eventually([this] { return !consumer_.seesShip("child-7") && !consumer_.seesShip("sibling-7"); }))
    << "the C++ consumer still sees a child";

  stop();
  EXPECT_EQ(counts_.owned_objects, baseline_.owned_objects);
}

/// @test
/// Verifies its calls and requests: on a child, from registered, before its first update, with and without a
/// deadline; the deadline starts at the first sweep and passes for a body that keeps its answer.
TEST_F(PipelineObject, itCallsAndRequestsBeforeItsFirstUpdateWithADeadline)
{
  // done_ and calls_ hold the dock, the plot with a deadline, and the request, in that order.
  child_.plotKeepsItsAnswer = true;
  piped_.whenRegistered = [this](Side& side, sen_object)
  {
    side.note("source", sen_host_source_take(side.host, bus, &source_));
    made_ = makeChild(side, "child-2", child_);
    side.note("publish", sen_source_add(source_, &made_, 1U));
    const auto berth = encode(uint32_t {4U});
    side.note("dock",
              sen_object_call(made_,
                              methodId(ship(), "dock"),
                              berth.data(),
                              berth.size(),
                              nullptr,
                              &recordDone,
                              &done_[0],
                              nullptr,
                              &calls_[0]));
    const sen_deadline deadline {static_cast<uint32_t>(sizeof(sen_deadline)), 0U, 50'000'000};
    const auto to = encode(std::string("north"));
    side.note(
      "plot",
      sen_object_call(
        made_, methodId(ship(), "plot"), to.data(), to.size(), &deadline, &recordDone, &done_[1], nullptr, &calls_[1]));
    const auto speed = encode(4.0);
    side.note("request",
              sen_object_request(made_,
                                 propertyId(ship(), "speed"),
                                 speed.data(),
                                 speed.size(),
                                 nullptr,
                                 &recordDone,
                                 &done_[2],
                                 nullptr,
                                 &calls_[2]));
  };
  ASSERT_NO_FATAL_FAILURE(start());
  ASSERT_EQ(piped_.statusOf("dock"), SEN_OK) << piped_.textOf("dock");
  ASSERT_EQ(piped_.statusOf("plot"), SEN_OK) << piped_.textOf("plot");
  ASSERT_EQ(piped_.statusOf("request"), SEN_OK) << piped_.textOf("request");

  const Done& docked = done_[0];
  const Done& expired = done_[1];
  const Done& requested = done_[2];
  ASSERT_TRUE(eventually([&docked] { return docked.count.load() == 1; })) << "the typed call never completed";
  EXPECT_EQ(docked.outcome.load(), SEN_CALL_OK) << docked.message;
  ASSERT_TRUE(eventually([&requested] { return requested.count.load() == 1; })) << "the request never completed";
  EXPECT_EQ(requested.outcome.load(), SEN_CALL_OK) << requested.message;
  ASSERT_TRUE(eventually([&expired] { return expired.count.load() == 1; }))
    << "the deadline given before the clock never passed";
  EXPECT_EQ(expired.outcome.load(), SEN_CALL_DEADLINE) << expired.message;

  stop();
  for (sen_call call: calls_)
  {
    EXPECT_EQ(sen_call_release(call), SEN_OK);
  }
  EXPECT_EQ(counts_.pending_calls, baseline_.pending_calls);
}

/// @test
/// Verifies it registers for a child's events and changes, which arrive on the pipeline's thread.
TEST_F(PipelineObject, itRegistersForEventsAndChanges)
{
  piped_.whenRegistered = [this](Side& side, sen_object)
  {
    side.note("source", sen_host_source_take(side.host, bus, &source_));
    made_ = makeChild(side, "child-3", child_);
    side.note("publish", sen_source_add(source_, &made_, 1U));
    side.note("on_changed",
              sen_object_on_changed(
                made_, propertyId(ship(), "speed"), &countDelivery, &changes_, nullptr, &registrations_[0]));
    side.note(
      "on_event",
      sen_object_on_event(made_, eventId(ship(), "sailed"), &countDelivery, &events_, nullptr, &registrations_[1]));
  };
  ASSERT_NO_FATAL_FAILURE(start());
  ASSERT_EQ(piped_.statusOf("on_changed"), SEN_OK) << piped_.textOf("on_changed");
  ASSERT_EQ(piped_.statusOf("on_event"), SEN_OK) << piped_.textOf("on_event");

  ASSERT_TRUE(eventually(
    [&]
    {
      std::ignore = onPiped(
        [&](Side&, sen_object)
        {
          const auto speed = encode(static_cast<double>(changes_.load() + 7));
          std::ignore = sen_owned_stage(made_, propertyId(ship(), "speed"), speed.data(), speed.size());
          const auto at = encode(sen::TimeStamp {});
          std::ignore = sen_owned_raise(made_, eventId(ship(), "sailed"), at.data(), at.size(), 0U);
        });
      return changes_.load() > 0 && events_.load() > 0;
    }))
    << "changes " << changes_.load() << ", events " << events_.load();

  stop();
  EXPECT_EQ(counts_.registrations, baseline_.registrations) << "the release ended both registrations";
  for (sen_registration registration: registrations_)
  {
    EXPECT_EQ(sen_registration_release(registration), SEN_OK) << "a detached handle, released from any thread";
  }
}

/// @test
/// Verifies the removal: its unregistered hook sees everything live, then a call still pending completes as
/// CallerStopped with the pipeline's text, a deferred answer it held fails its caller, and its released hook runs once
/// with the same user and nothing freed, every entry answering DETACHED there; the counts return to where they were.
TEST_F(PipelineObject, atItsRemovalItsUnregisteredSeesEverythingLiveThenItsHandlesEnd)
{
  // done_[0] and calls_[0] are the pipeline's object's call of a C++ ship's plot, which never answers.
  const Done& pending = done_[0];
  piped_.plotKeepsItsAnswer = true;
  piped_.whenRegistered = [this](Side& side, sen_object)
  {
    side.note("subscription",
              sen_host_subscription_take_new(side.host, nullptr, shipQuery, nullptr, nullptr, 0U, &subscription_));
  };
  piped_.whenUnregistered = [this](Side& side, sen_object)
  {
    size_t count = 0U;
    side.note("unregistered count", sen_subscription_count(subscription_, &count));
    side.note("unregistered pending", done_[0].count.load() == 0 ? SEN_OK : SEN_E_STATE);
  };
  piped_.whenReleased = [this](Side& side, sen_object)
  {
    sen_source source = nullptr;
    side.note("released source", sen_host_source_take(side.host, bus, &source));
    side.note("released pending", done_[0].count.load() == 1 ? SEN_OK : SEN_E_STATE);
  };
  ASSERT_NO_FATAL_FAILURE(start());
  ASSERT_EQ(piped_.statusOf("subscription"), SEN_OK) << piped_.textOf("subscription");

  // A C++ ship whose plot never answers, called from the pipeline's object; and the C++ consumer's call of the
  // pipeline's own plot, whose answer the object keeps.
  ASSERT_TRUE(onConsumer([this](sen::kernel::RunApi& api, CppConsumer&)
                         { EXPECT_TRUE(api.getSource(bus)->add(std::make_shared<CppShip>("cpp-2", keptPromises_))); }));
  sen_status called = SEN_E_INTERNAL;
  ASSERT_TRUE(eventually(
    [&]
    {
      std::ignore = onPiped(
        [&](Side&, sen_object)
        {
          sen_object target = nullptr;
          if (sen_subscription_object_borrow_by_name(subscription_, "cpp-2", &target) != SEN_OK)
          {
            return;
          }
          const auto to = encode(std::string("west"));
          called = sen_object_call(target,
                                   methodId(ship(), "plot"),
                                   to.data(),
                                   to.size(),
                                   nullptr,
                                   &recordDone,
                                   &done_[0],
                                   nullptr,
                                   &calls_[0]);
        });
      return called != SEN_E_INTERNAL;
    }))
    << "the pipeline's object never saw the C++ ship";
  ASSERT_EQ(called, SEN_OK) << sen_last_error();

  // The answer comes on callerQueue_, which only this body drains, so the callback's captures outlive it.
  std::atomic<int> callerAnswered {0};
  std::string callerText;
  ASSERT_TRUE(onConsumer(
    [&](sen::kernel::RunApi&, CppConsumer& consumer)
    {
      auto* object = consumer.shipNamed("piped");
      ASSERT_NE(object, nullptr);
      object->plot(
        "east",
        sen::MethodCallback<std::string>(&callerQueue_,
                                         [&](const sen::MethodCallInfo&, const sen::MethodResult<std::string>& result)
                                         {
                                           if (!result.isOk())
                                           {
                                             callerText = errorText(result);
                                           }
                                           ++callerAnswered;
                                         }));
    }));
  ASSERT_TRUE(eventually(
    [&]
    {
      bool kept = false;
      std::ignore = onPiped([&](Side& inside, sen_object) { kept = !inside.keptAnswers.empty(); });
      return kept;
    }))
    << "the pipeline's plot body never ran";

  stop();
  EXPECT_EQ(piped_.statusOf("unregistered count"), SEN_OK) << "the subscription is live in unregistered";
  EXPECT_EQ(piped_.statusOf("unregistered pending"), SEN_OK) << "the call is still pending in unregistered";
  EXPECT_EQ(pending.count.load(), 1);
  EXPECT_EQ(pending.outcome.load(), SEN_CALL_CALLER_STOPPED);
  EXPECT_EQ(pending.message, "the calling object left its pipeline");
  EXPECT_EQ(piped_.released.load(), 1);
  EXPECT_EQ(piped_.statusOf("released pending"), SEN_OK) << "the call completed before released";
  EXPECT_EQ(piped_.statusOf("released source"), SEN_E_DETACHED) << piped_.textOf("released source");
  EXPECT_EQ(piped_.freedAtReleased, 0) << "released runs with the binding's user, not yet freed";
  EXPECT_EQ(piped_.freed.load(), 1) << "its user_free ran once, after released";
  EXPECT_EQ(piped_.heldAtReleased, baseline_.held_answers) << "the answer it held was failed before released ran";

  ASSERT_TRUE(eventually(
    [&]
    {
      std::ignore = callerQueue_.executeAll();
      return callerAnswered.load() == 1;
    }))
    << "the C++ caller's answer never came";
  EXPECT_FALSE(callerText.empty()) << "the held answer failed its caller";

  EXPECT_EQ(sen_call_release(calls_[0]), SEN_OK);
  EXPECT_EQ(counts_.pending_calls, baseline_.pending_calls);
  EXPECT_EQ(counts_.subscriptions, baseline_.subscriptions);
  EXPECT_EQ(counts_.held_answers, baseline_.held_answers);
  EXPECT_EQ(counts_.registrations, baseline_.registrations);
}

/// @test
/// Verifies the check: off the pipeline's thread its host answers WRONG_THREAD, inside its hook the kernel's start is
/// refused as on a runner, a second registered is refused and runs no hook, and after the kernel's end the host
/// answers DETACHED until its release, which frees the object's handle.
TEST_F(PipelineObject, itsHostChecksThreadAndPhase)
{
  ASSERT_NO_FATAL_FAILURE(start());
  char text[64] = {};
  size_t needed = 0U;
  sen_source source = nullptr;
  EXPECT_EQ(sen_host_source_take(piped_.host, bus, &source), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_app_name(piped_.host, text, sizeof(text), &needed), SEN_E_WRONG_THREAD);

  sen_status startInside = SEN_E_INTERNAL;
  sen_status appName = SEN_E_INTERNAL;
  std::string name;
  ASSERT_TRUE(onPiped(
    [&](Side& inside, sen_object self)
    {
      startInside = sen_kernel_start(kernel_);
      char buffer[64] = {};
      size_t length = 0U;
      appName = sen_host_app_name(inside.host, buffer, sizeof(buffer), &length);
      name = buffer;  // length counts the terminator
      // Sen's registered hook again, as a pipeline that re-added the object would give it.
      sen::c::impl::toObjectRecord(self)->owned()->link->lifecycleWithApi(
        sen::c::Lifecycle::registered, nullptr, nullptr, sen::TimeStamp {});
    }));
  EXPECT_EQ(startInside, SEN_E_WRONG_THREAD) << "the pipeline's thread is a runner inside the object's hooks";
  EXPECT_EQ(appName, SEN_OK);
  EXPECT_EQ(name, "sen_pipeline_tests");
  EXPECT_EQ(piped_.registered.load(), 1) << "a second registered runs no hook";

  stop();
  EXPECT_EQ(sen_host_app_name(piped_.host, text, sizeof(text), &needed), SEN_E_DETACHED);
  EXPECT_EQ(counts_.detached_handles, baseline_.detached_handles + 1U) << "the object's handle, while its host is held";
  EXPECT_EQ(sen_host_release(piped_.host), SEN_OK);
  hostReleased_ = true;
  EXPECT_EQ(readCounts().detached_handles, baseline_.detached_handles)
    << "the host's release freed the object's handle";
}

/// @test
/// Verifies the order the C# runtime takes: the host released inside the released hook, before the kernel's end. The
/// C++ consumer reads the object's bus, so the object outlives the run, and the kernel's end frees its handle: nothing
/// of it is left after the join.
TEST_F(PipelineObject, itsHostReleasedInItsReleasedHookLeavesNoHandleAfterTheJoin)
{
  piped_.whenReleased = [](Side& side, sen_object) { side.note("host release", sen_host_release(side.host)); };
  ASSERT_NO_FATAL_FAILURE(start());
  stop();
  hostReleased_ = piped_.statusOf("host release") == SEN_OK;
  EXPECT_EQ(piped_.released.load(), 1);
  EXPECT_TRUE(hostReleased_) << piped_.textOf("host release");
  EXPECT_EQ(piped_.freed.load(), 1) << "its binding side ended after its released hook";
  EXPECT_EQ(counts_.detached_handles, baseline_.detached_handles) << "the kernel's end freed the object's handle";
}

/// @test
/// Verifies the user_free the end of the run reaches may use a host's any-thread entries: it runs with none of the
/// library's locks held. The run is still ending, so the stop is taken and changes nothing; the release answers OK.
TEST_F(PipelineObject, itsUserFreeAtTheRunsEndMayAskAStopAndReleaseItsHost)
{
  piped_.whenFreed = [](Side& side, sen_object)
  {
    side.note("host stop", sen_host_request_stop(side.host, 0));
    side.note("host release", sen_host_release(side.host));
  };
  ASSERT_NO_FATAL_FAILURE(start());
  stop();
  hostReleased_ = piped_.statusOf("host release") == SEN_OK;
  EXPECT_EQ(piped_.freed.load(), 1);
  EXPECT_EQ(piped_.statusOf("host stop"), SEN_OK) << piped_.textOf("host stop");
  EXPECT_TRUE(hostReleased_) << piped_.textOf("host release");
}

/// @test
/// Verifies the same order on a bus nobody reads: the object is destroyed before the run returns, and its destruction
/// frees the handle its released hook let go of.
TEST_F(PipelineObject, onABusNobodyReadsItsDestructionFreesTheHandleItsReleasedHookLetGo)
{
  piped_.whenReleased = [](Side& side, sen_object) { side.note("host release", sen_host_release(side.host)); };
  ASSERT_NO_FATAL_FAILURE(start("local.unread"));
  stop();
  hostReleased_ = piped_.statusOf("host release") == SEN_OK;
  EXPECT_EQ(piped_.released.load(), 1);
  EXPECT_TRUE(hostReleased_) << piped_.textOf("host release");
  EXPECT_EQ(piped_.freed.load(), 1) << "its binding side ended after its released hook";
  EXPECT_EQ(counts_.detached_handles, baseline_.detached_handles) << "its destruction freed the object's handle";
}

/// @test
/// Verifies the stop with a child published on a second session, and a subscription there, completes; the child's
/// Unregistered ran at the parent's release and ended a subscription the child took itself, which answered OK.
TEST_F(PipelineObject, theStopWithAChildOnASecondSessionCompletesAndTheChildEndsItsOwnSubscription)
{
  child_.whenRegistered = [this](Side& side, sen_object self)
  {
    sen_host host = nullptr;
    side.note("child host", sen_owned_host(self, &host));
    side.note("child subscription",
              sen_host_subscription_take_new(
                host, nullptr, "SELECT hosting.Ship FROM second.pipes", nullptr, nullptr, 0U, &childSubscription_));
  };
  child_.whenUnregistered = [this](Side&, sen_object) { childEnded_ = sen_subscription_release(childSubscription_); };
  piped_.whenRegistered = [this](Side& side, sen_object)
  {
    side.note("second source", sen_host_source_take(side.host, "second.pipes", &source_));
    side.note("parent subscription",
              sen_host_subscription_take_new(
                side.host, nullptr, "SELECT hosting.Ship FROM second.pipes", nullptr, nullptr, 0U, &subscription_));
    made_ = makeChild(side, "child-5", child_);
    side.note("publish", sen_source_add(source_, &made_, 1U));
  };
  ASSERT_NO_FATAL_FAILURE(start());
  ASSERT_EQ(piped_.statusOf("second source"), SEN_OK) << piped_.textOf("second source");
  ASSERT_EQ(piped_.statusOf("parent subscription"), SEN_OK) << piped_.textOf("parent subscription");
  ASSERT_EQ(piped_.statusOf("publish"), SEN_OK) << piped_.textOf("publish");
  ASSERT_TRUE(eventually([this] { return child_.registered.load() == 1; })) << "the child was never registered";
  EXPECT_EQ(child_.statusOf("child subscription"), SEN_OK) << child_.textOf("child subscription");

  size_t count = 0U;
  ASSERT_TRUE(eventually(
    [&]
    {
      std::ignore = onPiped([&](Side&, sen_object) { std::ignore = sen_subscription_count(subscription_, &count); });
      return count >= 1U;
    }))
    << "the parent never saw its child on the second session";

  const auto stopped = std::async(std::launch::async, [this] { stop(); });
  ASSERT_EQ(stopped.wait_for(patience), std::future_status::ready) << "the stop did not complete";
  EXPECT_EQ(child_.unregistered.load(), 1) << "the child's Unregistered ran at the parent's release";
  EXPECT_EQ(childEnded_, SEN_OK) << "the child ended its own subscription in its Unregistered";
  EXPECT_EQ(piped_.released.load(), 1);
  EXPECT_EQ(counts_.subscriptions, baseline_.subscriptions);
  EXPECT_EQ(counts_.owned_objects, baseline_.owned_objects);
}

/// @test
/// Verifies a child's Unregistered that fails at the parent's release ends the process, as a C++ object's throw does,
/// once its sibling's Unregistered has run: the children leave one at a time and the first failure is kept, not lost.
TEST_F(PipelineObject, aChildsFailingUnregisteredEndsTheProcessAfterItsSiblingsRan)
{
  GTEST_FLAG_SET(death_test_style, "threadsafe");  // the kernel runs threads; the child process starts afresh
  const auto runAndStop = [this]
  {
    child_.whenUnregistered = [](Side&, sen_object self)
    { std::ignore = sen_owned_fail_hook(self, "the thrower's unregistered failed"); };
    sibling_.whenUnregistered = [](Side&, sen_object)
    {
      std::fputs("the sibling's unregistered ran\n", stderr);
      std::fflush(stderr);
    };
    piped_.whenRegistered = [this](Side& side, sen_object)
    {
      std::ignore = sen_host_source_take(side.host, bus, &source_);
      std::array<sen_object, 2> children {makeChild(side, "thrower", child_), makeChild(side, "sibling", sibling_)};
      std::ignore = sen_source_add(source_, children.data(), children.size());
    };
    start();
    stop();
  };
  EXPECT_DEATH(runAndStop(), "the sibling's unregistered ran");
}

}  // namespace
}  // namespace sen::bindings::publishing
