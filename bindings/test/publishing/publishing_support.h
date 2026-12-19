// === publishing_support.h ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// What the publishing tests share, with the test in the binding's place: the glue's link entries, bytes as a binding
// writes and reads them, the method bodies it gives its objects, the queue the test hands a runner its tasks through,
// and the plain C++ component that reads, requests and calls on the bus as any Sen user does.

#ifndef SEN_BINDINGS_TEST_PUBLISHING_SUPPORT_H
#define SEN_BINDINGS_TEST_PUBLISHING_SUPPORT_H

// generated code
#include "netn/netn-physical.xml.h"
#include "stl/airfield.stl.h"
#include "stl/hosting.stl.h"

// the C library
#include "sen/c/sen.h"

// sen
#include "sen/core/base/numbers.h"
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/type_traits.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"

// google test
#include <gtest/gtest.h>

// std
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

// The glue's exports, as a binding finds them in the libraries.
extern "C"
{
// NOLINTBEGIN(readability-identifier-naming): the generated glue's C entries, by their exported names
uint64_t sen_airfield_contract_token(void);
sen_status sen_airfield_link(uint64_t expected_token);
sen_status sen_airfield_class_hash(uint32_t class_id, uint32_t* out);
uint64_t sen_airfield_fom_contract_token(void);
sen_status sen_airfield_fom_link(uint64_t expected_token);
uint64_t sen_hosting_contract_token(void);
sen_status sen_hosting_link(uint64_t expected_token);
// NOLINTEND(readability-identifier-naming)
}

