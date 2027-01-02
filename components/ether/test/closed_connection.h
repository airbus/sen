// === closed_connection.h =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_COMPONENTS_ETHER_TEST_CLOSED_CONNECTION_H
#define SEN_COMPONENTS_ETHER_TEST_CLOSED_CONNECTION_H

// asio
#include <asio/buffer.hpp>
#include <asio/error_code.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/read.hpp>  // NOLINT(misc-include-cleaner)

// std
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sen::components::ether
{

/// Says whether the other side closes the connection, whatever it sends before. Runs the context meanwhile.
[[nodiscard]] inline bool isClosedByTheOther(asio::io_context& io, asio::ip::tcp::socket& socket)
{
  std::vector<uint8_t> received(65536U);  // more than comes
  bool isOver = false;
  asio::async_read(  // NOLINT(misc-include-cleaner)
    socket,
    asio::buffer(received),
    [&](const asio::error_code& /*error*/, std::size_t /*count*/) { isOver = true; });

  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (!isOver && std::chrono::steady_clock::now() < end)
  {
    io.restart();
    io.run_one_for(std::chrono::milliseconds(100));
  }
  if (isOver)
  {
    return true;
  }

  // the read ends here, before what it writes to
  socket.close();
  io.restart();
  io.poll();
  return false;
}

/// The same for a new connection to a port of this machine.
[[nodiscard]] inline bool isClosedByTheOther(asio::io_context& io, uint16_t port)
{
  asio::ip::tcp::socket socket(io);
  socket.connect({asio::ip::address_v4::loopback(), port});
  return isClosedByTheOther(io, socket);
}

}  // namespace sen::components::ether

#endif  // SEN_COMPONENTS_ETHER_TEST_CLOSED_CONNECTION_H
