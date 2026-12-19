// === kernel_test.cpp =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The kernel's life through the C library: its take, start, stops, joins and release, the start-up hooks and their
// failures, and the hooks' and the thread hooks' order.

#include "sen/c/sen.h"

// test support
#include "kernel_record_access.h"
#include "script_fixture.h"
#include "test_support.h"

// implementation
#include "counts.h"
#include "handles.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

class SenCKernel: public ScriptFixture
{
};

//--------------------------------------------------------------------------------------------------------------
// The kernel
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the whole life of a component: every hook in order, cycles turning, and a join that
/// leaves it unloaded with the exit code the stop asked for.
TEST_F(SenCKernel, AComponentRunsThroughEveryHookAndIsUnloadedAtTheJoin)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("full_life"), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  EXPECT_EQ(script.handle.load(), components_.front()) << "a hook is given the handle its caller holds";
  EXPECT_EQ(script.preloads.load(), 1);
  EXPECT_EQ(script.loads.load(), 1);
  EXPECT_GE(script.inits.load(), 1);
  EXPECT_EQ(script.runStartings.load(), 1);

  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);

  EXPECT_EQ(sen_kernel_request_stop(kernel_, 7), SEN_OK) << sen_last_error();
  int32_t exitCode = -1;
  ASSERT_EQ(sen_kernel_join(kernel_, &exitCode), SEN_OK) << sen_last_error();

  EXPECT_EQ(exitCode, 7);
  EXPECT_GE(script.cycles.load(), 1);
  EXPECT_EQ(script.runEndeds.load(), 1);
  EXPECT_EQ(script.unloads.load(), 1);
  EXPECT_EQ(script.frees.load(), 1) << "the binding's object is freed at the join, after its last hook";

  sen_host host = nullptr;
  ASSERT_EQ(sen_component_host(components_.front(), &host), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
  // The component outlives its kernel, and its host with it: a stop through the host reaches no freed record.
  EXPECT_EQ(sen_host_request_stop(host, 0), SEN_E_STATE) << sen_last_error();
  EXPECT_EQ(sen_component_release(components_.front()), SEN_OK) << sen_last_error();
  components_.clear();
  EXPECT_EQ(script.frees.load(), 1) << "and not again at the release";
}

/// @test
/// Verifies only the first join waits: of two made while the kernel runs, one is refused at once without an exit code
/// and the other answers the stop's, and a join made after it answers the same code at once.
TEST_F(SenCKernel, OnlyTheFirstJoinWaitsAndALaterOneAnswersTheSameExitCode)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("joined_twice"), hooksFor(script));
  std::ignore = takeKernel();
  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready)
    << "the component never cycled";

  auto one = joinElsewhere(kernel_);
  auto other = joinElsewhere(kernel_);
  const auto deadline = std::chrono::steady_clock::now() + patience;
  while (one.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready &&
         other.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready &&
         std::chrono::steady_clock::now() < deadline)
  {
  }
  const bool oneWasRefused = one.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready;
  auto& refused = oneWasRefused ? one : other;
  auto& waiting = oneWasRefused ? other : one;
  ASSERT_EQ(refused.wait_for(std::chrono::milliseconds(0)), std::future_status::ready) << "neither join answered";
  const JoinAnswer refusal = refused.get();
  EXPECT_EQ(refusal.status, SEN_E_STATE);
  EXPECT_EQ(refusal.exitCode, -1) << "a refused join wrote an exit code";

  EXPECT_EQ(sen_kernel_request_stop(kernel_, 7), SEN_OK) << sen_last_error();
  ASSERT_EQ(waiting.wait_for(patience), std::future_status::ready) << "the waiting join did not return after the stop";
  const JoinAnswer answer = waiting.get();
  EXPECT_EQ(answer.status, SEN_OK);
  EXPECT_EQ(answer.exitCode, 7) << "the waiting join answered before the stop";

  int32_t later = -1;
  EXPECT_EQ(sen_kernel_join(kernel_, &later), SEN_OK) << sen_last_error();
  EXPECT_EQ(later, 7);
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies a join called from inside the first join, from a user_free on its thread, is refused and does not wait
/// for itself.
TEST_F(SenCKernel, AJoinFromInsideTheJoinIsRefused)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("joins_from_free"), hooksFor(script));
  std::ignore = takeKernel();
  script.kernelToJoinFromFree = kernel_;

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK) << sen_last_error();
  auto joined = joinElsewhere(kernel_);
  ASSERT_EQ(joined.wait_for(std::chrono::seconds(10) * SEN_TEST_SLOWDOWN), std::future_status::ready)
    << "the join waited for itself";
  EXPECT_EQ(joined.get().status, SEN_OK);
  EXPECT_EQ(script.frees.load(), 1);
  EXPECT_EQ(script.joinFromFreeStatus.load(), SEN_E_STATE);
}

