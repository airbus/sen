// === kernel_fixture.h ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The fixture the calls, registrations, counts, threads and store suites share: one kernel, a publisher on the bus that
// runs what a test posts to it, and the C library's consumer whose cycle hook runs what a test posts to that.

#ifndef SEN_C_TEST_KERNEL_FIXTURE_H
#define SEN_C_TEST_KERNEL_FIXTURE_H

#include "sen/c/sen.h"

// test support
#include "test_support.h"

// implementation
#include "handles.h"

// generated
#include "stl/sen_c_model.stl.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/obj/native_object.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace sen_c_fixture
{

inline const char* const callerQuery = "SELECT sen_c_model.Caller FROM local.test";

//--------------------------------------------------------------------------------------------------------------
// The hosted class the calls tests publish
//--------------------------------------------------------------------------------------------------------------

/// What a Caller's hold body waits for: the test opening it, or the consumer's run_ended hook at the stop. A call is
/// then pending for as long as a test needs, and never answered before the stop's release completes it. A body left
/// waiting gives up after the patience, so a test that fails early cannot hang the kernel's stop.
class HoldLatch
{
public:
  void open()
  {
    {
      const std::scoped_lock lock(mutex_);
      open_ = true;
    }
    opened_.notify_all();
  }

  void wait()
  {
    std::unique_lock lock(mutex_);
    std::ignore = opened_.wait_for(lock, patience, [this] { return open_; });
  }

private:
  std::mutex mutex_;
  std::condition_variable opened_;
  bool open_ = false;
};

class CallerImpl final: public sen_c_model::CallerBase
{
public:
  SEN_NOCOPY_NOMOVE(CallerImpl)

public:
  CallerImpl(const std::string& name, HoldLatch& latch): CallerBase(name), latch_(latch) {}
  ~CallerImpl() override = default;

protected:  // CallerBase
  u32 pingImpl(u32 n) override { return n + 1U; }
  u32 holdImpl(u32 n) override
  {
    latch_.wait();
    return n;
  }
  void failImpl() override { throw std::runtime_error("the body failed on purpose"); }

public:  // a local method is the interface's own pure virtual: no callback, no Impl, the implementer defines it
  void hidden() override {}

private:
  HoldLatch& latch_;
};

//--------------------------------------------------------------------------------------------------------------
// The model's glue, as the suites hand it over
//--------------------------------------------------------------------------------------------------------------

[[nodiscard]] inline Glue modelGlue(const char* packageName)
{
  Glue glue;
  glue.name = packageName;
  glue.classes.push_back(classEntryFor(*sen_c_model::PlainBase::meta(), "sen_c_model.Plain"));
  glue.classes.push_back(classEntryFor(*sen_c_model::OtherBase::meta(), "sen_c_model.Other"));
  glue.classes.push_back(classEntryFor(*sen_c_model::ChildBase<>::meta(), "sen_c_model.Child"));
  glue.classes.push_back(classEntryFor(*sen_c_model::CallerBase::meta(), "sen_c_model.Caller"));
  glue.types.emplace_back(sen_c_model::PlainBase::meta(), &makePlain);
  glue.types.emplace_back(sen_c_model::OtherBase::meta(), nullptr);
  glue.types.emplace_back(sen_c_model::ChildBase<>::meta(), nullptr);
  glue.types.emplace_back(sen_c_model::CallerBase::meta(), nullptr);
  return glue;
}

//--------------------------------------------------------------------------------------------------------------
// A publisher: a plain Sen component that runs, on its own runner, what the test posts to it
//--------------------------------------------------------------------------------------------------------------

class Publisher final: public sen::kernel::Component
{
public:
  using Task = std::function<void(sen::kernel::RunApi&)>;

  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override
  {
    std::ignore = api.execLoop(sen::Duration {5 * oneMillisecond}, [this, &api] { runPosted(api); });
    source_.reset();  // on the runner, before the kernel tears its participants down
    return sen::Ok();
  }

  /// The publisher's own participant on the bus, held for the run: a runner keeps only a weak reference
  /// to what getSource returns, so a source taken as a temporary leaves the bus before its first commit.
  [[nodiscard]] const std::shared_ptr<sen::ObjectSource>& source(sen::kernel::RunApi& api)
  {
    if (source_ == nullptr)
    {
      source_ = api.getSource(bus);
    }
    return source_;
  }

  [[nodiscard]] std::future<void> post(Task task)
  {
    std::promise<void> done;
    std::future<void> future = done.get_future();
    const std::scoped_lock lock(mutex_);
    queue_.emplace_back(std::move(task), std::move(done));
    return future;
  }

private:
  void runPosted(sen::kernel::RunApi& api)
  {
    std::deque<std::pair<Task, std::promise<void>>> items;
    {
      const std::scoped_lock lock(mutex_);
      items.swap(queue_);
    }
    for (auto& [task, done]: items)
    {
      task(api);
      done.set_value();
    }
  }

  std::mutex mutex_;
  std::deque<std::pair<Task, std::promise<void>>> queue_;
  std::shared_ptr<sen::ObjectSource> source_;
};

//--------------------------------------------------------------------------------------------------------------
// The consumer's side: the C library component's cycle hook runs what the test posts, after the cycle step
//--------------------------------------------------------------------------------------------------------------

struct Consumer
{
  using Task = std::function<void(sen_component)>;

  // Written by the first cycle alone, before up is set, so a test reads them once it has waited on up.
  sen_component handle = nullptr;
  std::thread::id runner;

  std::mutex mutex;
  std::deque<std::pair<Task, std::promise<void>>> queue;
  Task eachCycle;
  Task atRunEnd;  ///< run by the run-ended hook, which follows the first release
  std::promise<void> up;
  std::atomic<bool> upSet {false};
  HoldLatch holdLatch;  ///< opened by the run-ended hook too, once the release has completed every pending call
};

extern "C"
{

static sen_status onFixtureCycle(void* user, sen_component component)
{
  auto* consumer = static_cast<Consumer*>(user);
  if (!consumer->upSet.load())
  {
    consumer->handle = component;
    consumer->runner = std::this_thread::get_id();
  }

  std::deque<std::pair<Consumer::Task, std::promise<void>>> items;
  Consumer::Task each;
  {
    const std::scoped_lock lock(consumer->mutex);
    items.swap(consumer->queue);
    each = consumer->eachCycle;
  }
  if (each)
  {
    each(component);
  }
  for (auto& [task, done]: items)
  {
    task(component);
    done.set_value();
  }
  if (!consumer->upSet.exchange(true))
  {
    consumer->up.set_value();
  }
  return SEN_OK;
}

static sen_status onFixtureRunEnded(void* user, sen_component component)
{
  auto* consumer = static_cast<Consumer*>(user);
  consumer->holdLatch.open();
  Consumer::Task task;
  {
    const std::scoped_lock lock(consumer->mutex);
    task = consumer->atRunEnd;
  }
  if (task)
  {
    task(component);
  }
  return SEN_OK;
}

}  // extern "C"

//--------------------------------------------------------------------------------------------------------------
// The fixture: one kernel, a publisher on the bus and the C library's consumer subscribed to it
//--------------------------------------------------------------------------------------------------------------

class KernelFixture: public ::testing::Test
{
protected:
  void TearDown() override
  {
    stopKernel();
    if (config_ != nullptr)
    {
      std::ignore = sen_config_release(config_);
      config_ = nullptr;
    }
    for (sen_component component: components_)
    {
      std::ignore = sen_component_release(component);
    }
    components_.clear();
  }

  void stopKernel()
  {
    if (kernel_ != nullptr)
    {
      std::ignore = sen_kernel_request_stop(kernel_, 0);
      std::ignore = sen_kernel_join(kernel_, nullptr);
      if (sen_kernel_release(kernel_) != SEN_OK)
      {
        ADD_FAILURE() << "the kernel could not be released and is leaked: " << sen_last_error();
      }
      kernel_ = nullptr;
    }
  }

  /// Links the model, hosts the publisher and the C library's consumer, starts the kernel, waits for the
  /// consumer's first cycle. The kernel then runs until the test stops it.
  void start(const char* packageName)
  {
    glue_ = modelGlue(packageName);
    const sen::c::GluePackage package = glue_.describe();
    ASSERT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();

    ASSERT_EQ(sen_config_take_from_yaml_string("kernel:\n  appName: sen_c_tests\n", &config_), SEN_OK)
      << sen_last_error();
    addCppComponent(config_, publisher_, "publisher", 1U);

    sen_component_desc desc {};
    desc.size = static_cast<uint32_t>(sizeof(sen_component_desc));
    desc.name = "consumer";
    desc.group = 2U;
    desc.cycle_ns = 5 * oneMillisecond;
    sen_component_hooks hooks {};
    hooks.size = static_cast<uint32_t>(sizeof(sen_component_hooks));
    hooks.user = &consumer_;
    hooks.cycle = &onFixtureCycle;
    hooks.run_ended = &onFixtureRunEnded;
    sen_component component = nullptr;
    ASSERT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_OK) << sen_last_error();
    components_.push_back(component);

    ASSERT_EQ(sen_kernel_take_new(config_, &kernel_), SEN_OK) << sen_last_error();
    config_ = nullptr;
    ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
    ASSERT_EQ(consumer_.up.get_future().wait_for(patience), std::future_status::ready) << "the consumer never cycled";
  }

  /// One published Caller, subscribed and present, borrowed on the runner into obj_.
  void oneCaller(const char* packageName)
  {
    start(packageName);
    subscribeToCallers();
    publishCaller("c1");
    ASSERT_TRUE(waitForCount(1U));
    obj_ = borrowOnRunner("c1");
    ASSERT_NE(obj_, nullptr) << sen_last_error();
  }

  /// Runs a task on the consumer's runner inside its cycle hook and waits for it.
  [[nodiscard]] bool onConsumer(Consumer::Task task)
  {
    std::promise<void> done;
    std::future<void> future = done.get_future();
    {
      const std::scoped_lock lock(consumer_.mutex);
      consumer_.queue.emplace_back(std::move(task), std::move(done));
    }
    return finished(future);
  }

  [[nodiscard]] bool onPublisher(Publisher::Task task)
  {
    std::future<void> future = publisher_.post(std::move(task));
    return finished(future);
  }

  /// Whether the task finished within the patience. Late, it is still waited for: it holds the caller's locals.
  [[nodiscard]] static bool finished(std::future<void>& future)
  {
    if (future.wait_for(patience) == std::future_status::ready)
    {
      return true;
    }
    future.wait();
    return false;
  }

  /// Removes the per-cycle task when it goes. Declared after the locals the task captures, it goes before them.
  class Watch
  {
  public:
    explicit Watch(KernelFixture& fixture): fixture_(fixture) {}
    Watch(const Watch&) = delete;
    Watch(Watch&&) = delete;
    Watch& operator=(const Watch&) = delete;
    Watch& operator=(Watch&&) = delete;
    ~Watch() { fixture_.unwatch(); }

  private:
    KernelFixture& fixture_;
  };

  [[nodiscard]] Watch watchEachCycle(Consumer::Task task)
  {
    setEachCycle(std::move(task));
    return Watch(*this);
  }

  void unwatch() { setEachCycle(nullptr); }

  void setEachCycle(Consumer::Task task)
  {
    {
      const std::scoped_lock lock(consumer_.mutex);
      consumer_.eachCycle = std::move(task);
    }
    // The hook may be inside the previous watcher right now; one empty task completes only after it returned.
    if (kernel_ != nullptr)
    {
      std::ignore = onConsumer([](sen_component) {});
    }
  }

  /// Subscribes on the consumer's runner, taking the bus's source first if none is held; the status, the message and
  /// the handle are kept for the test to check.
  void subscribe(const char* query, const char* className, std::vector<uint32_t> ids = {})
  {
    ASSERT_TRUE(onConsumer(
      [this, query, className, ids](sen_component component)
      {
        if (source_ == nullptr)
        {
          sourceStatus_ = sen_host_source_take(hostOf(component), bus, &source_);
        }
        subscribeStatus_ =
          sen_host_subscription_take_new(hostOf(component), source_, query, className, ids.data(), ids.size(), &sub_);
        subscribeMessage_ = sen_last_error();
      }));
  }

  void subscribeToCallers()
  {
    subscribe(callerQuery, "sen_c_model.Caller");
    ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;
  }

  void publishCaller(const std::string& name)
  {
    ASSERT_TRUE(onPublisher(
      [this, name](sen::kernel::RunApi& api)
      {
        auto object = std::make_shared<CallerImpl>(name, consumer_.holdLatch);
        published_[name] = object;
        ids_[name] = object->getId().get();
        EXPECT_TRUE(publisher_.source(api)->add(object)) << "could not publish " << name;
      }));
  }

  void unpublish(const std::string& name)
  {
    ASSERT_TRUE(onPublisher(
      [this, name](sen::kernel::RunApi& api)
      {
        publisher_.source(api)->remove(published_.at(name));
        published_.erase(name);
      }));
  }

  /// A published Caller, on the publisher's runner.
  [[nodiscard]] CallerImpl& caller(const std::string& name)
  {
    return static_cast<CallerImpl&>(*published_.at(name));  // NOLINT(cppcoreguidelines-pro-type-static-cast-downcast)
  }

  /// Sets the published object's count, the property the C library's change registrations watch.
  void setCount(const std::string& name, uint32_t value)
  {
    ASSERT_TRUE(onPublisher([this, name, value](sen::kernel::RunApi&) { caller(name).setNextCount(value); }));
  }

  void raisePinged(const std::string& name, uint32_t value)
  {
    ASSERT_TRUE(onPublisher([this, name, value](sen::kernel::RunApi&) { caller(name).pinged(value); }));
  }

  /// Lets every hold body answer, those waiting and those to come.
  void letHeldCallsAnswer() { consumer_.holdLatch.open(); }

  /// Polls until the subscription holds n objects, on the runner.
  [[nodiscard]] ::testing::AssertionResult waitForCount(size_t n)
  {
    size_t count = 0U;
    const bool reached = eventually(
      [this, n, &count]
      {
        std::ignore = onConsumer([this, &count](sen_component) { std::ignore = sen_subscription_count(sub_, &count); });
        return count == n;
      },
      std::chrono::duration_cast<std::chrono::milliseconds>(patience));
    if (reached)
    {
      return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << "the subscription held " << count << " objects, not " << n;
  }

  /// A borrowed handle on a present object, taken on the runner; nullptr with the status kept otherwise.
  [[nodiscard]] sen_object borrowOnRunner(const std::string& name)
  {
    sen_object obj = nullptr;
    std::ignore = onConsumer([this, name, &obj](sen_component)
                             { borrowStatus_ = sen_subscription_object_borrow(sub_, ids_.at(name), &obj); });
    return obj;
  }

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  sen_config config_ = nullptr;
  sen_kernel kernel_ = nullptr;
  std::vector<sen_component> components_;
  Glue glue_;
  Publisher publisher_;
  Consumer consumer_;
  sen_source source_ = nullptr;
  sen_status sourceStatus_ = SEN_OK;
  sen_subscription sub_ = nullptr;
  sen_status subscribeStatus_ = SEN_OK;
  sen_status borrowStatus_ = SEN_OK;
  std::string subscribeMessage_;
  sen_object obj_ = nullptr;
  std::map<std::string, std::shared_ptr<sen::NativeObject>> published_;
  std::map<std::string, sen_object_id> ids_;
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

}  // namespace sen_c_fixture

#endif  // SEN_C_TEST_KERNEL_FIXTURE_H
