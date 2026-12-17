// === component_failure_test.cpp ======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/result.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel.h"
#include "sen/kernel/kernel_config.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>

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

/// Runs until the kernel stops it, and keeps whether the kernel had recorded a failed start-up when that stop came.
/// It keeps asking for the stop, because the kernel ignores a stop requested while it is still starting up.
class StartUpWatcher: public sen::kernel::Component
{
  SEN_NOCOPY_NOMOVE(StartUpWatcher)

public:
  StartUpWatcher() = default;
  ~StartUpWatcher() override = default;

  void watch(const sen::kernel::Kernel& kernel) noexcept { kernel_ = &kernel; }
  [[nodiscard]] bool wasStopped() const noexcept { return wasStopped_; }
  [[nodiscard]] bool sawAFailedStartUp() const noexcept { return sawAFailedStartUp_; }

  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override
  {
    // Bounded, so a stop that never comes fails the test instead of hanging it. The error stops the kernel.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!api.stopRequested())
    {
      if (std::chrono::steady_clock::now() >= deadline)
      {
        return sen::Err(
          sen::kernel::ExecError {sen::kernel::ErrorCategory::runtimeError, "the kernel never stopped the watcher"});
      }
      api.requestKernelStop(0);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    wasStopped_ = true;
    sawAFailedStartUp_ = kernel_->startUpFailed();
    return sen::Ok();
  }

private:
  const sen::kernel::Kernel* kernel_ = nullptr;
  std::atomic<bool> wasStopped_ {false};
  std::atomic<bool> sawAFailedStartUp_ {false};
};

/// A configuration holding no component, with its bus named. The kernel's own component passes the bus straight to
/// getSource, which throws on an empty address. Left unset, every assertion below would be reading that throw instead.
sen::kernel::KernelConfig configWithABus()
{
  sen::kernel::KernelConfig config;
  auto params = config.getParams();
  params.bus = "local.kernel";
  config.setParams(params);
  return config;
}

void addInGroup(sen::kernel::KernelConfig& config, sen::kernel::Component& component, const char* name, uint32_t group)
{
  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.config.group = group;
  toLoad.component.instance = &component;
  toLoad.component.config.group = group;
  toLoad.component.info.name = name;
  config.addToLoad(toLoad);
}

/// Runs a kernel holding one failing component and returns what run() returned. A startup failure
/// leaves by throwing, so the callers that expect one catch it instead.
int runToCompletion(Where where, How how)
{
  FailingComponent component {where, how};

  sen::kernel::KernelConfig config = configWithABus();
  addInGroup(config, component, failingComponentName, 2U);

  sen::kernel::Kernel kernel(config);
  return kernel.run();
}

/// What a kernel said of its start-up: to a component it had started, as that component's stop reached it, and to the
/// caller once the run had returned or thrown.
struct StartUpSeen
{
  bool runThrew = false;
  bool watcherStopped = false;
  bool byAStartedComponent = false;
  bool afterTheRun = false;
};

/// Runs a kernel holding a watcher in group 2 and, when asked for, a component in group 3 whose load fails.
StartUpSeen runWatched(bool withAFailingLoad)
{
  StartUpWatcher watcher;
  FailingComponent failing {Where::load, How::returningError};

  sen::kernel::KernelConfig config = configWithABus();
  addInGroup(config, watcher, "watcher", 2U);
  if (withAFailingLoad)
  {
    addInGroup(config, failing, failingComponentName, 3U);
  }

  sen::kernel::Kernel kernel(config);
  watcher.watch(kernel);

  StartUpSeen seen;
  try
  {
    std::ignore = kernel.run();
  }
  catch (const std::exception&)
  {
    seen.runThrew = true;
  }
  seen.watcherStopped = watcher.wasStopped();
  seen.byAStartedComponent = watcher.sawAFailedStartUp();
  seen.afterTheRun = kernel.startUpFailed();
  return seen;
}

/// The message of whatever escaped the kernel, or an empty string if nothing did.
std::string whatEscaped(Where where, How how)
{
  try
  {
    std::ignore = runToCompletion(where, how);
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
/// An error reported while the component is running stops the kernel and sets the process exit
/// code, rather than aborting.
/// @requirements(SEN-362)
TEST(ComponentFailure, AnErrorWhileRunningStopsTheKernelWithANonZeroExitCode)
{
  EXPECT_EQ(runToCompletion(Where::run, How::returningError), componentFailureExitCode);
}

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
/// A start-up that fails is recorded before the components it had started are stopped, so one of them finds the
/// record as its stop reaches it. A start-up that succeeds records nothing.
/// @requirements(SEN-362)
TEST(ComponentFailure, AFailedStartUpIsRecordedBeforeTheStartedComponentsAreStopped)
{
  const StartUpSeen failed = runWatched(true);
  ASSERT_TRUE(failed.watcherStopped) << "the kernel never stopped the watcher after a failed start-up";
  EXPECT_TRUE(failed.runThrew) << "a load that reports an error fails the start-up";
  EXPECT_TRUE(failed.byAStartedComponent) << "the stop reached the started component before the record";
  EXPECT_TRUE(failed.afterTheRun);

  const StartUpSeen succeeded = runWatched(false);
  ASSERT_TRUE(succeeded.watcherStopped) << "the kernel never stopped the watcher";
  EXPECT_FALSE(succeeded.runThrew);
  EXPECT_FALSE(succeeded.byAStartedComponent);
  EXPECT_FALSE(succeeded.afterTheRun);
}
