// === owned_fixture.h =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The fixture the owned-object tests share: a C library component, the owner, builds, stages and publishes objects
// through the C surface, and a plain C++ component on the same bus reads, requests and calls them through Sen's typed
// API, which cannot tell them from C++ owners.

#ifndef SEN_BINDINGS_TEST_PUBLISHING_OWNED_FIXTURE_H
#define SEN_BINDINGS_TEST_PUBLISHING_OWNED_FIXTURE_H

#include "publishing_support.h"

// generated code
#include "netn/netn-base.xml.h"
#include "rpr/rpr-base_v2.0.xml.h"
#include "stl/airfield.stl.h"

// the C library
#include "sen/c/sen.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/result.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"

// google test
#include <gtest/gtest.h>

// std
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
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

inline constexpr const char* bus = "local.air";

/// The component's host, which the host entries take; nullptr for a null component, which they refuse as such.
[[nodiscard]] inline sen_host hostOf(sen_component component)
{
  sen_host host = nullptr;
  return sen_component_host(component, &host) == SEN_OK ? host : nullptr;
}

[[nodiscard]] inline std::vector<uint8_t> droneConstructor(const std::string& model)
{
  return encode(rpr::EntityTypeStruct {}, rpr::EntityIdentifierStruct {}, rpr::EntityTypeStruct {}, model);
}

/// A UUID is a bounded sequence of up to sixteen bytes, empty until filled; this one is sixteen, its byte at `at` set.
[[nodiscard]] inline netn::UuidArrayOfHLAbyte16 uuidWith(std::size_t at, uint8_t value)
{
  std::array<uint8_t, 16> bytes {};
  bytes.at(at) = value;
  return {bytes.begin(), bytes.end()};
}

[[nodiscard]] inline std::vector<uint8_t> netnConstructor(const std::string& callsign)
{
  return encode(
    rpr::EntityTypeStruct {}, rpr::EntityIdentifierStruct {}, rpr::EntityTypeStruct {}, uuidWith(0U, 7U), callsign);
}

//--------------------------------------------------------------------------------------------------------------
// The binding: what its hooks saw
//--------------------------------------------------------------------------------------------------------------

/// What an owned object's hooks saw and do; the bodies' record is its base. The hooks run on the owner's runner.
struct Binding: Bodies
{
  using Hook = std::function<void(sen_object)>;

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  std::atomic<int> registered {0};
  std::atomic<int> updates {0};
  std::atomic<int> unregistered {0};
  std::atomic<int> checks {0};
  std::atomic<int> freed {0};
  std::atomic<int> refusals {0};
  std::atomic<int32_t> refusalReason {SEN_REFUSAL_UNKNOWN};
  Hook whenRegistered;    ///< what the binding does inside registered(), if anything
  Hook whenUnregistered;  ///< and inside unregistered()
  Hook whenUpdated;       ///< and inside update()
  Hook whenPreDrained;    ///< and inside pre_drain(), for a table that sets it
  Hook whenPreCommitted;  ///< and inside pre_commit(), for a table that sets it
  Hook whenAccepting;     ///< and inside accepts()
  Hook whenRefused;       ///< and inside on_publication_refused()
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  void clearHooks()
  {
    whenRegistered = nullptr;
    whenUnregistered = nullptr;
    whenUpdated = nullptr;
    whenPreDrained = nullptr;
    whenPreCommitted = nullptr;
    whenAccepting = nullptr;
    whenRefused = nullptr;
  }
};

/// A table for one class with the binding's hooks and the shared bodies. Its accepts hook refuses a cruise speed above
/// the C++ owner's limit, airfield::DroneImpl::hookLimit, and any other property; pre_drain and pre_commit are set
/// only when asked, since Sen runs them every cycle.
[[nodiscard]] Table tableFor(const sen::ClassType& type, Binding& binding, bool withDrainAndCommit = false);

//--------------------------------------------------------------------------------------------------------------
// The owner, and the staller that holds its stop
//--------------------------------------------------------------------------------------------------------------

/// The C library's component the objects belong to: its cycle hook runs what the test posts.
struct Owner
{
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  TaskQueue<sen_component> tasks;
  std::promise<void> up;   ///< set at the first cycle, once runner is written
  bool cycled = false;     ///< read and written on the runner only
  std::thread::id runner;  ///< written once, before up
  sen_source source = nullptr;
  // NOLINTEND(misc-non-private-member-variables-in-classes)
};

