// === multicast_socket_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "multicast_beamer.h"
#include "sen/core/base/duration.h"
#include "sen/core/meta/var.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"
#include "stl/configuration.stl.h"
#include "util.h"

#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/multicast.hpp>
#include <asio/ip/udp.hpp>
#include <gtest/gtest.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/null_sink.h>

#include <chrono>
#include <cstddef>
#include <exception>
#include <future>
#include <memory>
#include <string>
#include <utility>

namespace sen::components::ether
{
namespace
{

/// @test
/// The configuration value reaches the actual socket, including both ends of the TTL range.
TEST(MulticastSocketTest, ConfiguredTtlIsApplied)
{
  for (const int ttl: {0, 5, 255})
  {
    Configuration config {};
    VariantTraits<Configuration>::variantToValue(VarMap {{"multicastTtl", ttl}}, config);
    ASSERT_TRUE(config.multicastTtl.has_value());

    asio::io_context io;
    asio::ip::udp::socket socket(io);
    const asio::ip::udp::endpoint endpoint(asio::ip::make_address_v4("239.255.0.44"), 0);
    auto sink = std::make_shared<spdlog::sinks::null_sink_mt>();
    spdlog::logger logger("multicast_socket_test", sink);
    ASSERT_NO_THROW(configureMulticastSocket(socket, endpoint, {}, config, &logger));

    asio::ip::multicast::hops actual;
    socket.get_option(actual);
    EXPECT_EQ(actual.value(), ttl);
  }
}

/// @test
/// An omitted TTL is set to 1.
TEST(MulticastSocketTest, OmittedTtlDefaultsToOne)
{
  Configuration config {};
  VariantTraits<Configuration>::variantToValue(VarMap {}, config);
  ASSERT_FALSE(config.multicastTtl.has_value());

  asio::io_context io;
  asio::ip::udp::socket socket(io);
  const asio::ip::udp::endpoint endpoint(asio::ip::make_address_v4("239.255.0.44"), 0);
  auto sink = std::make_shared<spdlog::sinks::null_sink_mt>();
  spdlog::logger logger("multicast_socket_test", sink);
  ASSERT_NO_THROW(configureMulticastSocket(socket, endpoint, {}, config, &logger));

  asio::ip::multicast::hops actual;
  socket.get_option(actual);
  EXPECT_EQ(actual.value(), 1);
}

/// The result of running a beamer whose beams all fail.
struct FailedBeams
{
  bool wentOn = false;  ///< no error came out of the network loop
  std::size_t handlersRun = 0U;
  std::string error;
};

/// Sends beams to port 0, where every send fails, for 300 ms. The beamer needs a running component.
FailedBeams runBeamerThatCannotSend()
{
  Configuration config {};
  VariantTraits<Configuration>::variantToValue(VarMap {}, config);
  MulticastDiscovery discovery {};
  discovery.beamPeriod = Duration(std::chrono::milliseconds(10));
  discovery.mcastGroup = "239.255.0.44";
  discovery.port = 0U;
  config.discovery = discovery;

  FailedBeams result;
  std::promise<void> finished;
  auto done = finished.get_future();

  kernel::TestComponent component;
  component.onRun(
    [&](kernel::RunApi& api)
    {
      try
      {
        asio::io_context io;
        MulticastBeamer beamer(io, config);
        beamer.startBeaming("multicastBeamerTest", {});
        beamer.start(api);
        result.handlersRun = io.run_for(std::chrono::milliseconds(300));
        result.wentOn = true;
      }
      catch (const std::exception& error)
      {
        result.error = error.what();
      }
      finished.set_value();
      return api.execLoop(Duration(std::chrono::milliseconds(10)), []() {});
    });

  kernel::KernelConfig kernelConfig;
  auto params = kernelConfig.getParams();
  params.crashReportDisabled = true;
  kernelConfig.setParams(std::move(params));

  kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.component.instance = &component;
  toLoad.component.info.name = "multicast-beamer-test";
  toLoad.config.group = 2U;
  kernelConfig.addToLoad(std::move(toLoad));

  int runResult = -1;
  auto status = std::future_status::timeout;
  {
    kernel::Kernel testKernel(std::move(kernelConfig));
    runResult = testKernel.run(kernel::KernelBlockMode::doNotBlock);
    status = done.wait_for(std::chrono::seconds(10));
    testKernel.requestStop();
  }  // the component has ended, so the result can be read
  EXPECT_EQ(runResult, 0);
  EXPECT_EQ(status, std::future_status::ready);
  return result;
}

/// @test
/// A beam that cannot be sent does not end the program, and the next ones are still tried.
TEST(MulticastBeamer, GoesOnWhenItsBeamsCannotBeSent)
{
  const auto result = runBeamerThatCannotSend();
  EXPECT_TRUE(result.wentOn) << result.error;
  // some 30 waits and 30 sends run in 300 ms; the waits alone stay below 40
  EXPECT_GT(result.handlersRun, 40U);
}

}  // namespace
}  // namespace sen::components::ether
