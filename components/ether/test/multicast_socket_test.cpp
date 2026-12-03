// === multicast_socket_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/meta/var.h"
#include "stl/configuration.stl.h"
#include "util.h"

#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/multicast.hpp>
#include <asio/ip/udp.hpp>
#include <gtest/gtest.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/null_sink.h>

#include <memory>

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

}  // namespace
}  // namespace sen::components::ether
