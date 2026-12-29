// === util.h ==========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_COMPONENTS_ETHER_SRC_UTIL_H
#define SEN_COMPONENTS_ETHER_SRC_UTIL_H

// generated code
#include "stl/configuration.stl.h"
#include "stl/discovery.stl.h"
#include "stl/runtime.stl.h"

// kernel
#include "sen/kernel/transport.h"

// spdlog
#include <spdlog/logger.h>

// asio
#include <asio/buffer.hpp>
#include <asio/error_code.hpp>
#include <asio/ip/address.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/ip/udp.hpp>

// std
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace sen::components::ether
{

class EtherTransport;
class ProcessHandler;
class Acceptor;

constexpr uint32_t etherProtocolVersion = 2;

// A stream socket has no message boundaries: one read can return part of a beam, or several. Each
// beam is written with its length in front so a reader can take exactly one, which is how the data
// channel already frames its own messages.
constexpr std::size_t beamHeaderSize = 4U;

inline std::array<uint8_t, beamHeaderSize> encodeBeamHeader(std::size_t payloadSize)
{
  const auto size = static_cast<uint32_t>(payloadSize);
  return {static_cast<uint8_t>(size & 0xFFU),
          static_cast<uint8_t>((size >> 8U) & 0xFFU),
          static_cast<uint8_t>((size >> 16U) & 0xFFU),
          static_cast<uint8_t>((size >> 24U) & 0xFFU)};
}

inline uint32_t decodeBeamHeader(const std::array<uint8_t, beamHeaderSize>& header)
{
  return static_cast<uint32_t>(header[0]) | (static_cast<uint32_t>(header[1]) << 8U) |
         (static_cast<uint32_t>(header[2]) << 16U) | (static_cast<uint32_t>(header[3]) << 24U);
}
constexpr uint16_t defaultDiscoveryPort = 60543;

struct NetworkInterfaceInfo
{
  asio::ip::address address;
  asio::ip::address_v4 netmask = asio::ip::address_v4::broadcast();
  std::string deviceName;
};

template <typename T, typename B>
[[nodiscard]] inline T readFromBuffer(const B& buffer)
{
  T val {};
  InputStream in({buffer.data(), buffer.size()});
  SerializationTraits<T>::read(in, val);
  return val;
}

[[nodiscard]] inline asio::ip::tcp::endpoint getAsioTcpEndpoint(const Endpoint& endpoint)
{
  return {asio::ip::make_address_v4(endpoint.ip), endpoint.port};
}

[[nodiscard]] std::vector<NetworkInterfaceInfo> getLocalInterfaces(const Configuration& config);

/// Gets the discovery port used to compute bus multicast address allocation.
///
/// @param config: ether configuration containing the discovery settings
/// @return configured multicast discovery port
[[nodiscard]] uint16_t getBusDiscoveryPort(const Configuration& config) noexcept;

void configureMulticastSocket(asio::ip::udp::socket& socket,
                              asio::ip::udp::endpoint multicastEndpoint,
                              const MaybeDeviceName& deviceName,
                              const Configuration& config,
                              spdlog::logger* logger);

/// The receive room asked for each UDP socket that reads ether's data, in bytes.
constexpr int askedReceiveRoom = 8 * 1024 * 1024;

/// The send room asked for each UDP socket that sends ether's data, in bytes. A UDP datagram is at most
/// 65,507 bytes over IPv4, so it takes any.
constexpr int askedSendRoom = 64 * 1024;

/// Asks the system for askedReceiveRoom and askedSendRoom for a UDP socket that carries ether's data, where the
/// socket has less, and logs what was given. A refusal leaves the socket's room as it was.
void askForSocketRoom(asio::ip::udp::socket& socket, spdlog::logger* logger);

/// Makes the system drop datagrams that start with this process id (our own, looped back) and those too short for one.
/// Linux only; returns false where it cannot.
[[nodiscard]] bool dropOwnDatagrams(asio::ip::udp::socket& socket, uint32_t processId, spdlog::logger* logger);

void configureTcpSocket(asio::ip::tcp::socket& socket, const Configuration& config);

/// Windows reports a datagram that nobody took as an error of a later read of the socket it was sent from. This ends
/// that. On other systems there is nothing to do.
void ignoreRefusedDatagrams(asio::ip::udp::socket& socket);

[[nodiscard]] std::shared_ptr<spdlog::logger> getLogger();

struct BeamInfo
{
  ::sen::kernel::ProcessInfo process;
  EnpointList endpoints;
  std::optional<asio::ip::address_v4> sender {std::nullopt};  // where it came from, which a discovery hub does not tell
};

/// Datagrams one read takes at most, the one that woke it included. The limit lets the thread go back to sending.
constexpr std::size_t datagramsPerRead = 64U;

/// Reads the datagrams that wait in `socket`, without waiting for more, and gives each to `take` in its own buffer.
template <typename Take>
void readWaitingDatagrams(asio::ip::udp::socket& socket,
                          kernel::TransportListener::ByteBufferManager& buffers,
                          spdlog::logger& logger,
                          const Take& take)
{
  for (std::size_t taken = 1U; taken < datagramsPerRead; ++taken)
  {
    asio::error_code error;
    if (socket.available(error) == 0U || error)
    {
      return;
    }

    auto buffer = buffers.getBuffer(kernel::maxBestEffortMessageSize);
    const auto size = socket.receive(asio::buffer(buffer->data(), buffer->size()), 0, error);
    if (error)
    {
      logger.warn("transport error on UDP read: {}", error.message());
      return;
    }
    take(std::move(buffer), size);
  }
}

/// The endpoints of a beam, the most promising one first, as one that leads nowhere can cost more than a minute. That
/// is the one the beam came from, then those in a network of this computer, then the others as they are listed. An
/// address that this computer has as well, like that of a container bridge, leads back here, so it comes last.
[[nodiscard]] std::vector<asio::ip::tcp::endpoint> orderEndpoints(const BeamInfo& beam,
                                                                  uint32_t ownHostId,
                                                                  const std::vector<NetworkInterfaceInfo>& interfaces);

}  // namespace sen::components::ether

#endif  // SEN_COMPONENTS_ETHER_SRC_UTIL_H
