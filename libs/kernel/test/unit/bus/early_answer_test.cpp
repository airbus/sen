// === early_answer_test.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "../support/memory_network.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/object_source.h"
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>
#include <tuple>
#include <utility>

namespace
{

constexpr uint32_t ownerProcess = 1U;
constexpr uint32_t callerProcess = 2U;

class Published final: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(Published)

public:
  using MyClassBase::MyClassBase;
  ~Published() override = default;
};

void addComponent(sen::kernel::KernelConfig& config, sen::kernel::Component& component, const char* name)
{
  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.component.instance = &component;
  toLoad.component.info.name = name;
  toLoad.config.group = 2;
  config.addToLoad(std::move(toLoad));
}

/// Steps the kernel until the condition holds. Messages between the kernels are handled on other threads.
template <typename Condition>
[[nodiscard]] bool stepUntil(sen::kernel::TestKernel& kernel, Condition&& condition)
{
  constexpr int maxSteps = 5000;
  for (int i = 0; i < maxSteps && !condition(); ++i)
  {
    kernel.step();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return condition();
}

}  // namespace

/// @test
/// The answer to a call reaches the caller also when it is back before the call has been sent to the end.
/// @requirements(SEN-351)
TEST(EarlyAnswer, reachesTheCaller)
{
  sen::kernel::test::MemoryNetwork network;

  std::shared_ptr<sen::ObjectSource> ownerBus;
  sen::kernel::TestComponent owner;
  owner.onRun(
    [&](auto& api)
    {
      ownerBus = api.getSource("session.bus");
      ownerBus->add(std::make_shared<Published>("north", sen::VarMap {}));
      return api.execLoop(std::chrono::milliseconds(10), []() {});
    });
  owner.onUnload(
    [&](auto&& /*api*/)
    {
      ownerBus.reset();
      return sen::kernel::done();
    });

  std::shared_ptr<sen::Subscription<test::MyClassInterface>> objects;
  std::atomic<bool> found {false};
  std::atomic<bool> calling {false};
  std::atomic<bool> answered {false};
  sen::kernel::TestComponent caller;
  caller.onInit(
    [](sen::kernel::InitApi&& api)
    {
      api.getTypes().add(test::MyClassInterface::meta());
      return sen::kernel::done();
    });
  caller.onRun(
    [&](auto& api)
    {
      objects = api.template selectAllFrom<test::MyClassInterface>("session.bus");
      return api.execLoop(std::chrono::milliseconds(10),
                          [&, queue = api.getWorkQueue()]()
                          {
                            found = !objects->list.getObjects().empty();
                            if (found && calling.exchange(false))
                            {
                              auto& object = (*objects->list.getObjects().begin())->asObject();
                              object.invokeUntyped(object.getClass()->searchMethodByName("getProp"),
                                                   {},
                                                   {queue, [&](const auto& result) { answered = result.isOk(); }});
                            }
                          });
    });
  caller.onUnload(
    [&](auto&& /*api*/)
    {
      objects.reset();
      return sen::kernel::done();
    });

  sen::kernel::test::MemoryNetwork::Connector ownerConnector(network, ownerProcess);
  sen::kernel::KernelConfig ownerConfig;
  addComponent(ownerConfig, ownerConnector, "network");
  addComponent(ownerConfig, owner, "owner");
  sen::kernel::TestKernel ownerKernel(std::move(ownerConfig));

  sen::kernel::test::MemoryNetwork::Connector callerConnector(network, callerProcess);
  sen::kernel::KernelConfig callerConfig;
  addComponent(callerConfig, callerConnector, "network");
  addComponent(callerConfig, caller, "caller");
  sen::kernel::TestKernel callerKernel(std::move(callerConfig));

  std::atomic<bool> done {false};
  std::thread ownerSteps([&]() { std::ignore = stepUntil(ownerKernel, [&]() { return done.load(); }); });
  EXPECT_TRUE(stepUntil(callerKernel, [&]() { return found.load(); }));

  // the owner goes on while the call is being sent
  network.slowDownSending(callerProcess, std::chrono::milliseconds(200));
  calling = true;
  EXPECT_TRUE(stepUntil(callerKernel, [&]() { return answered.load(); }));

  done = true;
  ownerSteps.join();
}
