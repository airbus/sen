// === tcp_socket_test.cpp =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "stl/configuration.stl.h"
#include "util.h"

#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>
#include <gtest/gtest.h>

namespace sen::components::ether
{
namespace
{

/// @test
/// An open socket sends a small message at once instead of holding it for the next.
TEST(TcpSocketTest, OpenSocketSendsWithoutDelay)
{
  asio::io_context io;
  asio::ip::tcp::socket socket(io, asio::ip::tcp::v4());

  ASSERT_NO_THROW(configureTcpSocket(socket, Configuration {}));

  asio::ip::tcp::no_delay actual;
  socket.get_option(actual);
  EXPECT_TRUE(actual.value());
}

/// @test
/// A socket that is not open yet is left as it is.
TEST(TcpSocketTest, ClosedSocketIsAccepted)
{
  asio::io_context io;
  asio::ip::tcp::socket socket(io);

  ASSERT_NO_THROW(configureTcpSocket(socket, Configuration {}));
  EXPECT_FALSE(socket.is_open());
}

}  // namespace
}  // namespace sen::components::ether