/// @test
/// Verifies a kernel take that fails after its record took the configuration's components and kernel hooks gives
/// them back: the take answers INTERNAL, the hooks' user is freed once, and the component's handle can be released.
TEST_F(SenCKernel, ATakeThatFailsAfterTakingTheComponentsGivesThemBack)
{
  Script& script = newScript();
  Script& hooksScript = newScript();
  std::ignore = takeConfig();
  const sen_component_desc desc = descriptorFor("in_the_failed_take");
  const sen_component_hooks hooks = hooksFor(script);
  sen_component component = nullptr;
  ASSERT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_OK) << sen_last_error();
  sen_kernel_hooks kernelHooks {};
  kernelHooks.size = static_cast<uint32_t>(sizeof(sen_kernel_hooks));
  kernelHooks.user = &hooksScript;
  kernelHooks.user_free = &onScriptFree;
  ASSERT_EQ(sen_config_set_kernel_hooks(config_, &kernelHooks), SEN_OK) << sen_last_error();
  sen::c::impl::KernelRecordTestAccess::failConstruction(*sen::c::impl::toConfigRecord(config_));

  sen_kernel failed = nullptr;
  EXPECT_EQ(sen_kernel_take_new(config_, &failed), SEN_E_INTERNAL);
  config_ = nullptr;  // consumed whether the take succeeds or fails
  EXPECT_EQ(failed, nullptr);
  EXPECT_EQ(hooksScript.frees.load(), 1) << "the failed take frees the kernel hooks' user, once";

  EXPECT_EQ(sen_component_release(component), SEN_OK) << sen_last_error();
  EXPECT_EQ(script.frees.load(), 1);
}

/// @test
/// Verifies a second kernel is refused while one is alive and accepted once it is released.
TEST_F(SenCKernel, ASecondKernelIsRefusedWhileOneIsAliveAndTakenAfterwards)
{
  std::ignore = takeConfig();
  std::ignore = takeKernel();

  Script& script = newScript();
  sen_config second = nullptr;
  ASSERT_EQ(sen_config_take_from_yaml_string("", &second), SEN_OK);
  const sen_component_desc desc = descriptorFor("in_the_refused_configuration");
  const sen_component_hooks hooks = hooksFor(script);
  sen_component component = nullptr;
  ASSERT_EQ(sen_config_add_component(second, &desc, &hooks, &component), SEN_OK) << sen_last_error();
  Script& hooksScript = newScript();
  sen_kernel_hooks kernelHooks {};
  kernelHooks.size = static_cast<uint32_t>(sizeof(sen_kernel_hooks));
  kernelHooks.user = &hooksScript;
  kernelHooks.user_free = &onScriptFree;
  ASSERT_EQ(sen_config_set_kernel_hooks(second, &kernelHooks), SEN_OK) << sen_last_error();

  sen_kernel refused = nullptr;
  EXPECT_EQ(sen_kernel_take_new(second, &refused), SEN_E_STATE);
  EXPECT_EQ(refused, nullptr);
  EXPECT_EQ(hooksScript.frees.load(), 1) << "the refused take frees the kernel hooks' user, once";

  // The failed take consumes the configuration too: the handle it made is the binding's alone, so releasing it
  // runs its user_free.
  EXPECT_EQ(sen_component_release(component), SEN_OK) << sen_last_error();
  EXPECT_EQ(script.frees.load(), 1);

  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;

  sen_config third = nullptr;
  ASSERT_EQ(sen_config_take_from_yaml_string("", &third), SEN_OK);
  sen_kernel accepted = nullptr;
  EXPECT_EQ(sen_kernel_take_new(third, &accepted), SEN_OK) << sen_last_error();
  ASSERT_NE(accepted, nullptr);
  EXPECT_EQ(sen_kernel_release(accepted), SEN_OK);
}