/// The owner's component hooks: a cycle hook that runs the owner's tasks.
[[nodiscard]] sen_component_hooks ownerHooks(Owner& owner);

/// A component in a later group than the owner's, which the kernel stops first, held until the test opens it: the
/// owner keeps cycling meanwhile.
class Staller final: public sen::kernel::Component
{
public:
  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override
  {
    std::ignore = api.execLoop(sen::Duration {std::chrono::nanoseconds(cycleNs)});
    std::unique_lock lock(mutex_);
    opened_.wait(lock, [this] { return open_; });
    return sen::Ok();
  }

  void open()
  {
    {
      const std::scoped_lock lock(mutex_);
      open_ = true;
    }
    opened_.notify_all();
  }

private:
  std::mutex mutex_;
  std::condition_variable opened_;
  bool open_ = false;
};

/// What typed C++ calls were answered, under a key the test gives: the value or "ok", or the error's text.
class Answers
{
public:
  void set(const std::string& to, std::string text)
  {
    const std::scoped_lock lock(mutex_);
    texts_[to] = std::move(text);
  }

  [[nodiscard]] std::size_t size() const
  {
    const std::scoped_lock lock(mutex_);
    return texts_.size();
  }

  [[nodiscard]] std::string of(const std::string& to) const
  {
    const std::scoped_lock lock(mutex_);
    const auto found = texts_.find(to);
    return found == texts_.end() ? std::string("(no answer)") : found->second;
  }

private:
  mutable std::mutex mutex_;
  std::map<std::string, std::string> texts_;
};

//--------------------------------------------------------------------------------------------------------------
// The fixture
//--------------------------------------------------------------------------------------------------------------

class Publishing: public ::testing::Test
{
protected:
  /// Clears the bindings' hooks as the test body leaves, on every path: a hook captures the body's locals, which go
  /// before the tear-down's stop. Declared after the last local a hook captures, so it goes before them.
  class HooksCleared
  {
  public:
    explicit HooksCleared(Publishing& test): test_(&test) {}
    ~HooksCleared() { test_->clearHooks(); }
    HooksCleared(const HooksCleared&) = delete;
    HooksCleared(HooksCleared&&) = delete;
    HooksCleared& operator=(const HooksCleared&) = delete;
    HooksCleared& operator=(HooksCleared&&) = delete;

  private:
    Publishing* test_;
  };

  static void SetUpTestSuite() { linkTheGlue(); }

  void TearDown() override
  {
    stop();
    if (kernel_ != nullptr)
    {
      std::ignore = sen_kernel_release(kernel_);
      kernel_ = nullptr;
    }
    if (component_ != nullptr)
    {
      std::ignore = sen_component_release(component_);
      component_ = nullptr;
    }
  }

  /// A kernel with the C++ consumer in group 1 and the owner in group 2, and the owner's source on the bus. With the
  /// staller, a component in group 3 holds the stop until the test opens it.
  void start(bool withStaller = false)
  {
    sen_config config = nullptr;
    ASSERT_EQ(sen_config_take_from_yaml_string("kernel:\n  appName: sen_publishing_tests\n", &config), SEN_OK)
      << sen_last_error();
    addCppComponent(config, consumer_, "cpp-consumer", 1U);
    if (withStaller)
    {
      addCppComponent(config, staller_, "staller", 3U);
    }

    sen_component_desc desc {};
    desc.size = static_cast<uint32_t>(sizeof(sen_component_desc));
    desc.name = "owner";
    desc.group = 2U;
    desc.cycle_ns = cycleNs;
    const sen_component_hooks hooks = ownerHooks(owner_);
    ASSERT_EQ(sen_config_add_component(config, &desc, &hooks, &component_), SEN_OK) << sen_last_error();

    ASSERT_EQ(sen_kernel_take_new(config, &kernel_), SEN_OK) << sen_last_error();
    ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
    ASSERT_EQ(owner_.up.get_future().wait_for(patience), std::future_status::ready) << "the owner never cycled";
    for (Binding* binding: {&binding_, &netnBinding_, &shipBinding_})
    {
      binding->runner = owner_.runner;
    }
    callerQueue_.enable();
    baseline_ = readCounts();  // detached handles an earlier test left in this process count too
    ASSERT_TRUE(onOwner([this](sen_component component)
                        { ASSERT_EQ(sen_host_source_take(hostOf(component), bus, &owner_.source), SEN_OK); }));
  }

