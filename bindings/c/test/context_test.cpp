// === context_test.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// What a component of the C library reads of its kernel through its host, and when it may read it.

#include "sen/c/sen.h"

// test support
#include "script_fixture.h"
#include "test_support.h"

// implementation
#include "handles.h"

// sen
#include "sen/kernel/kernel_config.h"

// google test
#include <gtest/gtest.h>

// std
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <string>
#include <thread>
#include <tuple>
#include <utility>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

class SenCContext: public ScriptFixture
{
};

//--------------------------------------------------------------------------------------------------------------
// The component's context
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the context answers on the component's runner: an instant, a start instant, the period the component was
/// added with (from run_starting on) and a session list that holds the kernel's own session alone.
TEST_F(SenCContext, TheContextAnswersOnTheRunner)
{
  Script& script = newScript();
  script.awaitLocalSession = true;
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("context", 2 * oneMillisecond), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);

  EXPECT_EQ(script.timeStatus.load(), SEN_OK);
  EXPECT_GT(script.timeSeen.load(), 0);
  EXPECT_GT(script.startTimeSeen.load(), 0);
  EXPECT_EQ(script.targetCyclePresent.load(), 1);
  EXPECT_EQ(script.targetCycleSeen.load(), 2 * oneMillisecond) << "the period the component was added with";
  EXPECT_EQ(script.runStartingCyclePresent.load(), 1) << "the period is known before the loop starts";
  EXPECT_EQ(script.runStartingCycleSeen.load(), 2 * oneMillisecond);
  EXPECT_EQ(script.virtualTimeSeen.load(), 0);
  EXPECT_EQ(script.stopRequestedSeen.load(), 0);

  ASSERT_EQ(script.localSessionListed.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready)
    << "the session of the kernel's own objects";
  EXPECT_EQ(script.sessionsStatus.load(), SEN_OK);
  EXPECT_EQ(script.sessionsNeeded.load(), std::strlen("local") + 2U) << "one name, its NUL and the list's";
  EXPECT_TRUE(script.sessionsWellFormed.load()) << "the list must end in a NUL";
  EXPECT_EQ(script.sessionsCount.load(), 1) << "no other process and no other session of this one";
}

/// @test
/// Verifies the context is refused before the component runs, on a thread that is not its runner,
/// and after its release, each with the status that names its case.
TEST_F(SenCContext, TheContextIsRefusedBeforeRunOffTheRunnerAndAfterTheRelease)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  sen_component component = add(descriptorFor("checked", oneMillisecond), hooksFor(script));

  sen_timestamp_ns when = 0;
  EXPECT_EQ(sen_host_time(hostOf(component), &when), SEN_E_STATE);

  std::ignore = takeKernel();
  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);

  // The test's own thread, while the component runs on its own: the runner check refuses it.
  EXPECT_EQ(sen_host_time(hostOf(component), &when), SEN_E_WRONG_THREAD);
  EXPECT_STRNE(sen_last_error(), "");

  EXPECT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK);
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK);

  EXPECT_EQ(sen_host_time(hostOf(component), &when), SEN_E_DETACHED);
  EXPECT_EQ(script.timeStatus.load(), SEN_E_DETACHED) << "the last hook to read it was unload";
}

/// @test
/// Verifies a component may ask for the stop from its own runner, and that a cycle long enough to
/// straddle the stop reads it, so a long cycle can cut its work short.
TEST_F(SenCContext, AComponentCanAskForTheStopFromItsOwnCycleAndSeeIt)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("watcher", oneMillisecond), hooksFor(script));
  std::ignore = takeKernel();
  script.kernelToStop = kernel_;
  script.stopFromCycle = true;

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();

  // The join goes first and stays in flight while the cycle straddles the stop. It also carries the ask through
  // when the cycle's own ask lands before the kernel will take one.
  auto joined = joinElsewhere(kernel_);
  ASSERT_EQ(joined.wait_for(std::chrono::seconds(20) * SEN_TEST_SLOWDOWN), std::future_status::ready)
    << "the stop asked for from the runner never reached the kernel";
  EXPECT_EQ(joined.get().status, SEN_OK);

  EXPECT_EQ(script.stopFromCycleStatus.load(), SEN_OK) << "a runner may ask its own kernel to stop";
  EXPECT_EQ(script.stopSeenInSameCycle.load(), 1) << "the cycle straddling the stop never read it";
  EXPECT_EQ(script.stopRequestedSeen.load(), 0) << "the first cycle read it before anything asked";
}