/// @test
/// Verifies a refused take leaves its component attached to no kernel, so a stop asked through its host is refused.
/// The stop is asked only once the component is seen to point at no kernel: through the freed one, it would read freed
/// memory.
TEST_F(SenCKernel, ARefusedTakeLeavesItsComponentAttachedToNoKernel)
{
  std::ignore = takeConfig();
  std::ignore = takeKernel();

  Script& script = newScript();
  sen_config second = nullptr;
  ASSERT_EQ(sen_config_take_from_yaml_string("", &second), SEN_OK);
  const sen_component_desc desc = descriptorFor("in_the_refused_configuration");
  const sen_component_hooks hooks = hooksFor(script);
  sen_component component = nullptr;
  ASSERT_EQ(sen_config_add_component(second, &desc, &hooks, &component), SEN_OK) << sen_last_error();
  components_.push_back(component);

  sen_kernel refused = nullptr;
  ASSERT_EQ(sen_kernel_take_new(second, &refused), SEN_E_STATE);

  ASSERT_EQ(sen::c::impl::toComponentRecord(component)->record(), nullptr)
    << "the component still points at the freed kernel";
  EXPECT_EQ(sen_host_request_stop(hostOf(component), 0), SEN_E_STATE) << sen_last_error();
}

/// @test
/// Verifies the entries that need the kernel in a particular state say so: started twice, joined
/// before it started, stopped before it started, released while it runs.
TEST_F(SenCKernel, TheKernelsEntriesRefuseOutOfState)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("state"), hooksFor(script));
  std::ignore = takeKernel();

  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_E_STATE);
  EXPECT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_E_STATE);

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_start(kernel_), SEN_E_STATE);
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_E_STATE);

  EXPECT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies the entries that wait for or end the kernel are refused from the C library's own thread, the one
/// the start-up and unload hooks are entered on. Without the refusal the join would wait for its own thread
/// and never return.
TEST_F(SenCKernel, TheKernelsBlockingEntriesAreRefusedFromTheKernelsOwnThread)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("own_thread"), hooksFor(script));
  std::ignore = takeKernel();
  script.kernelForLoad = kernel_;

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();

  EXPECT_EQ(script.loads.load(), 1) << "the load hook never ran, so nothing was asked from that thread";
  EXPECT_EQ(script.joinFromLoadStatus.load(), SEN_E_WRONG_THREAD);
  EXPECT_EQ(script.releaseFromLoadStatus.load(), SEN_E_WRONG_THREAD);

  EXPECT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies the entries that neither wait for the kernel nor end it stay legal on the C library's own thread:
/// the start answers out of state because this kernel is already running, and the counts are served.
TEST_F(SenCKernel, TheKernelsOtherEntriesStayLegalOnTheKernelsOwnThread)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("legal_own_thread"), hooksFor(script));
  std::ignore = takeKernel();
  script.kernelForLegalEntries = kernel_;

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();

  EXPECT_EQ(script.loads.load(), 1) << "the load hook never ran, so nothing was asked from that thread";
  EXPECT_EQ(script.startFromLoadStatus.load(), SEN_E_STATE);
  EXPECT_EQ(script.countsFromLoadStatus.load(), SEN_OK);

  EXPECT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies a release asked for from inside the join is refused. user_free runs on the joining thread,
/// after the wait and before the join returns, so it is inside the window where a release served would
/// free the kernel under its own caller.
TEST_F(SenCKernel, AReleaseFromInsideTheJoinIsRefusedWhileThatJoinIsStillRunning)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("freeing"), hooksFor(script));
  std::ignore = takeKernel();
  script.kernelForFree = kernel_;

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();

  EXPECT_EQ(script.frees.load(), 1) << "user_free never ran, so nothing was asked from inside the join";
  EXPECT_EQ(script.releaseFromFreeStatus.load(), SEN_E_STATE);

  // Once the join has returned, the release answers OK. Asked only after a refusal: a release served from
  // user_free has already freed this kernel, and asking again would end the process before the failure above
  // is reported.
  if (script.releaseFromFreeStatus.load() == SEN_E_STATE)
  {
    EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  }
  kernel_ = nullptr;
}