namespace sen::bindings::publishing
{

/// How long a test waits for anything a runner does; longer on a sanitizer build.
constexpr auto patience = std::chrono::seconds(10) * SEN_TEST_SLOWDOWN;

/// The period of every component the tests add.
constexpr int64_t cycleNs = 5'000'000;

/// Links the three packages' glue, as a binding does once before its first kernel.
void linkTheGlue();

/// Whether the condition holds within patience, polled every two milliseconds.
[[nodiscard]] bool eventually(const std::function<bool()>& holds);

/// The C library's counts of what it holds, process-wide.
[[nodiscard]] sen_counts readCounts();

/// Adds a C++ component to the kernel configuration, in the group given, as the C library cannot.
void addCppComponent(sen_config config, sen::kernel::Component& component, const char* name, uint32_t group);

//--------------------------------------------------------------------------------------------------------------
// Bytes, as a binding writes and reads them
//--------------------------------------------------------------------------------------------------------------

template <typename... T>
[[nodiscard]] std::vector<uint8_t> encode(const T&... values)
{
  std::vector<uint8_t> bytes;
  sen::ResizableBufferWriter writer(bytes);
  sen::OutputStream out(writer);
  (sen::SerializationTraits<T>::write(out, values), ...);
  return bytes;
}

template <typename T>
[[nodiscard]] T decode(const uint8_t* bytes, size_t len)
{
  sen::InputStream in(sen::Span<const uint8_t>(bytes, len));
  T value {};
  sen::SerializationTraits<T>::read(in, value);
  return value;
}

/// The text of a failed call's error.
template <typename T>
[[nodiscard]] std::string errorText(const sen::MethodResult<T>& result)
{
  std::string text;
  try
  {
    std::rethrow_exception(result.getError());
  }
  catch (const std::exception& err)
  {
    text = err.what();
  }
  catch (...)
  {
    text = "an exception of an unknown type";
  }
  return text;
}

//--------------------------------------------------------------------------------------------------------------
// The classes and their members, by the ids the C library takes
//--------------------------------------------------------------------------------------------------------------

[[nodiscard]] const sen::ClassType& drone();
[[nodiscard]] const sen::ClassType& netnAircraft();
[[nodiscard]] const sen::ClassType& ship();
[[nodiscard]] const sen::ClassType& buoy();
[[nodiscard]] const sen::ClassType& loudSiren();
[[nodiscard]] const sen::ClassType& tunedDial();

/// A member's id, or 0 for a name the class does not have.
[[nodiscard]] uint32_t propertyId(const sen::ClassType& type, const char* name);
[[nodiscard]] uint32_t methodId(const sen::ClassType& type, const char* name);
[[nodiscard]] uint32_t eventId(const sen::ClassType& type, const char* name);

//--------------------------------------------------------------------------------------------------------------
// The binding's method bodies
//--------------------------------------------------------------------------------------------------------------

/// What the method bodies read and record. The records of the tests' hooks derive from it, and a table's user points
/// at it. Every body runs on the owner's runner.
struct Bodies
{
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  std::thread::id runner;  ///< written before the object exists
  std::atomic<bool> offRunner {false};
  std::atomic<int> steered {0};
  std::atomic<int> plotted {0};
  std::atomic<int> fired {0};  ///< LoudSiren's own fire(), which a raise of Siren's event must not reach
  std::atomic<int> tuned {0};  ///< TunedDial's own setNextReading(), which a stage of reading must not reach
  std::atomic<bool> plotKeepsItsAnswer {false};
  std::atomic<bool> plotFailsAtOnce {false};
  std::vector<std::pair<sen_object, sen_deferred>> keptAnswers;  ///< the answers plot kept, read on the runner
  std::atomic<bool> dockLeavesAByte {false};
  sen_sink keptSink = nullptr;                         ///< a sink steer kept past its return, which nothing may write
  std::atomic<sen_status> keptWrite {SEN_E_INTERNAL};  ///< a later steer's write through that kept sink
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  /// Notes a hook or a body that ran off the runner.
  void onHookThread() noexcept;
};

/// The record a table was made for, from the user its hooks and bodies get.
template <typename Record>
[[nodiscard]] Record& recordOf(void* user) noexcept
{
  return static_cast<Record&>(*static_cast<Bodies*>(user));
}

/// A table and the bodies its methods point at.
struct Table
{
  sen_impl_table table {};
  std::vector<sen_method_fn> bodies;
};

/// A table whose user is the record, with a body for each method in the C library's slot order: the class's methods,
/// parents' first, local ones left out. describe answers its prefix, takeOff fails, dock answers true, steer returns
/// nothing, fire and setNextReading count their calls, and plot is deferred: it answers "route <to>" in its body,
/// keeps its answer, or fails at once, as the record says. The caller sets the hooks.
[[nodiscard]] Table tableWithBodies(const sen::ClassType& type, Bodies& record);

extern "C"
{
/// A registration's callback, for an event or a change: counts the deliveries in the std::atomic<int> at its user.
void countDelivery(void* user, sen_object obj, const uint8_t* bytes, size_t len, sen_timestamp_ns at);
}

//--------------------------------------------------------------------------------------------------------------
// The test's tasks, run by a runner
//--------------------------------------------------------------------------------------------------------------

/// Tasks the test hands a runner, which runs them in order inside its cycle. A task holds the caller's locals by
/// reference, so post returns only once the task has run, or has been taken back before the runner reached it.
template <typename... Args>
class TaskQueue
{
public:
  using Task = std::function<void(Args...)>;

  /// Runs the task on the runner the text names. False, with the test failed, when the runner did not take it within
  /// patience, or took it and ran past it.
  [[nodiscard]] bool post(Task task, const char* runner)
  {
    std::future<void> done;
    uint64_t id = 0U;
    {
      const std::scoped_lock lock(mutex_);
      id = ++lastId_;
      queue_.push_back(Item {id, std::move(task), std::promise<void> {}});
      done = queue_.back().done.get_future();
    }
    if (done.wait_for(patience) == std::future_status::ready)
    {
      return true;
    }
    if (takeBack(id))
    {
      ADD_FAILURE() << runner << " did not take a task within " << patience.count() << " s";
      return false;
    }
    done.wait();
    ADD_FAILURE() << runner << " took a task and ran it past " << patience.count() << " s";
    return false;
  }

