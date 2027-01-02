// === tcp_discovery_hub_test.cpp ======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifdef __linux__

// component
#  include "closed_connection.h"
#  include "log_lines.h"
#  include "tcp_discovery_hub.h"

// generated code
#  include "stl/configuration.stl.h"

// google test
#  include <gtest/gtest.h>

// asio
#  include <asio/io_context.hpp>
#  include <asio/ip/address_v4.hpp>
#  include <asio/ip/tcp.hpp>

// std
#  include <cstdint>

namespace sen::components::ether
{
namespace
{

[[nodiscard]] uint16_t findFreePort()
{
  asio::io_context io;
  return asio::ip::tcp::acceptor(io, {asio::ip::address_v4::loopback(), 0}).local_endpoint().port();
}

/// @test
/// A connection that cannot be bound to the network card is closed and said once, and the next one is accepted again.
TEST(TcpDiscoveryHub, GoesOnAcceptingWhenItsCardIsGone)
{
  Configuration config {};
  config.runDiscoveryHub = findFreePort();
  config.networkDevice = "noSuchCard";

  const LogLines log;
  asio::io_context io;
  const TcpDiscoveryHub hub(io, config);

  for (int client = 0; client < 2; ++client)
  {
    ASSERT_NO_THROW(ASSERT_TRUE(isClosedByTheOther(io, config.runDiscoveryHub.value())));
  }
  EXPECT_EQ(log.count("discovery hub closed a connection"), 1U);
}

}  // namespace
}  // namespace sen::components::ether

#endif