/// @test
/// Verifies the first stop asked for gives the exit code: of two asked in the load hook, before Sen runs and so dropped
/// by it, the first one's code ends the run once Sen takes the stop.
TEST_F(SenCKernel, TheFirstOfTwoStopsAskedBeforeTheKernelRunsGivesTheExitCode)
{
  Script& script = newScript();
  script.stopTwiceFromLoad = true;
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("stops_twice"), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  EXPECT_EQ(script.firstStopFromLoadStatus.load(), SEN_OK) << "the first stop was not asked";
  EXPECT_EQ(script.secondStopFromLoadStatus.load(), SEN_OK) << "the second stop was not asked";

  auto joined = joinElsewhere(kernel_);
  ASSERT_EQ(joined.wait_for(std::chrono::seconds(10) * SEN_TEST_SLOWDOWN), std::future_status::ready)
    << "the stops never reached the kernel";
  const JoinAnswer answer = joined.get();
  EXPECT_EQ(answer.status, SEN_OK);
  EXPECT_EQ(answer.exitCode, 3) << "a later stop's code overtook the first one's";
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies a stop asked for in the instant after the start still stops the kernel. Sen ignores a
/// stop asked for before it marks itself running, and the start can return inside that window.
TEST_F(SenCKernel, AStopAskedForImmediatelyAfterTheStartStillStops)
{
  for (int attempt = 0; attempt < 20; ++attempt)
  {
    Script& script = newScript();
    // The configuration, the kernel and the component are the fixture's, so a failed assertion leaves their release
    // to the teardown.
    std::ignore = takeConfig("");
    sen_component component = add(descriptorFor("racer", oneMillisecond), hooksFor(script));
    std::ignore = takeKernel();
    ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
    ASSERT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK) << sen_last_error();

    // The join is given its own thread so that a stop that never took fails the test and does not hang the suite.
    auto joined = joinElsewhere(kernel_);
    ASSERT_EQ(joined.wait_for(std::chrono::seconds(10) * SEN_TEST_SLOWDOWN), std::future_status::ready)
      << "attempt " << attempt << ": the stop never reached the kernel";
    EXPECT_EQ(joined.get().status, SEN_OK);

    ASSERT_EQ(sen_kernel_release(kernel_), SEN_OK) << "attempt " << attempt << ": " << sen_last_error();
    kernel_ = nullptr;
    ASSERT_EQ(sen_component_release(component), SEN_OK) << "attempt " << attempt << ": " << sen_last_error();
    components_.clear();
  }
}

/// @test
/// Verifies a start-up hook that fails carries its component, its phase and its own message out of
/// the start, and that the same component with the hook answering well starts.
TEST_F(SenCKernel, AFailingStartUpHookFailsTheStartWithItsMessage)
{
  Script& script = newScript();
  script.loadAnswer = SEN_E_REFUSED;
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("bad_load"), hooksFor(script));
  std::ignore = takeKernel();

  EXPECT_EQ(sen_kernel_start(kernel_), SEN_E_INTERNAL);
  const std::string message = sen_last_error();
  EXPECT_NE(message.find("bad_load"), std::string::npos) << message;
  EXPECT_NE(message.find("load"), std::string::npos) << message;
  EXPECT_NE(message.find("told to fail"), std::string::npos) << message;

  // After a failed start the kernel is still the caller's to join and release, and a join answers at once:
  // there was no run to wait for.
  int32_t exitCode = -1;
  EXPECT_EQ(sen_kernel_join(kernel_, &exitCode), SEN_OK) << sen_last_error();
  EXPECT_EQ(exitCode, 1) << "a start that failed answers as a component that failed";
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
  EXPECT_EQ(script.cycles.load(), 0);
}

/// @test
/// Verifies a failure reported through the entry from preload fails the start with that text, though the hook answered
/// SEN_OK.
TEST_F(SenCKernel, AFailureReportedFromAStartUpHookFailsTheStartWithItsText)
{
  Script& script = newScript();
  script.failureFromPreload = "the model could not be found";
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("reports_in_preload"), hooksFor(script));
  std::ignore = takeKernel();

  EXPECT_EQ(sen_kernel_start(kernel_), SEN_E_INTERNAL);
  const std::string message = sen_last_error();
  EXPECT_NE(message.find("reports_in_preload"), std::string::npos) << message;
  EXPECT_NE(message.find("preload"), std::string::npos) << message;
  EXPECT_NE(message.find("the model could not be found"), std::string::npos) << message;
  EXPECT_EQ(script.preloads.load(), 1);
  EXPECT_EQ(script.loads.load(), 0) << "the start-up stopped at the phase that reported";
  EXPECT_EQ(script.cycles.load(), 0);

  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies a failure reported from a thread the component started fails the start with that text. The hook does not
/// synchronise with that thread, so only the library orders the text before the kernel reads it. A text written
/// outside the library's lock fails it only in a thread sanitizer build with SEN_BINDINGS_SANITIZED_TESTS on.
TEST_F(SenCKernel, AFailureReportedFromAnotherThreadDuringStartUpFailsTheStartWithItsText)
{
  Script& script = newScript();
  script.failureFromPreload = "reported from a thread the component started";
  script.reportFromAnotherThread = true;
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("reports_from_a_thread"), hooksFor(script));
  std::ignore = takeKernel();

  EXPECT_EQ(sen_kernel_start(kernel_), SEN_E_INTERNAL);
  const std::string message = sen_last_error();
  if (script.reporter.joinable())
  {
    script.reporter.join();
  }
  EXPECT_FALSE(script.reporterLate.load()) << "the reporting thread did not report within the hook's wait";
  EXPECT_NE(message.find("reported from a thread the component started"), std::string::npos) << message;

  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies a component that comes up while a failed start-up is being shut down fails the start with the failing
