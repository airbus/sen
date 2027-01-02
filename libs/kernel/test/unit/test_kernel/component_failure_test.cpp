// === component_failure_test.cpp ======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/base/result.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// spdlog
#include <spdlog/details/log_msg.h>
#include <spdlog/details/null_mutex.h>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

// std
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

/// Where the component gives up, and how. The kernel's answer depends on the kind of failure
/// rather than the place, and the tests below cover both kinds.
enum class Where
{
  nowhere,
  preload,
  load,
  init,
  run,
  unload
};

enum class How
{
  throwing,
  returningError
};

/// Written out here instead of read from the kernel. A test that takes the value from the code it
/// checks agrees with whatever that value becomes.
constexpr int componentFailureExitCode = 70;
constexpr const char* failingComponentName = "failing";

class FailingComponent: public sen::kernel::Component
{
  SEN_NOCOPY_NOMOVE(FailingComponent)

public:
  FailingComponent(Where where, How how): where_ {where}, how_ {how} {}
  ~FailingComponent() override = default;

  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& /*api*/) override
  {
    return where_ == Where::preload ? giveUp("preload") : sen::Ok();
  }

  sen::kernel::FuncResult load(sen::kernel::LoadApi&& /*api*/) override
  {
    return where_ == Where::load ? giveUp("load") : sen::Ok();
  }

  sen::kernel::PassResult init(sen::kernel::InitApi&& /*api*/) override
  {
    if (where_ != Where::init)
    {
      return sen::kernel::done();
    }
    if (how_ == How::throwing)
    {
      throw std::runtime_error("deliberate failure in init");
    }
    return sen::Err(sen::kernel::ExecError {sen::kernel::ErrorCategory::runtimeError, "deliberate failure in init"});
  }

  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override
  {
    if (where_ == Where::run)
    {
      return giveUp("run");
    }

    // The unload cases need a shutdown to reach unload, and zero so a non-zero code there can only
    // come from the failure. The call sits inside the loop because a stop requested while the
    // kernel is still coming up is dropped, which would leave this waiting forever. See B-165.
    return api.execLoop(std::chrono::milliseconds(1), [&api] { api.requestKernelStop(0); });
  }

  sen::kernel::FuncResult unload(sen::kernel::UnloadApi&& /*api*/) override
  {
    return where_ == Where::unload ? giveUp("unload") : sen::Ok();
  }

private:
  sen::kernel::FuncResult giveUp(const char* what)
  {
    const std::string reason = std::string("deliberate failure in ") + what;
    if (how_ == How::throwing)
    {
      throw std::runtime_error(reason);
    }
    return sen::Err(sen::kernel::ExecError {sen::kernel::ErrorCategory::runtimeError, reason});
  }

  Where where_;
  How how_;
};

/// Runs a kernel holding one failing component and returns what run() returned. A startup failure
/// leaves by throwing, so the callers that expect one catch it instead.
int runToCompletion(Where where, How how, uint32_t stackSize = 0U)
{
  FailingComponent component {where, how};

  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.config.group = 2;
  toLoad.config.stackSize = stackSize;
  toLoad.component.instance = &component;
  toLoad.component.config.group = 2;
  toLoad.component.info.name = failingComponentName;

  sen::kernel::KernelConfig config;
  config.addToLoad(toLoad);

  // The bus is named here because the kernel's own component passes it straight to getSource,
  // which throws on an empty address. Left unset, every assertion below would be reading that
  // throw instead.
  auto params = config.getParams();
  params.bus = "local.kernel";
  config.setParams(params);

  sen::kernel::Kernel kernel(config);
  return kernel.run();
}

/// The message of whatever escaped the kernel, or an empty string if nothing did.
std::string whatEscaped(Where where, How how, uint32_t stackSize = 0U)
{
  try
  {
    std::ignore = runToCompletion(where, how, stackSize);
  }
  catch (const std::exception& err)
  {
    return err.what();
  }
  return {};
}

bool mentions(const std::string& message, const std::string& fragment)
{
  return message.find(fragment) != std::string::npos;
}

/// Writes down, in order, what the kernel tells it about the end of a session.
class RecordingTransport final: public sen::kernel::Transport
{
  SEN_NOCOPY_NOMOVE(RecordingTransport)

public:
  RecordingTransport(const std::string& sessionName, std::vector<std::string>& told)
    : Transport(sessionName), told_ {told}
  {
  }

