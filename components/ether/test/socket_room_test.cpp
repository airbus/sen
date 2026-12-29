// === socket_room_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "discovery.h"
#include "ether_transport.h"
#include "network_exclusion.h"
#include "network_footprint.h"
#include "util.h"

// sen
#include "sen/core/base/span.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// google test
#include <gtest/gtest.h>

// asio
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/ip/udp.hpp>
#include <asio/socket_base.hpp>

// std
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>

#ifndef _WIN32
#  include <netinet/in.h>
#  include <sys/socket.h>

namespace sen::components::ether
{

namespace
{

/// The receive room of a socket as the system tells it, or -1. Asio tells half of it on Linux.
[[nodiscard]] int receiveRoomOf(int descriptor)
{
  int room = 0;
  socklen_t roomLength = sizeof(room);  // NOLINT(misc-include-cleaner)
  return ::getsockopt(descriptor, SOL_SOCKET, SO_RCVBUF, &room, &roomLength) == 0 ? room : -1;  // NOLINT
}

/// The receive room of this process's UDP socket bound to the port, or -1 if there is none.
[[nodiscard]] int receiveRoomOfUdpSocketOn(uint16_t port)
{
  constexpr int highestDescriptor = 1024;
  for (int descriptor = 0; descriptor < highestDescriptor; ++descriptor)
  {
    sockaddr_in address {};
    socklen_t addressLength = sizeof(address);  // NOLINT(misc-include-cleaner)
    int type = 0;
    socklen_t typeLength = sizeof(type);
    if (::getsockname(descriptor, reinterpret_cast<sockaddr*>(&address), &addressLength) == 0 &&  // NOLINT
        address.sin_family == AF_INET && ntohs(address.sin_port) == port &&
        ::getsockopt(descriptor, SOL_SOCKET, SO_TYPE, &type, &typeLength) == 0 &&  // NOLINT(misc-include-cleaner)
        type == SOCK_DGRAM)
    {
      return receiveRoomOf(descriptor);
    }
  }
  return -1;
}

/// Hands out buffers and ignores what reaches it.
class QuietListener final: public kernel::TransportListener
{
public:
  ByteBufferManager& getBufferManager() override { return bufferManager_; }

  void remoteProcessLost(kernel::ProcessId /*who*/) override {}

  void remoteParticipantJoinedBus(kernel::ParticipantAddr /*addr*/,
                                  const kernel::ProcessInfo& /*processInfo*/,
                                  kernel::BusId /*bus*/,
                                  std::string /*busName*/) override
  {
  }

  void remoteParticipantLeftBus(kernel::ParticipantAddr /*addr*/,
                                kernel::BusId /*bus*/,
                                std::string /*busName*/) override
  {
  }

  void remoteBroadcastMessageReceived(kernel::BusId /*busId*/,
                                      Span<const uint8_t> /*msg*/,
                                      ByteBufferHandle /*buffer*/) override
  {
  }

  void remoteMessageReceived(ObjectOwnerId /*to*/,
                             kernel::BusId /*busId*/,
                             Span<const uint8_t> /*msg*/,
                             ByteBufferHandle /*buffer*/,
                             bool /*ensureNotDropped*/) override
  {
  }

private:
  ByteBufferManager bufferManager_;
};

/// A port that is free on this machine: tests that run side by side cannot share one.
template <typename Protocol>
[[nodiscard]] uint16_t pickFreePort()
{
  asio::io_context io;
  const typename Protocol::socket socket(io, typename Protocol::endpoint(Protocol::v4(), 0U));
  return socket.local_endpoint().port();
}

/// A started transport whose sockets are on ports the tests know.
class SocketRoomTest: public testing::Test
{
protected:
  SocketRoomTest()
    : discovery_(DiscoverySystem::make(config_, io_))
    , runtimeFootprint_(std::make_shared<RuntimeNetworkFootprintState>(config_, exclusions_))
    , transport_(config_,
                 "socketRoomTest",
                 "socketRoomTest",
                 discovery_,
                 kernel::getDefaultTracerFactory()("socketRoomTest"),
                 exclusions_,
                 runtimeFootprint_)
  {
  }