/// component's text, and the join answers exit code 1. Its run_starting returns only once the shutdown has asked it to
/// stop, after a C++ component in a later group failed its load.
TEST_F(SenCKernel, AComponentThatComesUpDuringAFailedStartsShutdownFailsTheStart)
{
  Script& script = newScript();
  script.runStartingAwaitsStop = true;
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("up_during_the_shutdown"), hooksFor(script));
  addCpp(std::make_unique<FailsItsLoad>("the C++ load was told to fail"), "fails_its_load", 3U);
  std::ignore = takeKernel();

  EXPECT_EQ(sen_kernel_start(kernel_), SEN_E_INTERNAL);
  const std::string message = sen_last_error();
  EXPECT_NE(message.find("fails_its_load"), std::string::npos) << message;
  EXPECT_NE(message.find("the C++ load was told to fail"), std::string::npos) << message;
  EXPECT_EQ(script.stopSeenInRunStarting.load(), 1) << "run_starting returned before the shutdown asked it to stop";

  int32_t exitCode = -1;
  EXPECT_EQ(sen_kernel_join(kernel_, &exitCode), SEN_OK) << sen_last_error();
  EXPECT_EQ(exitCode, 1);
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies a component that comes up after a failed start-up was recorded, and before its own stop, fails the start
/// with the failing component's text. A C++ component ahead of it in its group holds the shutdown once its own stop
/// arrives, and the component's run_starting returns only then, so it comes up between the two stops.
TEST_F(SenCKernel, AComponentThatComesUpAfterAFailedStartUpAndBeforeItsStopFailsTheStart)
{
  std::ignore = takeConfig();
  // A C++ component enters the configuration here and the library's own at the take, so the holder is the first of
  // its group that the shutdown stops.
  HoldsTheShutdown& holder = addCpp(std::make_unique<HoldsTheShutdown>(), "holds_the_shutdown", 2U);
  addCpp(std::make_unique<FailsItsLoad>("the C++ load was told to fail"), "fails_its_load", 3U);
  Script& script = newScript();
  script.runStartingAwaitsFlag = &holder.stopArrived();
  std::ignore = add(descriptorFor("up_between_the_stops"), hooksFor(script));
  std::ignore = takeKernel();
  holder.watch(*sen::c::impl::toRecord(kernel_));

  const sen_status started = sen_kernel_start(kernel_);
  const std::string message = sen_last_error();
  holder.startReturned();

  EXPECT_EQ(started, SEN_E_INTERNAL);
  EXPECT_NE(message.find("fails_its_load"), std::string::npos) << message;
  EXPECT_TRUE(script.runStartingSawTheFlag.load()) << "run_starting returned before the shutdown began";
  EXPECT_EQ(script.stopSeenInRunStarting.load(), 0) << "the component's own stop came before it came up";

  int32_t exitCode = -1;
  EXPECT_EQ(sen_kernel_join(kernel_, &exitCode), SEN_OK) << sen_last_error();
  EXPECT_EQ(exitCode, 1);
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies a start whose thread cannot be created fails and leaves a kernel that cannot be released until a join, and
/// that the join returns at once with exit code 1, having freed the component's user.
TEST_F(SenCKernel, AStartWhoseThreadCannotBeCreatedJoinsAtOnceWithExitCodeOne)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("never_threaded"), hooksFor(script));
  std::ignore = takeKernel();
  sen::c::impl::KernelRecordTestAccess::failThreadCreation(*sen::c::impl::toRecord(kernel_));

  EXPECT_EQ(sen_kernel_start(kernel_), SEN_E_INTERNAL);
  const std::string message = sen_last_error();
  EXPECT_NE(message.find("could not be created"), std::string::npos) << message;
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_E_STATE) << "released though nothing has joined it";

  // On another thread: a join waiting for the thread that was never made then fails this test, and the suite goes on.
  auto joined = joinElsewhere(kernel_);
  ASSERT_EQ(joined.wait_for(std::chrono::seconds(10) * SEN_TEST_SLOWDOWN), std::future_status::ready)
    << "the join waits for a thread that was never created";
  const JoinAnswer answer = joined.get();
  EXPECT_EQ(answer.status, SEN_OK);
  EXPECT_EQ(answer.exitCode, 1);
  EXPECT_EQ(script.frees.load(), 1);

  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies a source cannot be taken from a load hook: the C library answers STATE and hands out no handle, as sen.h