  ~RecordingTransport() override = default;

  void start(sen::kernel::TransportListener* /*listener*/) override {}

  void sendTo(sen::kernel::ParticipantAddr& /*to*/,
              sen::kernel::BusId& /*busId*/,
              sen::TransportMode /*mode*/,
              sen::MemBlockPtr /*data*/) override
  {
  }

  void sendTo(sen::kernel::ParticipantAddr& /*to*/,
              sen::kernel::BusId& /*busId*/,
              sen::TransportMode /*mode*/,
              sen::MemBlockPtr /*data1*/,
              sen::MemBlockPtr /*data2*/) override
  {
  }

  void localParticipantJoinedBus(sen::ObjectOwnerId /*participant*/,
                                 sen::kernel::BusId /*bus*/,
                                 const std::string& /*busName*/) override
  {
  }

  void localParticipantLeftBus(sen::ObjectOwnerId /*participant*/,
                               sen::kernel::BusId /*bus*/,
                               const std::string& busName) override
  {
    told_.push_back("left " + busName);
  }

  [[nodiscard]] const sen::kernel::ProcessInfo& getOwnInfo() const noexcept override { return ownInfo_; }

  void stop() noexcept override { told_.emplace_back("stop"); }

  void stopIO() noexcept override { told_.emplace_back("stop IO"); }

  [[nodiscard]] sen::kernel::TransportStats fetchStats() const override { return {}; }

  TimerId startTimer(std::chrono::steady_clock::duration /*timeout*/,
                     std::function<void()>&& /*timeoutCallback*/) override
  {
    return TimerId {0U};
  }

  bool cancelTimer(TimerId /*id*/) override { return false; }

private:
  std::vector<std::string>& told_;
  sen::kernel::ProcessInfo ownInfo_ {};
};

class PublishedObject final: public test::MyClassBase
{
  SEN_NOCOPY_NOMOVE(PublishedObject)

public:
  using MyClassBase::MyClassBase;
  ~PublishedObject() override = default;
};

/// Lets the rest of its group initialize first, and then fails.
class FailingLast final: public sen::kernel::Component
{
  SEN_NOCOPY_NOMOVE(FailingLast)

public:
  explicit FailingLast(std::vector<std::string>& told): told_ {told} {}
  ~FailingLast() override = default;

  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& api) override
  {
    api.installTransportFactory([this](const std::string& sessionName, auto /*tracer*/)
                                { return std::make_unique<RecordingTransport>(sessionName, told_); },
                                1U);

    const auto type = test::MyClassInterface::meta();
    api.getTypes().add(type);
    api.getTypes().addInstanceMaker(
      *type,
      [](const std::string& name, const sen::VarMap& args, sen::InstanceStorageType& instance)
      { instance = std::make_shared<PublishedObject>(name, args); });
    return sen::Ok();
  }

  sen::kernel::PassResult init(sen::kernel::InitApi&& /*api*/) override
  {
    if (!std::exchange(othersInitialized_, true))
    {
      return delay({});
    }
    return sen::Err(sen::kernel::ExecError {sen::kernel::ErrorCategory::runtimeError, "deliberate failure in init"});
  }

private:
  std::vector<std::string>& told_;
  bool othersInitialized_ = false;
};

}  // namespace

// A failing component is named whichever entry point it failed in. What follows depends on the
// kind of failure. A reported error brings the kernel down with a non-zero exit code. A throw is
// left in flight, so the process ends on it and the crash reporter can record it.

/// @test
/// A startup hook that reports an error leaves the kernel with the component and the operation
/// named. The sentence is Executor's.
/// @requirements(SEN-362)
TEST(ComponentFailure, AStartupErrorNamesTheComponentAndTheOperation)
{
  for (const auto& [where, operation]: {std::pair {Where::preload, "preloading"},
                                        std::pair {Where::load, "loading"},
                                        std::pair {Where::init, "initializing"}})
  {
    const std::string message = whatEscaped(where, How::returningError);

    EXPECT_FALSE(message.empty()) << "a startup error should leave the kernel, at " << operation;
    EXPECT_TRUE(mentions(message, failingComponentName)) << "should name the component: " << message;
    EXPECT_TRUE(mentions(message, operation)) << "should name the operation: " << message;
    EXPECT_TRUE(mentions(message, "deliberate failure")) << "should carry the reason: " << message;
  }
}

