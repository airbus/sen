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
#include "sen/core/base/memory_block.h"
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/type.h"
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
#include <asio/ip/udp.hpp>
#include <asio/read.hpp>  // NOLINT(misc-include-cleaner): declares asio::read, used below
#include <asio/socket_base.hpp>
#include <asio/write.hpp>  // NOLINT(misc-include-cleaner): declares asio::write, used below

// std
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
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

/// Records the thread that reports each lost peer, and the participants that joined.
class LossListener final: public kernel::TransportListener
{
public:
  [[nodiscard]] std::vector<std::thread::id> getLossThreads() const
  {
    const std::scoped_lock lock(mutex_);
    return lossThreads_;
  }

  [[nodiscard]] std::vector<ObjectOwnerId> getJoined() const
  {
    const std::scoped_lock lock(mutex_);
    return joined_;
  }

  /// Sets what to do on the network thread after each participant that joins, and after each lost peer.
  void setReactions(std::function<void()> onJoined, std::function<void()> onLost)
  {
    const std::scoped_lock lock(mutex_);
    onJoined_ = std::move(onJoined);
    onLost_ = std::move(onLost);
  }

  ByteBufferManager& getBufferManager() override { return bufferManager_; }
  void remoteProcessLost(kernel::ProcessId /*who*/) override
  {
    std::function<void()> reaction;
    {
      const std::scoped_lock lock(mutex_);
      lossThreads_.push_back(std::this_thread::get_id());
      reaction = onLost_;
    }
    if (reaction)
    {
      reaction();
    }
  }
  void remoteParticipantJoinedBus(kernel::ParticipantAddr addr,
                                  const kernel::ProcessInfo& /*processInfo*/,
                                  kernel::BusId /*bus*/,
                                  std::string /*busName*/) override
  {
    std::function<void()> reaction;
    {
      const std::scoped_lock lock(mutex_);
      joined_.push_back(addr.id);
      reaction = onJoined_;
    }
    if (reaction)
    {
      reaction();
    }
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
  std::vector<ObjectOwnerId> joined_;
  std::function<void()> onJoined_;
  std::function<void()> onLost_;
};

/// True if a datagram arrives within 200 ms. It is read.
[[nodiscard]] bool isHeard(asio::ip::udp::socket& receiver)
{
  std::array<uint8_t, 2048> bytes {};
  for (int i = 0; i < 200; ++i)
  {
    asio::error_code error;
    std::ignore = receiver.receive(asio::buffer(bytes), 0, error);
    if (!error)
    {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return false;
}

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

  /// A connection on which nothing was said yet.
  [[nodiscard]] asio::ip::tcp::socket dial()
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
    return socket;
  }

  /// A connection on which the transport has said its hello, and we have not.
  [[nodiscard]] asio::ip::tcp::socket open()
  {
    auto socket = dial();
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

  /// The bytes of a control message after its header: category 1, then the size.
  [[nodiscard]] static std::vector<uint8_t> toBytes(const ControlMessage& message)
  {
    std::vector<uint8_t> bytes;
    ResizableBufferWriter writer(bytes);
    OutputStream out(writer);
    SerializationTraits<ControlMessage>::write(out, message);

    std::vector<uint8_t> result;
    ResizableBufferWriter headerWriter(result);
    OutputStream headerOut(headerWriter);
    headerOut.writeUInt8(1U);
    headerOut.writeUInt32(static_cast<uint32_t>(bytes.size()));
    result.insert(result.end(), bytes.begin(), bytes.end());
    return result;
  }

  static void sendControlMessage(asio::ip::tcp::socket& socket, const ControlMessage& message)
  {
    asio::write(socket, asio::buffer(toBytes(message)));  // NOLINT(misc-include-cleaner)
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
  [[nodiscard]] LossListener& getListener() noexcept { return listener_; }

  /// Makes every connection fail, as no UDP port can be bound for it. To be called before the transport starts.
  void excludeUdpPort() { config_.portConfig->udpUnicast = PinnedPort {excludedPort}; }

  /// Sends a few bytes by unicast, as a remote participant sends each of its buffers.
  void sendUnicast(kernel::ParticipantAddr& to)
  {
    kernel::BusId bus {7U};
    auto data = std::make_shared<ResizableHeapBlock>();
    data->resize(8U);
    transport_.sendTo(to, bus, TransportMode::unicast, std::move(data));
  }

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

/// A transport that can bind no UDP port for its peers.
class PeerLossWithoutUdpPort: public PeerLoss
{
protected:
  void SetUp() override
  {
    excludeUdpPort();
    PeerLoss::SetUp();
  }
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

/// @test
/// A peer that is gone before its connection is set up is reported lost once.
TEST_F(PeerLoss, APeerThatLeavesWhileItConnectsIsReportedLost)
{
  auto leaving = open();
  auto other = connect(2U);

  // on the network thread, so the hello is read only after the connection has ended
  getListener().setReactions(
    [&]()
    {
      sendControlMessage(leaving, ControlMessage(makeHello(1U)));
      leaving.set_option(asio::socket_base::linger(true, 0));  // close with a reset
      leaving.close();
    },
    {});
  sendControlMessage(other, ControlMessage(BusJoined {1U, 7U, "bus"}));

  ASSERT_EQ(waitForLosses().size(), 1U);
  auto next = connect(3U);
  EXPECT_TRUE(next.is_open());
}

/// @test
/// A message that was already read when its peer is lost is not handed over.
TEST_F(PeerLoss, NothingIsHandedOverOnceAPeerIsLost)
{
  auto peer = connect(1U);
  auto other = connect(2U);

  // the first message ends the other peer, and that ends this one: just between the header and the rest of the second
  getListener().setReactions([this]() { getTransport().beamLost(makePeerInfo(2U)); },
                             [this]() { getTransport().beamLost(makePeerInfo(1U)); });

  auto bytes = toBytes(ControlMessage(BusJoined {1U, 7U, "bus"}));
  const auto second = toBytes(ControlMessage(BusJoined {2U, 7U, "bus"}));
  bytes.insert(bytes.end(), second.begin(), second.end());
  asio::write(peer, asio::buffer(bytes));  // NOLINT(misc-include-cleaner)

  EXPECT_EQ(waitForLosses().size(), 2U);
  EXPECT_EQ(getListener().getJoined(), std::vector<ObjectOwnerId> {ObjectOwnerId {1U}});
}

/// @test
/// A peer that connects to us but gets no UDP port is reported lost once, and the transport can be used meanwhile.
TEST_F(PeerLossWithoutUdpPort, APeerIsReportedLostWithoutTheLockOfTheTransport)
{
  std::future<void> otherThread;
  std::promise<bool> usable;
  getListener().setReactions(
    {},
    [&]()
    {
      otherThread = std::async(std::launch::async, [this]() { getTransport().beamLost(makePeerInfo(1U)); });
      usable.set_value(otherThread.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    });

  auto peer = dial();
  EXPECT_TRUE(isClosedByTheTransport(peer));
  EXPECT_TRUE(usable.get_future().get());
  EXPECT_EQ(waitForLosses().size(), 1U);
}

/// @test
/// An address that was used before sends nothing once its peer is lost.
TEST_F(PeerLoss, AnAddressSendsNothingOnceItsPeerIsLost)
{
  asio::io_context io;
  asio::ip::udp::socket receiver(io, asio::ip::udp::endpoint(asio::ip::address_v4::loopback(), 0U));
  receiver.non_blocking(true);

  auto peer = open();
  auto hello = makeHello(1U);
  hello.udpPort = receiver.local_endpoint().port();
  sendControlMessage(peer, ControlMessage(std::move(hello)));
  ASSERT_TRUE(std::holds_alternative<Ready>(readControlMessage(peer)));
  sendControlMessage(peer, ControlMessage(Ready {}));

  // the transport takes the peer as ready once it has read our answer
  kernel::ParticipantAddr to {};
  to.proc = kernel::ProcessId {1U};
  to.id = ObjectOwnerId {2U};
  bool heard = false;
  for (int i = 0; i < 25 && !heard; ++i)
  {
    sendUnicast(to);
    heard = isHeard(receiver);
  }
  ASSERT_TRUE(heard);

  peer.close();
  ASSERT_EQ(waitForLosses().size(), 1U);
  std::ignore = isHeard(receiver);  // a late copy of a send above, if any

  sendUnicast(to);
  EXPECT_FALSE(isHeard(receiver));
}

}  // namespace sen::components::ether