  /// Runs what was posted so far; on the runner, in its cycle.
  void runAll(Args... args)
  {
    std::deque<Item> items;
    {
      const std::scoped_lock lock(mutex_);
      items.swap(queue_);
    }
    for (auto& item: items)
    {
      item.task(args...);
      item.done.set_value();
    }
  }

private:
  struct Item
  {
    uint64_t id = 0U;
    Task task;
    std::promise<void> done;
  };

  [[nodiscard]] bool takeBack(uint64_t id)
  {
    const std::scoped_lock lock(mutex_);
    const auto found = std::find_if(queue_.begin(), queue_.end(), [id](const Item& item) { return item.id == id; });
    if (found == queue_.end())
    {
      return false;
    }
    queue_.erase(found);
    return true;
  }

  std::mutex mutex_;
  std::deque<Item> queue_;
  uint64_t lastId_ = 0U;
};

//--------------------------------------------------------------------------------------------------------------
// The C++ side
//--------------------------------------------------------------------------------------------------------------

/// A plain C++ component that subscribes to drones, NETN aircraft and ships on its bus and runs what the test posts to
/// it, so it reads, requests and calls as any Sen user does.
class CppConsumer final: public sen::kernel::Component
{
public:
  using Task = TaskQueue<sen::kernel::RunApi&, CppConsumer&>::Task;

  explicit CppConsumer(std::string bus): bus_(std::move(bus)) {}

  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override;

  /// Runs the task on the consumer's runner, as TaskQueue::post does.
  [[nodiscard]] bool post(Task task) { return tasks_.post(std::move(task), "the C++ consumer"); }

  /// What it sees, on its runner: the first object of a class, or one by name; nullptr for none.
  [[nodiscard]] airfield::DroneInterface* firstDrone() const;
  [[nodiscard]] airfield::DroneInterface* droneNamed(const std::string& name) const;
  [[nodiscard]] netn::NETNAircraftInterface* firstAircraft() const;
  [[nodiscard]] hosting::ShipInterface* firstShip() const;
  [[nodiscard]] hosting::ShipInterface* shipNamed(const std::string& name) const;

  /// Whether it sees a drone or a ship of that name, read on its runner.
  [[nodiscard]] bool seesDrone(const std::string& name);
  [[nodiscard]] bool seesShip(const std::string& name);

private:
  std::string bus_;
  std::shared_ptr<sen::Subscription<airfield::DroneInterface>> drones_;
  std::shared_ptr<sen::Subscription<netn::NETNAircraftInterface>> aircraft_;
  std::shared_ptr<sen::Subscription<hosting::ShipInterface>> ships_;
  TaskQueue<sen::kernel::RunApi&, CppConsumer&> tasks_;
};

/// A C++ ship whose deferred plot keeps its promise and never answers: a call to it stays pending until the caller
/// stops, since Sen polls the answer on the caller's own queue. The promises live in the test, past every stop.
class CppShip final: public hosting::ShipBase<>
{
public:
  CppShip(std::string name, std::vector<std::promise<std::string>>& kept)
    : hosting::ShipBase<>(std::move(name), "steel"), kept_(&kept)
  {
  }
  ~CppShip() override = default;
  CppShip(const CppShip&) = delete;
  CppShip(CppShip&&) = delete;
  CppShip& operator=(const CppShip&) = delete;
  CppShip& operator=(CppShip&&) = delete;

  u32 secret() override { return 0U; }

protected:
  bool dockImpl(u32 berth) override
  {
    std::ignore = berth;
    return true;
  }
  void steerImpl(f64 course) override { std::ignore = course; }
  void plotImpl(const std::string& to, std::promise<std::string>&& promise) override
  {
    std::ignore = to;
    kept_->push_back(std::move(promise));
  }

private:
  std::vector<std::promise<std::string>>* kept_;
};

}  // namespace sen::bindings::publishing

#endif  // SEN_BINDINGS_TEST_PUBLISHING_SUPPORT_H