/// @test
/// A startup hook that throws leaves the kernel carrying its own exception, unconverted, so a
/// caller catching by type still sees what it threw. The naming goes to the log instead.
/// @requirements(SEN-362)
TEST(ComponentFailure, AStartupThrowReachesTheCallerUnchanged)
{
  for (const auto where: {Where::preload, Where::load, Where::init})
  {
    const std::string message = whatEscaped(where, How::throwing);

    EXPECT_FALSE(message.empty()) << "a startup throw should leave the kernel";
    EXPECT_TRUE(mentions(message, "deliberate failure")) << "should be the component's own: " << message;
  }
}

/// @test
/// A component whose thread cannot be made is named in the error that leaves the kernel. Windows
/// takes any stack size, so there the test is skipped.
TEST(ComponentFailure, AThreadThatCannotBeMadeNamesItsComponent)
{
#ifdef _WIN32
  GTEST_SKIP() << "Windows takes any stack size";
#else
  const std::string message = whatEscaped(Where::nowhere, How::returningError, 1U);

  EXPECT_TRUE(mentions(message, std::string("error creating thread for component '") + failingComponentName + "'"))
    << message;
#endif
}

/// @test
/// An error reported while the component is running stops the kernel and sets the process exit
/// code, rather than aborting.
/// @requirements(SEN-362)
TEST(ComponentFailure, AnErrorWhileRunningStopsTheKernelWithANonZeroExitCode)
{
  EXPECT_EQ(runToCompletion(Where::run, How::returningError), componentFailureExitCode);
}

// Linux only, as is the check that an affinity which cannot be applied is reported: the test
// holds the start at that report.
#if defined(__linux__)

namespace
{

/// Keeps its promise when it is destroyed. Made thread-local, it is destroyed when its thread ends.
class KeepsItsPromiseAtThreadEnd
{
  SEN_NOCOPY_NOMOVE(KeepsItsPromiseAtThreadEnd)

public:
  explicit KeepsItsPromiseAtThreadEnd(std::promise<void>* promise): promise_ {promise} {}
  ~KeepsItsPromiseAtThreadEnd() { promise_->set_value(); }

private:
  std::promise<void>* promise_;
};

/// Reports an error at the very start of its run. Its thread ends right after, once the runner has
/// taken the error in.
class FailsAtOnce: public sen::kernel::Component
{
  SEN_NOCOPY_NOMOVE(FailsAtOnce)

public:
  FailsAtOnce() = default;
  ~FailsAtOnce() override = default;

  [[nodiscard]] std::shared_future<void> threadEnded() { return threadEnded_.get_future().share(); }

  sen::kernel::FuncResult run(sen::kernel::RunApi& /*api*/) override
  {
    thread_local const KeepsItsPromiseAtThreadEnd keeper {&threadEnded_};
    return sen::Err(sen::kernel::ExecError {sen::kernel::ErrorCategory::runtimeError, "deliberate failure at once"});
  }

private:
  std::promise<void> threadEnded_;
};

/// Holds the thread that warns that a component runs unpinned until the component's own thread has
/// ended, five seconds at most. The runner warns after it has made the thread and before it records
/// that the component runs.
class HoldsTheStart: public spdlog::sinks::base_sink<spdlog::details::null_mutex>
{
public:
  explicit HoldsTheStart(std::shared_future<void> threadEnded): threadEnded_ {std::move(threadEnded)} {}

  [[nodiscard]] bool held() const noexcept { return held_.load(); }

protected:
  void sink_it_(const spdlog::details::log_msg& msg) override
  {
    const std::string_view text {msg.payload.data(), msg.payload.size()};
    if (text.find("runs unpinned") != std::string_view::npos)
    {
      held_ = threadEnded_.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
    }
  }

  void flush_() override {}

private:
  std::shared_future<void> threadEnded_;
  std::atomic<bool> held_ {false};
};

}  // namespace

