// === multicast_socket_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "multicast_beamer.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/var.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"
#include "stl/configuration.stl.h"
#include "util.h"

#include <asio/buffer.hpp>
#include <asio/error.hpp>
#include <asio/error_code.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/multicast.hpp>
#include <asio/ip/udp.hpp>
#include <asio/socket_base.hpp>
#include <gtest/gtest.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/null_sink.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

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

/// @test
/// A socket that reads ether's data is given more receive room than a fresh socket has.
TEST(MulticastSocketTest, AReadingSocketGetsMoreReceiveRoom)
{
  asio::io_context io;
  asio::ip::udp::socket fresh(io, asio::ip::udp::v4());
  asio::socket_base::receive_buffer_size stock;
  fresh.get_option(stock);
  if (stock.value() >= askedReceiveRoom)
  {
    GTEST_SKIP() << "a fresh socket already has " << stock.value() << " bytes of receive room";
  }

  asio::ip::udp::socket socket(io, asio::ip::udp::v4());
  auto sink = std::make_shared<spdlog::sinks::null_sink_mt>();
  spdlog::logger logger("multicast_socket_test", sink);
  askForSocketRoom(socket, &logger);

  asio::socket_base::receive_buffer_size given;
  socket.get_option(given);
  EXPECT_GT(given.value(), stock.value());
}

/// @test
/// A socket that sends ether's data can send the largest datagram, also where the system starts it with the
/// 9,216 bytes of send room a stock macOS gives.
TEST(MulticastSocketTest, ASendingSocketHasRoomForTheLargestDatagram)
{
  constexpr int stockMacSendRoom = 9216;
  constexpr int largestDatagram = 65507;

  asio::io_context io;
  asio::ip::udp::socket socket(io, asio::ip::udp::v4());
  socket.set_option(asio::socket_base::send_buffer_size(stockMacSendRoom));
  auto sink = std::make_shared<spdlog::sinks::null_sink_mt>();
  spdlog::logger logger("multicast_socket_test", sink);
  askForSocketRoom(socket, &logger);

  asio::socket_base::send_buffer_size given;
  socket.get_option(given);
  EXPECT_GE(given.value(), largestDatagram);

  asio::ip::udp::socket receiver(io, asio::ip::udp::endpoint(asio::ip::address_v4::loopback(), 0));
  const std::vector<uint8_t> datagram(largestDatagram);
  asio::error_code error;
  std::ignore = socket.send_to(asio::buffer(datagram), receiver.local_endpoint(), 0, error);
  EXPECT_FALSE(error) << error.message();
}

#ifdef __linux__
/// A bus datagram: the sender's process id, the payload size, the payload.
std::vector<uint8_t> makeBusDatagram(uint32_t processId, uint32_t payload)
{
  std::vector<uint8_t> datagram;
  ResizableBufferWriter writer(datagram);
  OutputStream out(writer);
  out.writeUInt32(processId);
  out.writeUInt32(4U);
  out.writeUInt32(payload);
  return datagram;
}
#endif

/// @test
/// The system drops our own datagrams and those too short, and the socket reads the others in order.
/// @requirements(SEN-909)
TEST(MulticastSocketTest, OwnDatagramsAreDroppedBeforeTheyAreRead)
{
#ifndef __linux__
  GTEST_SKIP() << "the system drops our own datagrams only on Linux";
#else
  asio::io_context io;
  asio::ip::udp::socket receiver(io, asio::ip::udp::endpoint(asio::ip::address_v4::loopback(), 0));
  asio::ip::udp::socket sender(io, asio::ip::udp::endpoint(asio::ip::address_v4::loopback(), 0));
  auto sink = std::make_shared<spdlog::sinks::null_sink_mt>();
  spdlog::logger logger("multicast_socket_test", sink);

  constexpr uint32_t ourId = 0x11223344U;
  constexpr uint32_t otherId = 0x11223345U;
  ASSERT_TRUE(dropOwnDatagrams(receiver, ourId, &logger));

  const std::array<uint8_t, 2> tooShort {0x44U, 0x33U};
  const auto to = receiver.local_endpoint();
  sender.send_to(asio::buffer(makeBusDatagram(ourId, 1U)), to);
  sender.send_to(asio::buffer(tooShort), to);
  sender.send_to(asio::buffer(makeBusDatagram(otherId, 2U)), to);
  sender.send_to(asio::buffer(makeBusDatagram(ourId, 3U)), to);
  sender.send_to(asio::buffer(makeBusDatagram(otherId, 4U)), to);

  // the last one sent must arrive, so all kept before it have arrived
  receiver.non_blocking(true);
  std::vector<uint32_t> payloads;
  std::array<uint8_t, 64> buffer {};
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while ((payloads.empty() || payloads.back() != 4U) && std::chrono::steady_clock::now() < deadline)
  {
    asio::error_code error;
    const auto size = receiver.receive(asio::buffer(buffer), 0, error);
    if (error == asio::error::would_block)
    {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      continue;
    }
    ASSERT_FALSE(error) << error.message();
    ASSERT_EQ(size, 12U);

    InputStream in(makeConstSpan(buffer.data(), size));
    uint32_t processId = 0U;
    uint32_t payloadSize = 0U;
    uint32_t payload = 0U;
    in.readUInt32(processId);
    in.readUInt32(payloadSize);
    in.readUInt32(payload);
    EXPECT_EQ(processId, otherId);
    payloads.push_back(payload);
  }

  EXPECT_EQ(payloads, (std::vector<uint32_t> {2U, 4U}));
#endif
}

/// @test
/// A refused filter throws nothing and leaves the socket as it was.
/// @requirements(SEN-909)
TEST(MulticastSocketTest, ARefusedFilterChangesNothing)
{
  asio::io_context io;
  asio::ip::udp::socket socket(io);
  auto sink = std::make_shared<spdlog::sinks::null_sink_mt>();
  spdlog::logger logger("multicast_socket_test", sink);

  EXPECT_FALSE(dropOwnDatagrams(socket, 1U, &logger));
  EXPECT_FALSE(socket.is_open());
}

}  // namespace
}  // namespace sen::components::ether