  /// Opens the staller, stops and joins the kernel and reads the counts after the join; the kernel is released at the
  /// tear-down.
  void stop()
  {
    staller_.open();
    if (kernel_ == nullptr || joined_)
    {
      return;
    }
    std::ignore = sen_kernel_request_stop(kernel_, 0);
    std::ignore = sen_kernel_join(kernel_, nullptr);
    joined_ = true;
    counts_ = readCounts();
  }

  /// The bindings' hooks, cleared on the owner's runner, which calls them, while it runs.
  void clearHooks()
  {
    const auto clear = [this]
    {
      binding_.clearHooks();
      netnBinding_.clearHooks();
      shipBinding_.clearHooks();
    };
    if (kernel_ == nullptr || joined_)
    {
      clear();
      return;
    }
    std::ignore = onOwner([&clear](sen_component) { clear(); });
  }

  /// Runs the task on the owner's runner, in its cycle hook.
  [[nodiscard]] bool onOwner(TaskQueue<sen_component>::Task task)
  {
    if (kernel_ == nullptr || joined_)
    {
      ADD_FAILURE() << "a task for an owner that is not running";
      return false;
    }
    return owner_.tasks.post(std::move(task), "the owner");
  }

  [[nodiscard]] bool onConsumer(CppConsumer::Task task) { return consumer_.post(std::move(task)); }

  /// Builds an object on the owner's runner from its constructor's bytes; the status and the message are kept.
  [[nodiscard]] sen_object makeOwned(const sen::ClassType& type,
                                     const std::string& name,
                                     const std::vector<uint8_t>& ctor,
                                     const sen_impl_table& table)
  {
    sen_object made = nullptr;
    status_ = SEN_E_INTERNAL;
    std::ignore = onOwner(
      [&](sen_component component)
      {
        status_ = sen_host_owned_take_new(
          hostOf(component), type.getId().get(), name.c_str(), ctor.data(), ctor.size(), &table, &made);
        message_ = sen_last_error();
      });
    return made;
  }

  /// Builds a Drone with the binding's table.
  [[nodiscard]] sen_object makeDrone(const std::string& name, const std::string& model = "visible")
  {
    return makeOwned(drone(), name, droneConstructor(model), droneTable_.table);
  }

  [[nodiscard]] sen_status stageOnOwner(sen_object object, uint32_t property, const std::vector<uint8_t>& value)
  {
    sen_status status = SEN_E_INTERNAL;
    std::ignore = onOwner(
      [&](sen_component)
      {
        status = sen_owned_stage(object, property, value.data(), value.size());
        message_ = sen_last_error();
      });
    return status;
  }

  [[nodiscard]] sen_status publish(std::vector<sen_object> objects, sen_source on = nullptr)
  {
    sen_status status = SEN_E_INTERNAL;
    std::ignore = onOwner(
      [&](sen_component)
      {
        status = sen_source_add(on != nullptr ? on : owner_.source, objects.data(), objects.size());
        message_ = sen_last_error();
      });
    return status;
  }

  [[nodiscard]] std::optional<double> stagedSpeed(sen_object object)
  {
    std::optional<double> result;
    std::ignore = onOwner(
      [&](sen_component)
      {
        uint8_t out[16] = {};
        size_t needed = 0U;
        if (sen_owned_staged(object, propertyId(drone(), "cruiseSpeed"), out, sizeof(out), &needed) == SEN_OK)
        {
          result = decode<double>(out, needed);
        }
      });
    return result;
  }

  /// A second handle on the owner's bus, over the same Sen source.
  [[nodiscard]] sen_source sameBusAgain()
  {
    sen_source other = nullptr;
    std::ignore =
      onOwner([&](sen_component component)
              { EXPECT_EQ(sen_host_source_take(hostOf(component), bus, &other), SEN_OK) << sen_last_error(); });
    return other;
  }

  /// The name on the owner's bus, taken by a C++ object of another component: the C library cannot see it, and Sen
  /// refuses an owned object of that name after registering its batch.
  void takenByCpp(const std::string& name)
  {
    ASSERT_TRUE(onConsumer([&](sen::kernel::RunApi& api, CppConsumer&)
                           { EXPECT_TRUE(api.getSource(bus)->add(std::make_shared<CppShip>(name, keptPromises_))); }));
  }

