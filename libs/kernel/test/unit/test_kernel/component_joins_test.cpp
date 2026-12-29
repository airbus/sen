// === component_joins_test.cpp ========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"

// generated
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{

constexpr std::size_t queryCount = 256U;

/// One component makes its queries while another joins the bus with one object. Returns how many of them hold it.
[[nodiscard]] std::size_t queriesThatFindTheObject()
{
  std::atomic<std::size_t> made {0U};
  std::size_t found = 0U;

  sen::kernel::TestComponent asking;
  asking.onRun(
    [&](sen::kernel::RunApi& api)
    {
      std::vector<std::shared_ptr<sen::Subscription<test::MyClassInterface>>> subscriptions;
      for (std::size_t i = 0U; i < queryCount; ++i)
      {
        subscriptions.push_back(api.selectFrom<test::MyClassInterface>(
          "local.bus", "SELECT test.MyClass FROM local.bus WHERE prop <= " + std::to_string(i)));
        ++made;
      }
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            found = 0U;
                            for (const auto& subscription: subscriptions)
                            {
                              found += subscription->list.getObjects().size() == 1U ? 1U : 0U;
                            }
                          });
    });

  sen::kernel::TestComponent joining;
  joining.onRun(
    [&](sen::kernel::RunApi& api)
    {
      while (made < queryCount / 4U)
      {
        std::this_thread::yield();
      }
      const auto bus = api.getSource("local.bus");
      const auto object = std::make_shared<test::MyClassBase>("object");
      bus->add(object);
      auto result = api.execLoop(std::chrono::seconds(1));
      bus->remove(object);
      return result;
    });

  sen::kernel::KernelConfig config;
  const auto load = [&config](sen::kernel::TestComponent& component, const std::string& name)
  {
    sen::kernel::KernelConfig::ComponentToLoad toLoad;
    toLoad.component.instance = &component;
    toLoad.component.info.name = name;
    toLoad.config.group = 2U;
    config.addToLoad(std::move(toLoad));
  };
  load(asking, "asking");
  load(joining, "joining");

  sen::kernel::TestKernel kernel(std::move(config));
  kernel.step(10U);
  return found;
}

}  // namespace

/// @test
/// Every query of a component finds the object of another component that joins the bus while the queries are made.
TEST(ComponentJoins, whileAnotherMakesItsQueries)
{
  for (std::size_t round = 0U; round < 10U; ++round)
  {
    EXPECT_EQ(queriesThatFindTheObject(), queryCount) << "round " << round;
  }
}