/// @test
/// An error reported at the very start of a run stops the kernel with a non-zero exit code, also
/// when the component's thread reports it before the runner records that the component runs.
/// @requirements(SEN-362)
TEST(ComponentFailure, AnErrorAtTheStartOfARunStopsTheKernel)
{
  // The runner warns between making the thread and recording that the component runs only when the
  // affinity cannot be applied. An affinity of the 64th cpu alone cannot be on a machine with fewer.
  if (std::thread::hardware_concurrency() >= 64U)
  {
    GTEST_SKIP() << "this machine has a 64th cpu, so nothing warns where the start would be held";
  }

  FailsAtOnce component;
  const auto holder = std::make_shared<HoldsTheStart>(component.threadEnded());

  auto kernelLogger = spdlog::get("kernel");
  if (!kernelLogger)
  {
    kernelLogger = spdlog::stdout_color_mt("kernel");
  }
  kernelLogger->sinks().push_back(holder);

  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.config.group = 2;
  toLoad.config.cpuAffinity = uint64_t {1} << 63U;
  toLoad.component.instance = &component;
  toLoad.component.info.name = failingComponentName;

  sen::kernel::KernelConfig config;
  config.addToLoad(toLoad);
  auto params = config.getParams();
  params.bus = "local.kernel";
  config.setParams(params);

  sen::kernel::Kernel kernel(config);
  auto exitCode = std::async(std::launch::async, [&kernel] { return kernel.run(); });

  // Stopped from here if it does not stop by itself, so that the test fails instead of hanging.
  const bool stoppedByItself = exitCode.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
  if (!stoppedByItself)
  {
    kernel.requestStop(0);
  }
  const int code = exitCode.get();

  auto& sinks = kernelLogger->sinks();
  sinks.erase(std::remove(sinks.begin(), sinks.end(), holder), sinks.end());

  EXPECT_TRUE(holder->held()) << "the start was not held, so this run is not the case under test";
  EXPECT_TRUE(stoppedByItself) << "the kernel went on running after the component's error";
  EXPECT_EQ(code, componentFailureExitCode);
}

#endif  // __linux__

// A throw out of `run` ends the process with the exception in flight. This suite does not assert
// that. It needs a second process, and a death test forks one out of a binary holding live kernel
// threads, which segfaults the suite a test or two later. `test/integration/crash_report` covers
// it from outside.

/// @test
/// A throw while unloading is caught, so the shutdown finishes and the process exits with the code
/// it already had. Unload is the one place a throw is not left in flight, because an exception
/// leaving the shutdown walk abandons the rest of it and the kernel is destroyed on top of that.
/// @requirements(SEN-362)
TEST(ComponentFailure, AThrowWhileUnloadingDoesNotAbortTheProcess)
{
  EXPECT_EQ(runToCompletion(Where::unload, How::throwing), 0);
}

/// @test
/// An error reported while unloading does not abort the process. A late error cannot change an exit
/// code that whoever asked for the shutdown has already settled, so this asks only that the run
/// completed and returned it.
/// @requirements(SEN-362)
TEST(ComponentFailure, AnErrorWhileUnloadingDoesNotAbortTheProcess)
{
  EXPECT_EQ(runToCompletion(Where::unload, How::returningError), 0);
}

/// @test
/// A component that does not fail runs, asks the kernel to stop, and the process exits zero. This
/// Without it the suite would read the same against a kernel that refused to start anything.
/// @requirements(SEN-362)
TEST(ComponentFailure, AHealthyComponentRunsAndStopsCleanly)
{
  EXPECT_EQ(runToCompletion(Where::nowhere, How::throwing), 0);
  EXPECT_EQ(runToCompletion(Where::nowhere, How::returningError), 0);
}

/// @test
/// A startup that fails after a pipeline opened its bus closes that bus. The transport is told that
/// the participant left before anything stops it.
/// @requirements(SEN-362)
TEST(ComponentFailure, AStartupErrorClosesTheBusOfAPipeline)
{
  std::vector<std::string> told;
  FailingLast component {told};

  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.config.group = 2;
  toLoad.component.instance = &component;
  toLoad.component.config.group = 2;
  toLoad.component.info.name = failingComponentName;

  sen::kernel::KernelConfig::PipelineToLoad pipeline;
  pipeline.name = "pipeline";
  pipeline.config.group = 2;
  pipeline.objects.push_back({"object", "test.MyClass", {"session", "bus"}, {}});

  sen::kernel::KernelConfig config;
  config.addToLoad(toLoad);
  config.addToLoad(pipeline);

  auto params = config.getParams();
  params.bus = "local.kernel";
  config.setParams(params);

  {
    sen::kernel::Kernel kernel(config);
    EXPECT_THROW(std::ignore = kernel.run(), std::runtime_error);
  }

  ASSERT_FALSE(told.empty());
  EXPECT_EQ(told.front(), "left bus");
}