/// states, though Sen itself allows it there.
TEST_F(SenCKernel, ASourceCannotBeTakenFromALoadHook)
{
  Script& script = newScript();
  script.takeSourceFromLoad = true;
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("source_in_load", oneMillisecond), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);
  EXPECT_EQ(script.loads.load(), 1);
  EXPECT_EQ(script.sourceFromLoadStatus.load(), SEN_E_STATE);
  EXPECT_FALSE(script.sourceFromLoadHandedOut.load()) << "a refusal writes null to its out";
}

/// @test
/// Verifies a component that never entered run is detached by the join and its binding object freed there,
/// once, and that nothing is held after it. The release at the end of run never reaches such a component.
TEST_F(SenCKernel, AComponentThatNeverRanIsDetachedAndFreedAtTheJoin)
{
  Script& script = newScript();
  script.loadAnswer = SEN_E_REFUSED;
  std::ignore = takeConfig();
  sen_component component = add(descriptorFor("never_ran"), hooksFor(script));
  std::ignore = takeKernel();
  EXPECT_EQ(readCounts().held_users, 1U) << "held from the moment it was added";

  EXPECT_EQ(sen_kernel_start(kernel_), SEN_E_INTERNAL);
  sen_timestamp_ns when = 0;
  EXPECT_EQ(sen_host_time(hostOf(component), &when), SEN_E_STATE) << "not released yet: the join releases it";
  EXPECT_EQ(script.frees.load(), 0);

  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_host_time(hostOf(component), &when), SEN_E_DETACHED);
  EXPECT_EQ(script.frees.load(), 1);
  const sen_counts after = readCounts();
  EXPECT_EQ(after.held_users, 0U);
  EXPECT_EQ(after.owned_objects, 0U);
  EXPECT_EQ(after.subscriptions, 0U);
  EXPECT_EQ(after.registrations, 0U);
  EXPECT_EQ(after.pending_calls, 0U);
  EXPECT_EQ(after.mapped_bytes, 0U);

  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
  EXPECT_EQ(sen_component_release(component), SEN_OK) << sen_last_error();
  components_.clear();
  EXPECT_EQ(script.frees.load(), 1) << "freed once, at the join and not again at the release";
}

/// @test
/// Verifies the kernel hooks' user is a held binding object: counted while held, freed once at the join, and
/// freed by the configuration's release when no kernel ever took it.
TEST_F(SenCKernel, TheKernelHooksUserIsFreedOnceAtTheJoinOrWithItsConfiguration)
{
  Script& script = newScript();
  Script& hooksScript = newScript();
  std::ignore = takeConfig();
  sen_kernel_hooks kernelHooks {};
  kernelHooks.size = static_cast<uint32_t>(sizeof(sen_kernel_hooks));
  kernelHooks.user = &hooksScript;
  kernelHooks.user_free = &onScriptFree;
  kernelHooks.thread_starting = &onScriptThreadStarting;
  kernelHooks.thread_ending = &onScriptThreadEnding;
  ASSERT_EQ(sen_config_set_kernel_hooks(config_, &kernelHooks), SEN_OK) << sen_last_error();
  std::ignore = add(descriptorFor("with_kernel_hooks"), hooksFor(script));
  std::ignore = takeKernel();
  EXPECT_EQ(readCounts().held_users, 2U) << "the component's user and the kernel hooks' user";

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK);
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK);
  EXPECT_EQ(hooksScript.threadEndings.load(), 1);
  EXPECT_EQ(hooksScript.frees.load(), 1) << "freed at the join, after the thread hook that could use it";
  EXPECT_EQ(readCounts().held_users, 0U);
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
  EXPECT_EQ(hooksScript.frees.load(), 1) << "and not again at the release";

  Script& untaken = newScript();
  std::ignore = takeConfig();
  kernelHooks.user = &untaken;
  ASSERT_EQ(sen_config_set_kernel_hooks(config_, &kernelHooks), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_config_release(config_), SEN_OK) << sen_last_error();
  config_ = nullptr;
  EXPECT_EQ(untaken.frees.load(), 1) << "a configuration no kernel took frees it";
}

/// @test
/// Verifies the init pass repeats while it answers that it is not done, and that a null init hook
/// counts as done: a component that declares no pass is not asked for one.
TEST_F(SenCKernel, InitRepeatsUntilItIsDoneAndANullInitIsDone)
{
  Script& script = newScript();
  script.initNotDoneTimes = 3;
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("slow_init"), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  EXPECT_EQ(script.inits.load(), 4);
  EXPECT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK);
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK);
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK);
  kernel_ = nullptr;

  Script& quiet = newScript();
  sen_component_hooks hooks = hooksFor(quiet);
  hooks.init = nullptr;
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("no_init"), hooks);
  std::ignore = takeKernel();

  EXPECT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  EXPECT_EQ(quiet.inits.load(), 0);
  EXPECT_EQ(quiet.runStartings.load(), 1);
}