  void SetUp() override
  {
    const asio::ip::udp::socket fresh(io_, asio::ip::udp::v4());
    asio::socket_base::receive_buffer_size stock;
    fresh.get_option(stock);
    if (stock.value() >= askedReceiveRoom)
    {
      GTEST_SKIP() << "a fresh socket already has " << stock.value() << " bytes of receive room";
    }
    transport_.start(&listener_);
  }

  void TearDown() override { transport_.stop(); }

  [[nodiscard]] EtherTransport& getTransport() noexcept { return transport_; }
  [[nodiscard]] asio::io_context& getIo() noexcept { return io_; }
  [[nodiscard]] uint16_t getBusPort() const noexcept { return busPort_; }
  [[nodiscard]] uint16_t getAcceptorPort() const noexcept { return acceptorPort_; }
  [[nodiscard]] uint16_t getProcessPort() const noexcept { return processPort_; }

  /// The receive room of a UDP socket that nothing was asked for.
  [[nodiscard]] int stockReceiveRoom()
  {
    asio::ip::udp::socket fresh(io_, asio::ip::udp::v4());
    return receiveRoomOf(fresh.native_handle());
  }

private:
  [[nodiscard]] Configuration makeConfiguration() const
  {
    Configuration config {};
    config.discovery = TcpDiscovery {};
    config.portConfig = PortConfig {PinnedPort {acceptorPort_}, PinnedPort {processPort_}, Ephemeral {}};
    config.busConfig.multicastDisabled = false;
    config.busConfig.multicastPort = busPort_;
    const auto group = asio::ip::make_address_v4("239.255.0.49").to_bytes();
    for (std::size_t i = 0U; i < group.size(); ++i)
    {
      config.busConfig.multicastRange.at(i) = ByteRange {group.at(i), group.at(i)};
    }
    return config;
  }

  uint16_t busPort_ = pickFreePort<asio::ip::udp>();
  uint16_t acceptorPort_ = pickFreePort<asio::ip::tcp>();
  uint16_t processPort_ = pickFreePort<asio::ip::udp>();
  Configuration config_ = makeConfiguration();
  NetworkExclusions exclusions_;
  asio::io_context io_;
  std::shared_ptr<DiscoverySystem> discovery_;
  std::shared_ptr<RuntimeNetworkFootprintState> runtimeFootprint_;
  QuietListener listener_;
  EtherTransport transport_;
};

}  // namespace

/// @test
/// The socket of a bus is given more receive room than a fresh socket has.
/// @requirements(SEN-909)
TEST_F(SocketRoomTest, ABusGetsMoreReceiveRoom)
{
  getTransport().localParticipantJoinedBus(ObjectOwnerId {2U}, kernel::BusId {7U}, "demo");

  EXPECT_GT(receiveRoomOfUdpSocketOn(getBusPort()), stockReceiveRoom());
}

/// @test
/// The UDP socket for another process is given more receive room than a fresh socket has.
/// @requirements(SEN-365, SEN-908)
TEST_F(SocketRoomTest, AnotherProcessGetsMoreReceiveRoom)
{
  asio::ip::tcp::socket otherProcess(getIo());
  otherProcess.connect({asio::ip::address_v4::loopback(), getAcceptorPort()});

  // The transport opens the socket on its own thread, and binds it once it has asked for the room.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  auto room = receiveRoomOfUdpSocketOn(getProcessPort());
  while (room == -1 && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    room = receiveRoomOfUdpSocketOn(getProcessPort());
  }

  EXPECT_GT(room, stockReceiveRoom());
}

}  // namespace sen::components::ether

#endif
