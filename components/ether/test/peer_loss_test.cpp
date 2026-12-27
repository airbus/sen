// === peer_loss_test.cpp ==============================================================================================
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

// generated code
#include "stl/configuration.stl.h"
#include "stl/discovery.stl.h"
#include "stl/runtime.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"
#include "stl/sen/kernel/network_footprint.stl.h"

// sen
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// google test
#include <gtest/gtest.h>

// asio
#include <asio/buffer.hpp>
#include <asio/error.hpp>
#include <asio/error_code.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/read.hpp>   // NOLINT(misc-include-cleaner): declares asio::read, used below
#include <asio/write.hpp>  // NOLINT(misc-include-cleaner): declares asio::write, used below

// std
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace sen::components::ether
{
namespace
{

/// Records the thread that reports each lost peer.
class LossListener final: public kernel::TransportListener
{
public:
  [[nodiscard]] std::vector<std::thread::id> getLossThreads() const
  {
    const std::scoped_lock lock(mutex_);
    return lossThreads_;
  }

  ByteBufferManager& getBufferManager() override { return bufferManager_; }
  void remoteProcessLost(kernel::ProcessId /*who*/) override
  {
    const std::scoped_lock lock(mutex_);
    lossThreads_.push_back(std::this_thread::get_id());
  }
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
  mutable std::mutex mutex_;
  std::vector<std::thread::id> lossThreads_;
};

/// A transport, and connections to it on plain sockets that act as its peers.
class PeerLoss: public testing::Test
{
protected:
  void SetUp() override { transport_.start(&listener_); }
  void TearDown() override { transport_.stop(); }

  /// A peer on another host.
  [[nodiscard]] kernel::ProcessInfo makePeerInfo(uint32_t processId) const
  {
    auto info = transport_.getOwnInfo();
    info.processId = processId;
    info.hostId = 0U;
    info.appName = "peer" + std::to_string(processId);
    return info;
  }

  [[nodiscard]] Hello makeHello(uint32_t processId) const
  {
    Hello hello {};
    hello.info = makePeerInfo(processId);
    hello.udpPort = 1U;
    hello.version.kernel = kernel::getKernelProtocolVersion();
    hello.version.ether = etherProtocolVersion;
    return hello;
  }

  /// A connection on which the transport has said its hello, and we have not.
  [[nodiscard]] asio::ip::tcp::socket open()
  {
    uint16_t port = 0U;
    for (const auto& entry: footprint_->snapshot().ports)
    {
      if (entry.kind == kernel::NetworkFootprintPortKind::tcpAcceptor && entry.value.has_value())
      {
        if (const auto* value = std::get_if<uint16_t>(&entry.value.value()); value != nullptr)
        {
          port = *value;
        }
      }
    }

    asio::ip::tcp::socket socket(io_);
    socket.connect(asio::ip::tcp::endpoint(asio::ip::address_v4::loopback(), port));
    std::ignore = readControlMessage(socket);  // the transport's hello
    return socket;
  }

  /// A connection on which both sides have said hello and are ready.
  [[nodiscard]] asio::ip::tcp::socket connect(uint32_t processId)
  {
    auto socket = open();
    sendControlMessage(socket, ControlMessage(makeHello(processId)));
    EXPECT_TRUE(std::holds_alternative<Ready>(readControlMessage(socket)));
    sendControlMessage(socket, ControlMessage(Ready {}));
    return socket;
  }

  /// Sends a control message after its header: category 1, then the size.
  static void sendControlMessage(asio::ip::tcp::socket& socket, const ControlMessage& message)
  {
    std::vector<uint8_t> bytes;
    ResizableBufferWriter writer(bytes);
    OutputStream out(writer);
    SerializationTraits<ControlMessage>::write(out, message);

    std::vector<uint8_t> header;
    ResizableBufferWriter headerWriter(header);
    OutputStream headerOut(headerWriter);
    headerOut.writeUInt8(1U);
    headerOut.writeUInt32(static_cast<uint32_t>(bytes.size()));

    asio::write(socket, asio::buffer(header));  // NOLINT(misc-include-cleaner)
    asio::write(socket, asio::buffer(bytes));   // NOLINT(misc-include-cleaner)
  }

  [[nodiscard]] static ControlMessage readControlMessage(asio::ip::tcp::socket& socket)
  {
    std::array<uint8_t, 5> header {};
    asio::read(socket, asio::buffer(header));  // NOLINT(misc-include-cleaner)

    uint8_t category = 0U;
    uint32_t size = 0U;
    InputStream in(makeConstSpan(header.data(), header.size()));
    in.readUInt8(category);
    in.readUInt32(size);
    EXPECT_EQ(category, 1U);

    std::vector<uint8_t> payload(size);
    asio::read(socket, asio::buffer(payload));  // NOLINT(misc-include-cleaner)
    return readFromBuffer<ControlMessage>(payload);
  }

  /// True if the transport closes the connection within ten seconds.
  [[nodiscard]] static bool isClosedByTheTransport(asio::ip::tcp::socket& socket)
  {
    socket.non_blocking(true);
    std::array<uint8_t, 64> bytes {};
    for (int i = 0; i < 1000; ++i)
    {
      asio::error_code error;
      std::ignore = socket.read_some(asio::buffer(bytes), error);
      if (error == asio::error::would_block)
      {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
      else if (error)
      {
        return true;  // end of file, a reset, or on Windows an abort
      }
    }
    return false;
  }

  /// Waits up to 5 s for a lost peer, then 200 ms for a second report.
  [[nodiscard]] std::vector<std::thread::id> waitForLosses() const
  {
    for (int i = 0; i < 500 && listener_.getLossThreads().empty(); ++i)
    {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    return listener_.getLossThreads();
  }

  [[nodiscard]] EtherTransport& getTransport() noexcept { return transport_; }

private:
  [[nodiscard]] static Configuration makeConfiguration()
  {
    Configuration config {};
    config.discovery = TcpDiscovery {};

    // an excluded source port, so every connection that the transport starts fails
    PortConfig ports {};
    ports.tcpSource = PinnedPort {excludedPort};
    config.portConfig = ports;
    return config;
  }

  [[nodiscard]] static NetworkExclusions makeExclusions()
  {
    NetworkExclusions exclusions;
    exclusions.ports.configured.add(excludedPort, excludedPort);
    return exclusions;
  }

private:
  static constexpr uint16_t excludedPort = 40000U;

  Configuration config_ = makeConfiguration();
  NetworkExclusions exclusions_ = makeExclusions();
  asio::io_context discoveryIo_;
  std::shared_ptr<RuntimeNetworkFootprintState> footprint_ =
    std::make_shared<RuntimeNetworkFootprintState>(config_, exclusions_);
  // held here as the component holds it, so the transport is not its last owner
  std::shared_ptr<DiscoverySystem> discovery_ = DiscoverySystem::make(config_, discoveryIo_);
  LossListener listener_;
  EtherTransport transport_ {config_,
                             "peerLossTest",
                             "peerLossTest",
                             discovery_,
                             kernel::getDefaultTracerFactory()("peerLossTest"),
                             exclusions_,
                             footprint_};
  asio::io_context io_;
};

}  // namespace

/// @test
/// A peer whose beams stop is closed on the network thread, which owns its sockets, and reported lost once.
TEST_F(PeerLoss, ALostPeerIsClosedOnTheNetworkThread)
{
  auto peer = connect(1U);
  getTransport().beamLost(makePeerInfo(1U));  // as discovery does when the beams stop

  EXPECT_TRUE(isClosedByTheTransport(peer));
  const auto threads = waitForLosses();
  EXPECT_EQ(threads.size(), 1U);
  EXPECT_EQ(std::count(threads.begin(), threads.end(), std::this_thread::get_id()), 0);
}

/// @test
/// A peer to which no connection can be started is reported lost once, on the network thread.
TEST_F(PeerLoss, APeerWithoutASourcePortIsReportedLostOnTheNetworkThread)
{
  // as discovery does when it finds a peer that we connect to
  getTransport().beamFound(BeamInfo {makePeerInfo(1U), {Endpoint {}}});

  const auto threads = waitForLosses();
  EXPECT_EQ(threads.size(), 1U);
  EXPECT_EQ(std::count(threads.begin(), threads.end(), std::this_thread::get_id()), 0);
}

/// @test
/// A hello of another kernel version closes its connection, and the peer is reported lost once.
TEST_F(PeerLoss, APeerOfAnotherKernelVersionIsReportedLostOnce)
{
  auto peer = open();
  auto hello = makeHello(1U);
  hello.version.kernel += 1U;
  sendControlMessage(peer, ControlMessage(std::move(hello)));

  ASSERT_TRUE(isClosedByTheTransport(peer));
  EXPECT_EQ(waitForLosses().size(), 1U);
}

}  // namespace sen::components::ether