/// @test
/// Verifies a kernel configured for virtual time says so to its components, and that the same
/// component under a real-time kernel says the opposite, so the answer follows the run mode.
TEST_F(SenCContext, AComponentIsToldWhetherItsKernelRunsOnVirtualTime)
{
  Script& virtualRun = newScript();
  std::ignore = takeConfig("kernel:\n  runMode: virtualTime\n");
  std::ignore = add(descriptorFor("on_virtual_time", oneMillisecond), hooksFor(virtualRun));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  EXPECT_EQ(virtualRun.runStartings.load(), 1);
  EXPECT_EQ(virtualRun.virtualTimeSeen.load(), 1) << "read in the run-starting hook, before any cycle";
  EXPECT_EQ(virtualRun.runStartingCyclePresent.load(), 1) << "the period is known before the loop starts";
  EXPECT_EQ(virtualRun.runStartingCycleSeen.load(), oneMillisecond);

  EXPECT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK);
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK);
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK);
  kernel_ = nullptr;

  Script& realRun = newScript();
  std::ignore = takeConfig("kernel:\n  runMode: realTime\n");
  std::ignore = add(descriptorFor("on_real_time", oneMillisecond), hooksFor(realRun));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  EXPECT_EQ(realRun.virtualTimeSeen.load(), 0);
}

/// @test
/// Verifies the session list reports the room it needs and writes nothing into a buffer it has
/// refused, so a short read cannot be mistaken for a full one.
TEST_F(SenCContext, TheSessionListReportsWhatItNeedsAndWritesNothingWhenShort)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  sen_component component = add(descriptorFor("sessions", oneMillisecond), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);

  EXPECT_EQ(script.sessionsStatus.load(), SEN_OK);
  EXPECT_GE(script.sessionsNeeded.load(), 1U) << "even an empty list is the NUL that ends it";
  EXPECT_EQ(script.sessionsShortStatus.load(), SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(script.sessionsNeededWhenShort.load(), script.sessionsNeeded.load())
    << "the refused read must report the same size as the one that fitted";

  // Off the runner the entry is refused by its thread check, before it looks at the buffer.
  char tiny[1] = {'x'};
  size_t needed = 0;
  EXPECT_EQ(sen_host_sessions(hostOf(component), tiny, 0U, &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(tiny[0], 'x');
}

/// @test
/// Verifies the context entries about the kernel answer on the runner with values a test can move: the configured
/// application name and bus, this component in the loaded list, an empty configuration path, no imported package
/// and no transport.
TEST_F(SenCContext, TheComponentReadsWhatACppComponentReadsOfItsKernel)
{
  Script& script = newScript();
  script.expectedAppName = "sen_c_surface";
  script.expectedBus = "surface.wire";
  script.ownName = "surface";
  std::ignore = takeConfig("kernel:\n  appName: sen_c_surface\n  bus: surface.wire\n");
  std::ignore = add(descriptorFor("surface", 2 * oneMillisecond), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);

  EXPECT_EQ(script.appNameStatus.load(), SEN_OK);
  EXPECT_TRUE(script.appNameMatched.load()) << "the name the configuration gave, not a default";

  EXPECT_EQ(script.busesStatus.load(), SEN_OK);
  EXPECT_TRUE(script.busesWellFormed.load()) << "the list must end in a NUL";
  EXPECT_GE(script.busesCount.load(), 1) << "the kernel's own bus is a configured address";
  EXPECT_TRUE(script.sawConfiguredBus.load()) << "spelled session.bus, the form the source entry takes back";

  EXPECT_EQ(script.configPathStatus.load(), SEN_OK);
  EXPECT_EQ(script.configPathNeeded.load(), 1U) << "a kernel configured from a string has no file";

  EXPECT_EQ(script.packagesStatus.load(), SEN_OK);
  EXPECT_EQ(script.packagesCount.load(), 0U) << "no pipeline imported anything here";

  EXPECT_EQ(script.componentsStatus.load(), SEN_OK);
  EXPECT_GE(script.componentsCount.load(), 1U) << "this component is loaded and must be listed";
  EXPECT_TRUE(script.sawOwnNameAmongComponents.load())
    << "the first record's name field must decode as this component's name";

  EXPECT_EQ(script.transportStatus.load(), SEN_OK);
  EXPECT_EQ(script.transportPresent.load(), 0) << "no transport is installed on a kernel that talks to itself";
  EXPECT_EQ(script.transportVersion.load(), 0U);
}

/// @test
/// Verifies the configuration file's path is the file when the configuration came from one; the
/// string-configured kernel above has an empty path.
TEST_F(SenCContext, TheConfigurationPathIsTheFileTheKernelWasBuiltFrom)
{
  const TempFolder folder;
  const std::filesystem::path path = folder.path() / "sen.yaml";
  {
    std::ofstream file(path);
    file << "kernel:\n  appName: sen_c_from_file\n";
    ASSERT_TRUE(file.good()) << "could not write " << path;
  }

  Script& script = newScript();
  script.expectedAppName = "sen_c_from_file";
  ASSERT_EQ(sen_config_take_from_yaml_file(path.string().c_str(), &config_), SEN_OK) << sen_last_error();
  std::ignore = add(descriptorFor("from_file", 2 * oneMillisecond), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);

  EXPECT_EQ(script.configPathStatus.load(), SEN_OK);
  EXPECT_EQ(script.configPathNeeded.load(), path.string().size() + 1U) << "the path, NUL included";
  EXPECT_TRUE(script.appNameMatched.load());
}

/// @test
/// Verifies the post-unload clean-up hook runs once, and that the context is refused from inside it as it is
/// from unload.
TEST_F(SenCContext, ThePostUnloadCleanupRunsOnceAfterUnload)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("cleanup", oneMillisecond), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);
  ASSERT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK) << sen_last_error();

  int32_t exitCode = -1;
  ASSERT_EQ(sen_kernel_join(kernel_, &exitCode), SEN_OK) << sen_last_error();

  EXPECT_EQ(script.unloads.load(), 1);
  EXPECT_EQ(script.postUnloadCleanups.load(), 1) << "once per component, whatever its group";
  EXPECT_EQ(script.postUnloadTimeStatus.load(), SEN_E_DETACHED)
    << "what the component holds is released before unload, so the context is gone by this hook as by that one";
}