/// @test
/// Verifies an init pass that fails fails the start, so a component that cannot initialise never
/// reaches its run.
TEST_F(SenCKernel, AFailingInitPassFailsTheStart)
{
  Script& script = newScript();
  script.initAnswer = SEN_PASS_FAILED;
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("bad_init"), hooksFor(script));
  std::ignore = takeKernel();

  EXPECT_EQ(sen_kernel_start(kernel_), SEN_E_INTERNAL);
  EXPECT_EQ(script.runStartings.load(), 0);
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();
}

/// @test
/// Verifies a failure reported from a cycle stops the kernel with exit code 1 and skips the hooks
/// that come after it.
TEST_F(SenCKernel, AFailureReportedFromACycleStopsTheKernelAndSkipsWhatFollows)
{
  Script& script = newScript();
  script.failureFromCycle = "the model went out of range";
  std::ignore = takeConfig();
  std::ignore = add(descriptorFor("failing", oneMillisecond), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();

  auto joined = joinElsewhere(kernel_);
  ASSERT_EQ(joined.wait_for(std::chrono::seconds(10) * SEN_TEST_SLOWDOWN), std::future_status::ready)
    << "a reported failure did not stop the kernel";
  const JoinAnswer answer = joined.get();
  EXPECT_EQ(answer.status, SEN_OK);

  EXPECT_EQ(answer.exitCode, 1);
  EXPECT_EQ(script.runEndeds.load(), 0);
  EXPECT_EQ(script.unloads.load(), 0);
}

/// @test
/// Verifies a failure reported for a component between its init and its run stops the kernel with exit code 1 once
/// that run begins, and skips the component's cycles, run_ended and unload. The report comes from the init
/// of a component added after it to the same group, which Sen initialises after it.
TEST_F(SenCKernel, AFailureReportedBetweenInitAndRunStopsTheKernelWhenTheRunBegins)
{
  Script& failing = newScript();
  Script& reporter = newScript();
  reporter.failureForOther = "reported between its init and its run";
  std::ignore = takeConfig();
  reporter.otherToFail = add(descriptorFor("fails_before_its_run", oneMillisecond), hooksFor(failing));
  std::ignore = add(descriptorFor("reports_from_init", oneMillisecond), hooksFor(reporter));
  std::ignore = takeKernel();

  // A report made before the failing component's init would fail the start-up instead.
  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();

  auto joined = joinElsewhere(kernel_);
  ASSERT_EQ(joined.wait_for(std::chrono::seconds(10) * SEN_TEST_SLOWDOWN), std::future_status::ready)
    << "the reported failure did not stop the kernel";
  const JoinAnswer answer = joined.get();
  EXPECT_EQ(answer.status, SEN_OK);
  EXPECT_EQ(answer.exitCode, 1);
  EXPECT_EQ(failing.cycles.load(), 0);
  EXPECT_EQ(failing.runEndeds.load(), 0);
  EXPECT_EQ(failing.unloads.load(), 0);
}

/// @test
/// Verifies a failure reported from another thread while the kernel is released, which a component's handle outlives,
/// reaches a whole kernel or none: the report and the release both answer OK.
TEST_F(SenCKernel, AFailureReportedFromAnotherThreadWhileItsKernelIsReleasedReachesAWholeKernelOrNone)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  sen_component component = add(descriptorFor("reporter", oneMillisecond), hooksFor(script));
  std::ignore = takeKernel();
  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();

  std::atomic<bool> go {false};
  std::atomic<sen_status> reported {SEN_E_INTERNAL};
  std::thread reporter(
    [&]
    {
      while (!go.load())
      {
        std::this_thread::yield();
      }
      reported.store(sen_component_report_failure(component, "reported while its kernel is released"));
    });
  go.store(true);
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
  reporter.join();
  EXPECT_EQ(reported.load(), SEN_OK);
}

/// @test
/// Verifies a failure report that succeeds clears this thread's message, as every successful entry does, so an older
/// message is not read as the report's.
TEST_F(SenCKernel, AFailureReportThatSucceedsClearsTheLastError)
{
  std::ignore = takeConfig();
  sen_component component = add(descriptorFor("reports_once"), hooksFor(newScript()));
  sen_set_last_error("a message from before the report");
  EXPECT_EQ(sen_component_report_failure(component, "reported before any kernel"), SEN_OK);
  EXPECT_STREQ(sen_last_error(), "");
}

