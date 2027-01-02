// === util.cpp ========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "util.h"

// generated code
#include "stl/configuration.stl.h"

// sen
#include "sen/kernel/component_api.h"

// asio
#include <asio/error_code.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/multicast.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/ip/udp.hpp>
#include <asio/socket_base.hpp>

// spdlog
#include <spdlog/logger.h>

// std
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <stdexcept>
#include <system_error>
#include <tuple>
#include <variant>
#include <vector>

#ifdef __linux__
#  include <linux/bpf_common.h>
#  include <linux/filter.h>
#  include <sys/socket.h>
#endif

// std
#include <memory>

namespace sen::components::ether
{

std::shared_ptr<spdlog::logger> getLogger() { return kernel::KernelApi::getOrCreateLogger("ether"); }

namespace
{

#if defined(__linux__)
constexpr const char* moreReceiveRoom = " (net.core.rmem_max set to 8388608 gives all of it)";
#elif defined(__APPLE__)
constexpr const char* moreReceiveRoom = " (kern.ipc.maxsockbuf sets the most the system gives)";
#else
constexpr const char* moreReceiveRoom = "";
#endif

// Every socket asks alike and a stock system answers alike, so the answer is told once for the process.
std::atomic<bool> receiveRoomTold {false};

}  // namespace

void askForSocketRoom(asio::ip::udp::socket& socket, spdlog::logger* logger)
{
  asio::error_code error;

  // A stock macOS gives a UDP socket 9,216 bytes to send with, and refuses a larger datagram.
  asio::socket_base::send_buffer_size sendRoom;
  std::ignore = socket.get_option(sendRoom, error);
  if (!error && sendRoom.value() < askedSendRoom)
  {
    std::ignore = socket.set_option(asio::socket_base::send_buffer_size(askedSendRoom), error);
    std::ignore = socket.get_option(sendRoom, error);
  }

  if (!error)
  {
    logger->debug("UDP socket send buffer: {} bytes asked, {} given", askedSendRoom, sendRoom.value());
  }

  asio::socket_base::receive_buffer_size room;
  std::ignore = socket.get_option(room, error);

  // Asking for less than the socket has would lower its room on macOS, so a socket with enough is left as it is.
  if (!error && room.value() < askedReceiveRoom)
  {
    std::ignore = socket.set_option(asio::socket_base::receive_buffer_size(askedReceiveRoom), error);
    std::ignore = socket.get_option(room, error);
  }

  if (error)
  {
    logger->debug("could not read the size of the receive buffer of a UDP socket: {}", error.message());
    return;
  }

  logger->debug("UDP socket receive buffer: {} bytes asked, {} given", askedReceiveRoom, room.value());
  if (!receiveRoomTold.exchange(true))
  {
    logger->info("UDP sockets that read data ask for a receive buffer of {} bytes and are given {}{}",
                 askedReceiveRoom,
                 room.value(),
                 room.value() < askedReceiveRoom ? moreReceiveRoom : "");
  }
}

std::vector<asio::ip::tcp::endpoint> orderEndpoints(const BeamInfo& beam,
                                                    uint32_t ownHostId,
                                                    const std::vector<NetworkInterfaceInfo>& interfaces)
{
  enum class Place : uint8_t
  {
    sender,
    thisComputer,
    ownNetwork,
    elsewhere,
    takenHere,
  };

  auto findPlace = [&](const asio::ip::tcp::endpoint& endpoint)
  {
    const auto address = endpoint.address().to_v4();
    if (address == beam.sender)
    {
      return Place::sender;
    }
    if (address.is_loopback() ||
        std::any_of(interfaces.begin(), interfaces.end(), [&](const auto& elem) { return elem.address == address; }))
    {
      return beam.process.hostId == ownHostId ? Place::thisComputer : Place::takenHere;
    }
    const auto isNear =
      std::any_of(interfaces.begin(),
                  interfaces.end(),
                  [&](const auto& elem)
                  { return ((elem.address.to_v4().to_uint() ^ address.to_uint()) & elem.netmask.to_uint()) == 0U; });
    return isNear ? Place::ownNetwork : Place::elsewhere;
  };

  std::vector<asio::ip::tcp::endpoint> result;
  result.reserve(beam.endpoints.size());
  for (const auto& elem: beam.endpoints)
  {
    result.push_back(getAsioTcpEndpoint(elem));
  }
  std::stable_sort(result.begin(),
                   result.end(),
                   [&](const auto& left, const auto& right) { return findPlace(left) < findPlace(right); });
  return result;
}

uint16_t getBusDiscoveryPort(const Configuration& config) noexcept
{
  if (const auto* multicastConfig = std::get_if<MulticastDiscovery>(&config.discovery))
  {
    return multicastConfig->port;
  }
  return defaultDiscoveryPort;
}

void configureMulticastSocket(asio::ip::udp::socket& socket,
                              asio::ip::udp::endpoint multicastEndpoint,
                              const MaybeDeviceName& deviceName,
                              const Configuration& config,
                              spdlog::logger* logger)
{
  {
    asio::error_code error;
    std::ignore = socket.open(multicastEndpoint.protocol(), error);

    if (error)
    {
      logger->error("could not open multicast socket to {}:{} : {}",
                    multicastEndpoint.address().to_string(),
                    multicastEndpoint.port(),
                    error.message());

      throw std::runtime_error(error.message());
    }
  }
  ignoreRefusedDatagrams(socket);

  // we use any interface by default
  asio::ip::address_v4 interfaceAddress = asio::ip::address_v4::any();

  {
    asio::error_code error;
    const auto ttl = config.multicastTtl.value_or(MulticastTtl {1});
    std::ignore = socket.set_option(asio::ip::multicast::hops(static_cast<int>(ttl.get())), error);
    if (error)
    {
      logger->error("could not set multicast TTL for socket to {}:{} : {}",
                    multicastEndpoint.address().to_string(),
                    multicastEndpoint.port(),
                    error.message());
      throw std::runtime_error(error.message());
    }
  }

  // receive messages from other processes in this host. This will create some unwanted
  // traffic from ourselves, but it's a trade-off to be able to communicate using this channel.
  //
  // Idea for the future: replace multicast by some other IPC mechanism for same-host Sen processes.
  {
    asio::error_code error;
    std::ignore = socket.set_option(asio::ip::multicast::enable_loopback(true), error);
    if (error)
    {
      logger->error("could not enable loopback multicast for socket to {}:{} : {}",
                    multicastEndpoint.address().to_string(),
                    multicastEndpoint.port(),
                    error.message());

      throw std::runtime_error(error.message());
    }
  }

  // do some special handling if we need to bind the socket to a given interface
  if (deviceName.has_value())
  {
    const std::string& device = deviceName.value();
    bool interfaceFound = false;

    // find the interface that corresponds to the given device name
    static auto interfaces = getLocalInterfaces(config);
    for (const auto& elem: interfaces)
    {
      if (elem.deviceName == device)
      {
        interfaceAddress = elem.address.to_v4();
        interfaceFound = true;
        break;
      }
    }

    // if no interface is found, complain
    if (!interfaceFound)
    {
      logger->error("did not find any interface corresponding to device '{}'", device);
      throw std::runtime_error("did not find network device");
    }
  }

  // reuse address and bind the socket to the interface
  {
    asio::error_code error;
    std::ignore = socket.set_option(asio::ip::udp::socket::reuse_address(true), error);

    if (error)
    {
      logger->error("could not open set the reuse_address option to multicast socket on {}:{} : {}",
                    multicastEndpoint.address().to_string(),
                    multicastEndpoint.port(),
                    error.message());

      throw std::runtime_error(error.message());
    }
  }

  // bind the socket to the multicast endpoint
  {
    asio::error_code error;

#ifdef _WIN32
    const auto bindAddress = asio::ip::address_v4::any();  // Windows doesn't allow binding to multicast groups
#elif defined(__linux) || defined(__APPLE__)
    const auto bindAddress = multicastEndpoint.address();
#endif

    std::ignore = socket.bind({bindAddress, multicastEndpoint.port()}, error);

    if (error)
    {
      logger->error("could bind a multicast socket to port {} : {}", multicastEndpoint.port(), error.message());

      throw std::runtime_error(error.message());
    }
  }

  // join the multicast group.
  {
    asio::error_code error;

    std::ignore =
      socket.set_option(asio::ip::multicast::join_group(multicastEndpoint.address().to_v4(), interfaceAddress), error);

    if (error)
    {
      logger->error(
        "could not join multicast group. If you don't have any network interface, please ensure that\n"
        "you have the loop-back interface enabled and with multicast support. In linux, you can try with: \n"
        "   sudo ip link set lo multicast on\n"
        "   sudo ip route add 224.0.0.0/4 dev lo\n"
        "   sudo ip route add ff00::/8 dev lo\n"
        "\n"
        "error message: {}",
        error.message());

      throw std::runtime_error(error.message());
    }
  }

  if (deviceName.has_value())
  {
    asio::error_code error;
    std::ignore = socket.set_option(asio::ip::multicast::outbound_interface(interfaceAddress), error);

    if (error)
    {
      logger->error("could not set the multicast interface {}: {}", interfaceAddress.to_string(), error.message());
      throw std::runtime_error(error.message());
    }

#ifdef __linux__
    if (::setsockopt(socket.native_handle(),
                     SOL_SOCKET,       // NOLINT(misc-include-cleaner)
                     SO_BINDTODEVICE,  // NOLINT(misc-include-cleaner)
                     deviceName.value().data(),
                     deviceName.value().size() + 1) < 0)
    {
      std::string err;
      err.append("could not bind multicast socket of group ")
        .append(interfaceAddress.to_string())
        .append(" to device ")
        .append(deviceName.value());

      throw std::runtime_error(err);
    }
#endif
  }
}

bool dropOwnDatagrams(asio::ip::udp::socket& socket, uint32_t processId, spdlog::logger* logger)
{
#ifdef __linux__
  // The id is sent low byte first; the filter reads high byte first, after the 8 bytes of the UDP header.
  const uint32_t idAsRead =
    ((processId & 0xFFU) << 24U) | ((processId & 0xFF00U) << 8U) | ((processId >> 8U) & 0xFF00U) | (processId >> 24U);
  constexpr uint32_t udpHeaderSize = 8U;
  constexpr uint32_t keepAll = 0xFFFFFFFFU;

  // NOLINTBEGIN(hicpp-signed-bitwise)
  std::array<sock_filter, 4> code {{
    {BPF_ABS, 0, 0, udpHeaderSize},  // load (BPF_LD) a word (BPF_W): the first four bytes after the UDP header
    {BPF_JMP | BPF_JEQ | BPF_K, 0, 1, idAsRead},  // ours: next line; not ours: the line after
    {BPF_RET | BPF_K, 0, 0, 0},                   // drop
    {BPF_RET | BPF_K, 0, 0, keepAll},             // keep
  }};
  // NOLINTEND(hicpp-signed-bitwise)

  const sock_fprog program {static_cast<uint16_t>(code.size()), code.data()};
  if (::setsockopt(socket.native_handle(),
                   SOL_SOCKET,        // NOLINT(misc-include-cleaner)
                   SO_ATTACH_FILTER,  // NOLINT(misc-include-cleaner)
                   &program,
                   sizeof(program)) != 0)
  {
    logger->debug("the system does not drop our own datagrams: {}",
                  std::error_code(errno, std::system_category()).message());
    return false;
  }

  logger->debug("the system drops our own datagrams");
  return true;
#else
  std::ignore = socket;
  std::ignore = processId;
  std::ignore = logger;
  return false;
#endif
}

void configureTcpSocket(asio::ip::tcp::socket& socket, const Configuration& config)
{
  if (socket.is_open())
  {
    // Held back, a small message arrives with the next one, and a reader sees only the later value.
    asio::error_code error;
    std::ignore = socket.set_option(asio::ip::tcp::no_delay(true), error);
    if (error)
    {
      getLogger()->warn("could not set no_delay on a TCP socket: {}", error.message());
    }
  }

  if (config.networkDevice.has_value())
  {
#ifdef __linux__
    if (::setsockopt(socket.native_handle(),
                     SOL_SOCKET,       // NOLINT(misc-include-cleaner)
                     SO_BINDTODEVICE,  // NOLINT(misc-include-cleaner)
                     config.networkDevice.value().data(),
                     config.networkDevice.value().size() + 1) < 0)
    {
      throw std::runtime_error(std::string("could not bind tcp socket to ").append(config.networkDevice.value()));
    }
#else
    std::ignore = socket;
#endif
  }
}

}  // namespace sen::components::ether