/// @test
/// Verifies the transport version is answered once a transport factory is installed.
TEST_F(SenCContext, TheTransportVersionIsTheOneTheFactoryDeclared)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("transport", 2 * oneMillisecond), hooksFor(script));

  // Added straight to the configuration the C library holds: no C entry installs a transport, and without one
  // the entry never answers present.
  // Static, because the kernel calls it until it stops, which is in the tear-down, after this body has returned.
  static TransportInstaller installer(4242U);
  sen::kernel::KernelConfig::ComponentToLoad entry;
  entry.component.instance = &installer;
  entry.component.info.name = "transport_installer";
  sen::c::impl::toConfigRecord(config_)->config.addToLoad(std::move(entry));

  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);

  EXPECT_EQ(script.transportStatus.load(), SEN_OK);
  EXPECT_EQ(script.transportPresent.load(), 1) << "a factory was installed, so there is a version";
  EXPECT_EQ(script.transportVersion.load(), 4242U) << "the number the factory declared, unchanged";
}

/// @test
/// Verifies each hook is answered with the status of its moment: STATE before the run, in the kernel's
/// thread-starting hook included; OK inside the run; DETACHED once what the component holds is released, in the
/// thread-ending hook and inside user_free included; and that both frees run on the joining thread.
TEST_F(SenCContext, EachHookIsAnsweredWithTheStatusOfItsMoment)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  sen_kernel_hooks kernelHooks {};
  kernelHooks.size = static_cast<uint32_t>(sizeof(sen_kernel_hooks));
  kernelHooks.user = &script;
  kernelHooks.user_free = &onScriptFree;
  kernelHooks.thread_starting = &onScriptThreadStarting;
  kernelHooks.thread_ending = &onScriptThreadEnding;
  ASSERT_EQ(sen_config_set_kernel_hooks(config_, &kernelHooks), SEN_OK) << sen_last_error();
  script.handle = add(descriptorFor("moments", oneMillisecond), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);
  EXPECT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK);
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK);

  EXPECT_EQ(script.threadStartingTimeStatus.load(), SEN_E_STATE) << "the handle exists and the component is configured";
  EXPECT_EQ(script.preloadTimeStatus.load(), SEN_E_STATE);
  EXPECT_EQ(script.loadTimeStatus.load(), SEN_E_STATE);
  EXPECT_EQ(script.initTimeStatus.load(), SEN_E_STATE);
  EXPECT_EQ(script.runStartingTimeStatus.load(), SEN_OK);
  EXPECT_EQ(script.cycleTimeStatus.load(), SEN_OK);
  EXPECT_EQ(script.runEndedTimeStatus.load(), SEN_E_DETACHED)
    << "what the component holds is released before run_ended";
  EXPECT_EQ(script.unloadTimeStatus.load(), SEN_E_DETACHED);
  EXPECT_EQ(script.threadEndingTimeStatus.load(), SEN_E_DETACHED) << "after unload, the handle is dead";
  EXPECT_EQ(script.frees.load(), 2) << "the component's user and the kernel hooks' user, both at the join";
  EXPECT_EQ(script.freeTimeStatus.load(), SEN_E_DETACHED) << "a free reaches nothing";
  EXPECT_EQ(script.freeThread, std::this_thread::get_id()) << "both frees ran on the joining thread";
}

}  // namespace
