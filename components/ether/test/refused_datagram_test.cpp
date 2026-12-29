// === refused_datagram_test.cpp =======================================================================================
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
#include "sen/core/base/memory_block.h"
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/runtime.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"
#include "stl/sen/kernel/network_footprint.stl.h"

// google test
#include <gtest/gtest.h>

// asio
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/ip/udp.hpp>
#include <asio/read.hpp>   // NOLINT(misc-include-cleaner)
#include <asio/write.hpp>  // NOLINT(misc-include-cleaner)

// std
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace sen::components::ether
{

namespace
{

/// A port of this machine where nobody listens.
constexpr uint16_t nobody = 1U;

/// Counts the messages that arrive.
class CountingListener final: public kernel::TransportListener
{
public:
  [[nodiscard]] ByteBufferManager& getBufferManager() override { return buffers_; }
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
    ++messages_;
  }

  [[nodiscard]] std::size_t getMessages() const { return messages_; }

private:
  ByteBufferManager buffers_;
  std::atomic<std::size_t> messages_ {0U};
};

/// The other end of a connection to a transport, played by hand. It names a port for datagrams where nobody listens.
class RemoteProcess
{
public:
  RemoteProcess(asio::io_context& io, uint16_t port): connection_(io), speaker_(io, asio::ip::udp::v4())
  {
    connection_.connect({asio::ip::address_v4::loopback(), port});
  }

  /// Greets the transport, and returns when the transport has said who is on which bus.
  void meet(const kernel::ProcessInfo& info)
  {
    udpPort_ = std::get<Hello>(receive()).udpPort;

    Hello hello {};
    hello.info = info;
    hello.udpPort = nobody;
    hello.version.kernel = kernel::getKernelProtocolVersion();
    hello.version.ether = etherProtocolVersion;
    send(ControlMessage {hello});
    send(ControlMessage {Ready {}});

    while (!std::holds_alternative<BusJoined>(receive()))
    {
      // that the transport is ready comes before
    }
  }

  /// Sends a datagram with a message for the first participant.
  void sayBestEffort()
  {
    constexpr std::array<uint8_t, 12U> message {1U, 0U, 0U, 0U, 7U, 0U, 0U, 0U, 1U, 2U, 3U, 4U};
    speaker_.send_to(asio::buffer(message), {asio::ip::address_v4::loopback(), udpPort_});
  }

private:
  static constexpr uint8_t controlMessage = 1U;

  void send(const ControlMessage& message)
  {
    std::vector<uint8_t> bytes;
    ResizableBufferWriter writer(bytes);
    OutputStream out(writer);
    out.writeUInt8(controlMessage);
    out.writeUInt32(SerializationTraits<ControlMessage>::serializedSize(message));
    SerializationTraits<ControlMessage>::write(out, message);
    asio::write(connection_, asio::buffer(bytes));  // NOLINT(misc-include-cleaner)
  }

  [[nodiscard]] ControlMessage receive()
  {
    std::array<uint8_t, 5U> header {};
    asio::read(connection_, asio::buffer(header));  // NOLINT(misc-include-cleaner)

    uint8_t category = 0U;
    uint32_t size = 0U;
    InputStream in(header);
    in.readUInt8(category);
    in.readUInt32(size);

    std::vector<uint8_t> payload(size);
    asio::read(connection_, asio::buffer(payload));  // NOLINT(misc-include-cleaner)
    return readFromBuffer<ControlMessage>(payload);
  }

private:
  asio::ip::tcp::socket connection_;
  asio::ip::udp::socket speaker_;
  uint16_t udpPort_ = 0U;
};

[[nodiscard]] Configuration makeConfiguration()
{
  Configuration config {};
  config.discovery = TcpDiscovery {};
  config.busConfig.multicastDisabled = true;
  return config;
}

/// Where the transport accepts connections.
[[nodiscard]] uint16_t findAcceptorPort(const RuntimeNetworkFootprintState& footprint)
{
  for (const auto& port: footprint.snapshot().ports)
  {
    if (port.kind == kernel::NetworkFootprintPortKind::tcpAcceptor && port.value.has_value())
    {
      return std::get<uint16_t>(*port.value);
    }
  }
  throw std::logic_error("the transport accepts no connections");
}

[[nodiscard]] bool waitUntil(const std::function<bool()>& condition)
{
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (!condition() && std::chrono::steady_clock::now() < end)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return condition();
}

}  // namespace

/// @test
/// A datagram that a process does not take is no error for the reading of those that it sends.
TEST(RefusedDatagram, IsNoErrorOfTheReading)
{
  const auto config = makeConfiguration();
  const NetworkExclusions exclusions {};
  const auto footprint = std::make_shared<RuntimeNetworkFootprintState>(config, exclusions);
  asio::io_context discoveryIo;
  const auto discovery = DiscoverySystem::make(config, discoveryIo);
  CountingListener listener;
  EtherTransport transport(config,
                           "refusedDatagramTest",
                           "refusedDatagramTest",
                           discovery,
                           kernel::getDefaultTracerFactory()("refusedDatagramTest"),
                           exclusions,
                           footprint);
  transport.start(&listener);

  constexpr uint32_t participant = 1U;
  constexpr uint32_t bus = 7U;
  transport.localParticipantJoinedBus(participant, kernel::BusId {bus}, "refused");

  auto info = transport.getOwnInfo();
  info.processId += 1U;
  asio::io_context io;
  RemoteProcess remote(io, findAcceptorPort(*footprint));
  remote.meet(info);

  // several times, because a datagram of the other can still arrive before the first refusal
  kernel::ParticipantAddr address {kernel::ProcessId {info.processId}, participant};
  kernel::BusId busId {bus};
  for (int turn = 0; turn < 10; ++turn)
  {
    const auto sentBefore = transport.fetchStats().udpSentBytes;
    auto block = std::make_shared<ResizableHeapBlock>();
    block->resize(4U);
    transport.sendTo(address, busId, TransportMode::unicast, std::move(block));
    ASSERT_TRUE(waitUntil([&]() { return transport.fetchStats().udpSentBytes != sentBefore; }));

    const auto heardBefore = listener.getMessages();
    ASSERT_TRUE(waitUntil(
      [&]()
      {
        remote.sayBestEffort();
        return listener.getMessages() != heardBefore;
      }))
      << "in turn " << turn + 1;
  }

  transport.stop();
}

}  // namespace sen::components::ether
