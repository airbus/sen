// === stop_from_component_thread_test.cpp =============================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/base/duration.h"
#include "sen/core/base/result.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstdint>
#include <future>
#include <initializer_list>
#include <memory>
#include <string>
#include <thread>

namespace sen::kernel
{
namespace
{

/// A component asking the kernel to stop from its own thread, which is what a terminal component does
/// when the user types `exit`.
///
/// On a kernel started with doNotBlock, which is what TestKernel uses and what an embedding application may
/// use, `requestStop` would otherwise run the whole shutdown on the caller's thread. That
/// reaches the calling component's own `stopThread`, which joins the calling thread: EDEADLK, and the
/// join failure went to `toErrorState`, which calls std::terminate. So the ordinary exit path aborted
/// the process, and (because a terminal component has taken the console over) said nothing about it.
///
/// This test would not have failed before the fix. It would have killed the test binary.
/// @test
/// A component calling requestKernelStop from its own run loop stops the kernel without
/// aborting the process.
TEST(StopFromComponentThread, AComponentCanAskToStopWithoutAbortingTheProcess)
{
  TestComponent component;
  std::atomic_bool asked {false};

  component.onRun(
    [&asked](RunApi& api) -> FuncResult
    {
      return api.execLoop(Duration(std::chrono::milliseconds(10)),
                          [&api, &asked]()
                          {
                            if (!asked.exchange(true))
                            {
                              api.requestKernelStop(0);
                            }
                          });
    });

  auto kernel = std::make_unique<TestKernel>(&component);
  kernel->step(5);

  EXPECT_TRUE(asked.load()) << "the component never reached the request, so nothing was exercised";

  // Reaching here at all is the assertion: the process is still alive and the test binary can go on.
  kernel.reset();
  SUCCEED() << "the kernel survived a stop requested from a component thread";
}

/// Runs a kernel with the components in groups of their own, one after the other, and gives its exit code.
int runInGroups(std::initializer_list<TestComponent*> components)
{
  KernelConfig config;
  uint32_t group = 2U;
  for (auto* component: components)
  {
    KernelConfig::ComponentToLoad toLoad;
    toLoad.config.group = group;
    toLoad.component.instance = component;
    toLoad.component.config.group = group;
    toLoad.component.info.name = "component" + std::to_string(group);
    config.addToLoad(toLoad);
    ++group;
  }
  auto params = config.getParams();
  params.bus = "local.kernel";
  config.setParams(params);

  Kernel kernel(config);
  auto ended = std::async(std::launch::async, [&kernel]() { return kernel.run(); });
  const bool hasEnded = ended.wait_for(std::chrono::seconds(10)) == std::future_status::ready;
  EXPECT_TRUE(hasEnded) << "the request was lost";
  if (!hasEnded)
  {
    kernel.requestStop();
  }
  return ended.get();
}

/// @test
/// A component asks the kernel to stop as its first act, while a component of a later group is still
/// starting. The kernel stops with the exit code that was asked for.
TEST(StopFromComponentThread, AComponentCanAskToStopWhileTheOthersStart)
{
  constexpr int exitCode = 3;
  std::promise<void> asked;

  TestComponent first;
  first.onRun(
    [&asked](RunApi& api) -> FuncResult
    {
      api.requestKernelStop(exitCode);
      asked.set_value();
      return api.execLoop(Duration(std::chrono::milliseconds(10)), []() {});
    });

  TestComponent second;
  second.onInit(
    [&asked](InitApi&& /*api*/) -> PassResult
    {
      asked.get_future().wait();
      return done();
    });

  EXPECT_EQ(runInGroups({&first, &second}), exitCode);
}

/// @test
/// A component asks the kernel to stop while the others start, and another one fails after that and before
/// the kernel is up. The exit code is the one of the failure.
TEST(StopFromComponentThread, AFailureCountsMoreThanAStopAskedForBeforeIt)
{
  constexpr int componentFailureExitCode = 70;
  std::promise<void> asked;
  std::promise<void> failing;

  TestComponent first;
  first.onRun(
    [&asked](RunApi& api) -> FuncResult
    {
      api.requestKernelStop(0);
      asked.set_value();
      return api.execLoop(Duration(std::chrono::milliseconds(10)), []() {});
    });

  TestComponent second;
  second.onInit(
    [&asked](InitApi&& /*api*/) -> PassResult
    {
      asked.get_future().wait();
      return done();
    });
  second.onRun(
    [&failing](RunApi& /*api*/) -> FuncResult
    {
      failing.set_value();
      return Err(ExecError {ErrorCategory::runtimeError, "deliberate failure in run"});
    });

  TestComponent third;
  third.onInit(
    [&failing](InitApi&& /*api*/) -> PassResult
    {
      failing.get_future().wait();
      // the failure is noted a moment after the component has returned
      std::this_thread::sleep_for(std::chrono::milliseconds(500));
      return done();
    });

  EXPECT_EQ(runInGroups({&first, &second, &third}), componentFailureExitCode);
}

}  // namespace
}  // namespace sen::kernel