  /// A Ship named s-1 the binding builds with the ship binding's bodies, published, once the C++ consumer sees it.
  [[nodiscard]] sen_object publishedShip()
  {
    Table table = tableFor(ship(), shipBinding_);
    table.table.accepts = nullptr;
    sen_object owned = makeOwned(ship(), "s-1", encode(std::string("steel")), table.table);
    if (status_ != SEN_OK || publish({owned}) != SEN_OK)
    {
      return nullptr;
    }
    return eventually([this] { return consumer_.seesShip("s-1"); }) ? owned : nullptr;
  }

  /// Calls plot on the consumer's ship, typed, from its runner, with the answer polled on the test's own queue: the
  /// test reads it when it drains, not when a lower group's runner happens to cycle before its own stop.
  [[nodiscard]] bool plotFromConsumer(const std::string& to)
  {
    return onConsumer(
      [this, to](sen::kernel::RunApi&, CppConsumer& consumer)
      {
        auto* object = consumer.firstShip();
        ASSERT_NE(object, nullptr);
        object->plot(to,
                     sen::MethodCallback<std::string>(
                       &callerQueue_,
                       [this, to](const sen::MethodCallInfo&, const sen::MethodResult<std::string>& result)
                       { answers_.set(to, result.isOk() ? result.getValue() : "failed: " + errorText(result)); }));
      });
  }

  /// A typed call's callback that keeps "ok", or the error's text, under the key in answers_.
  [[nodiscard]] auto keepOutcome(std::string key)
  {
    return [this, key = std::move(key)](const sen::MethodCallInfo&, const auto& result)
    { answers_.set(key, result.isOk() ? std::string("ok") : errorText(result)); };
  }

  /// Drains the caller's queue, as its runner would each cycle, until that many calls have been answered.
  [[nodiscard]] bool answered(std::size_t count)
  {
    return eventually(
      [this, count]
      {
        std::ignore = callerQueue_.executeAll();
        return answers_.size() >= count;
      });
  }

  /// The answers plot's body kept, read on the owner's runner.
  [[nodiscard]] std::vector<std::pair<sen_object, sen_deferred>> keptAnswers()
  {
    std::vector<std::pair<sen_object, sen_deferred>> kept;
    std::ignore = onOwner([&](sen_component) { kept = shipBinding_.keptAnswers; });
    return kept;
  }

  /// The C++ consumer's first drone, read on its runner; nothing while it sees none.
  template <typename T>
  [[nodiscard]] std::optional<T> readDrone(std::function<T(airfield::DroneInterface&)> read)
  {
    std::optional<T> result;
    std::ignore = onConsumer(
      [&](sen::kernel::RunApi&, CppConsumer& consumer)
      {
        if (auto* object = consumer.firstDrone(); object != nullptr)
        {
          result = read(*object);
        }
      });
    return result;
  }

  /// Whether the C++ consumer sees a drone yet.
  [[nodiscard]] bool consumerSeesADrone()
  {
    return readDrone<bool>([](airfield::DroneInterface&) { return true; }).has_value();
  }

protected:
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  std::vector<std::promise<std::string>> keptPromises_;  // the C++ ship's unanswered plots, freed after the kernel
  sen::impl::WorkQueue callerQueue_ {0U, false};  // a typed caller's queue, drained by the test, after the kernel
  Answers answers_;  // what typed C++ calls were answered, kept here since their callbacks run on other runners
  std::atomic<int> deliveries_ {0};       // what a registration delivered, counted by countDelivery
  std::atomic<int> otherDeliveries_ {0};  // and a second one
  CppConsumer consumer_ {bus};
  Staller staller_;
  Owner owner_;
  Binding binding_;      // the drones'; its hooks reach it until the stop's release, as the others'
  Binding netnBinding_;  // the NETN aircraft's
  Binding shipBinding_;  // the hosted classes'
  Table droneTable_ = tableFor(drone(), binding_);
  sen_component component_ = nullptr;
  sen_kernel kernel_ = nullptr;
  bool joined_ = false;
  sen_counts counts_ {};
  sen_counts baseline_ {};
  sen_status status_ = SEN_E_INTERNAL;
  std::string message_;
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

}  // namespace sen::bindings::publishing

#endif  // SEN_BINDINGS_TEST_PUBLISHING_OWNED_FIXTURE_H