/// @test
/// Verifies a stop asked with exit code 0 right after a failure is reported between a component's init and its run
/// leaves the exit code at 1: the failure's stop is the first asked, as in Sen. Both come from the init of a
/// component added after the failing one to the same group, before Sen runs.
TEST_F(SenCKernel, AStopAskedRightAfterAFailureReportedBetweenInitAndRunLeavesExitCodeOne)
{
  Script& failing = newScript();
  Script& reporter = newScript();
  reporter.failureForOther = "reported between its init and its run";
  reporter.stopAfterReportingOther = true;
  std::ignore = takeConfig();
  reporter.otherToFail = add(descriptorFor("fails_before_its_run", oneMillisecond), hooksFor(failing));
  std::ignore = add(descriptorFor("reports_then_stops", oneMillisecond), hooksFor(reporter));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  EXPECT_EQ(reporter.stopAfterReportStatus.load(), SEN_OK) << "the stop after the report was not asked";

  auto joined = joinElsewhere(kernel_);
  ASSERT_EQ(joined.wait_for(std::chrono::seconds(10) * SEN_TEST_SLOWDOWN), std::future_status::ready)
    << "the kernel did not stop";
  const JoinAnswer answer = joined.get();
  EXPECT_EQ(answer.status, SEN_OK);
  EXPECT_EQ(answer.exitCode, 1) << "the stop asked after the failure set the exit code";
  EXPECT_EQ(failing.cycles.load(), 0);
}

/// @test
/// Verifies the component's release is safe to run again, and safe on a thread that is not the runner when the
/// component made nothing: several paths reach a component's release, the join's among them.
TEST_F(SenCKernel, TheReleaseIsSafeToRepeatAndOffTheRunnerWhenNothingWasMade)
{
  const auto heldCounts = []
  {
    const auto& counts = sen::c::impl::counts();
    return std::vector<uint64_t> {counts.ownedObjects.load(),
                                  counts.subscriptions.load(),
                                  counts.registrations.load(),
                                  counts.pendingCalls.load(),
                                  counts.mappedBytes.load(),
                                  counts.detachedHandles.load()};
  };

  // Never given to a kernel: released twice from this thread, which is no runner.
  Script& idleScript = newScript();
  std::ignore = takeConfig();
  sen_component idle = add(descriptorFor("idle"), hooksFor(idleScript));
  const auto before = heldCounts();
  sen::c::impl::toComponentRecord(idle)->releaseHandles();
  sen::c::impl::toComponentRecord(idle)->releaseHandles();
  EXPECT_EQ(heldCounts(), before);
  ASSERT_EQ(sen_config_release(config_), SEN_OK) << sen_last_error();
  config_ = nullptr;

  // Ran and joined: its release ran at the run's end, and running it again changes nothing.
  Script& ranScript = newScript();
  std::ignore = takeConfig();
  sen_component ran = add(descriptorFor("ran"), hooksFor(ranScript));
  std::ignore = takeKernel();
  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK);
  ASSERT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();
  const auto after = heldCounts();
  sen::c::impl::toComponentRecord(ran)->releaseHandles();
  sen::c::impl::toComponentRecord(ran)->releaseHandles();
  EXPECT_EQ(heldCounts(), after);
}

/// @test
/// Verifies the kernel's thread hooks bracket the start-up thread: the first fires before any
/// component hook and the last fires once, after the kernel's thread has finished.
TEST_F(SenCKernel, TheKernelThreadHooksBracketTheStartUpThread)
{
  Script& script = newScript();
  std::ignore = takeConfig();

  sen_kernel_hooks kernelHooks {};
  kernelHooks.size = static_cast<uint32_t>(sizeof(sen_kernel_hooks));
  kernelHooks.user = &script;
  kernelHooks.thread_starting = &onScriptThreadStarting;
  kernelHooks.thread_ending = &onScriptThreadEnding;
  ASSERT_EQ(sen_config_set_kernel_hooks(config_, &kernelHooks), SEN_OK) << sen_last_error();

  std::ignore = add(descriptorFor("bracketed"), hooksFor(script));
  std::ignore = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  EXPECT_EQ(script.threadStartings.load(), 1) << "the thread hook did not run before the component's preload";
  EXPECT_EQ(script.threadEndings.load(), 0);

  EXPECT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK);
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK);
  EXPECT_EQ(script.threadEndings.load(), 1);
  EXPECT_TRUE(script.threadHookSawNoComponent.load()) << "a kernel hook has no component in scope";
}

}  // namespace
