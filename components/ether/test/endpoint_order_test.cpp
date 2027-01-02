// === endpoint_order_test.cpp =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "util.h"

// generated code
#include "stl/configuration.stl.h"

// google test
#include <gtest/gtest.h>

// asio
#include <asio/ip/address_v4.hpp>

// std
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace sen::components::ether
{
namespace
{

using Addresses = std::vector<std::string>;

constexpr uint32_t thisHost = 1U;
constexpr uint32_t otherHost = 2U;

/// The beam of a program that announces these addresses.
[[nodiscard]] BeamInfo makeBeam(uint32_t host, const Addresses& addresses)
{
  BeamInfo beam {};
  beam.process.hostId = host;
  for (const auto& address: addresses)
  {
    beam.endpoints.push_back({asio::ip::make_address_v4(address).to_uint(), 4242U});
  }
  return beam;
}

/// The order in which they are tried on a computer with one network card and one container bridge.
[[nodiscard]] Addresses order(const BeamInfo& beam)
{
  const std::vector<NetworkInterfaceInfo> interfaces {
    {asio::ip::make_address_v4("192.0.2.1"), asio::ip::make_address_v4("255.255.255.0"), "card"},
    {asio::ip::make_address_v4("172.17.0.1"), asio::ip::make_address_v4("255.255.0.0"), "bridge"}};

  Addresses result;
  for (const auto& endpoint: orderEndpoints(beam, thisHost, interfaces))
  {
    EXPECT_EQ(endpoint.port(), 4242U);
    result.push_back(endpoint.address().to_string());
  }
  return result;
}

/// @test
/// The address that a beam came from is tried before all others, as it is known to work.
TEST(EndpointOrder, TheSenderIsFirst)
{
  auto beam = makeBeam(otherHost, {"192.0.2.8", "172.22.0.1", "198.51.100.7"});
  beam.sender = asio::ip::make_address_v4("198.51.100.7");
  EXPECT_EQ(order(beam), Addresses({"198.51.100.7", "192.0.2.8", "172.22.0.1"}));
}

/// @test
/// Without a sender, as through a hub, a network of this computer comes first, then the others as they are listed, and
/// last an address that this computer has as well.
TEST(EndpointOrder, TheOwnNetworkIsNextAndTheOwnAddressesAreLast)
{
  const auto beam = makeBeam(otherHost, {"127.0.0.1", "172.17.0.1", "198.51.100.7", "172.22.0.1", "192.0.2.8"});
  EXPECT_EQ(order(beam), Addresses({"192.0.2.8", "198.51.100.7", "172.22.0.1", "127.0.0.1", "172.17.0.1"}));
}

/// @test
/// A program on this computer is found at the addresses of this computer.
TEST(EndpointOrder, OnThisComputerTheOwnAddressesAreFirst)
{
  const auto beam = makeBeam(thisHost, {"198.51.100.7", "192.0.2.1", "172.17.0.1"});
  EXPECT_EQ(order(beam), Addresses({"192.0.2.1", "172.17.0.1", "198.51.100.7"}));
}

/// @test
/// Of several addresses in the same position the first one in the list stays first.
TEST(EndpointOrder, TheListDecidesBetweenEquals)
{
  const auto beam = makeBeam(otherHost, {"198.51.100.7", "172.22.0.1", "172.19.0.1"});
  EXPECT_EQ(order(beam), Addresses({"198.51.100.7", "172.22.0.1", "172.19.0.1"}));
}

/// @test
/// This machine's own addresses come with their networks, by which the own network of another one is recognized.
TEST(EndpointOrder, AnAddressOfThisMachineHasANetwork)
{
  MulticastDiscovery discovery {};
  discovery.allowVirtualInterfaces = true;
  Configuration config {};
  config.discovery = discovery;

  const auto interfaces = getLocalInterfaces(config);
  if (interfaces.empty())
  {
    GTEST_SKIP() << "this machine has no network card";
  }
  EXPECT_TRUE(std::any_of(interfaces.begin(),
                          interfaces.end(),
                          [](const auto& entry) { return entry.netmask != asio::ip::address_v4::broadcast(); }));
}

}  // namespace
}  // namespace sen::components::ether
