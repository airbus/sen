// === beamer_test.cpp =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "beamer.h"
#include "discovery.h"
#include "ether_transport.h"
#include "network_exclusion.h"
#include "network_footprint.h"
#include "tcp_beamer.h"
#include "util.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/discovery.stl.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/kernel/util.h"

// google test
#include <gtest/gtest.h>

// asio
#include <asio/buffer.hpp>
#include <asio/error_code.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/read.hpp>  // NOLINT(misc-include-cleaner)

// std
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace sen::components::ether
{

/// Reads which endpoints a beamer announces, and sends its beams.
class BeamerTestAccess
{
public:
  [[nodiscard]] static std::vector<uint16_t> portsOf(const BeamerBase& beamer)
  {
    std::vector<uint16_t> result;
    result.reserve(beamer.beams_.size());
    for (const auto& elem: beamer.beams_)
    {
      result.push_back(elem.beam.endpoints.front().port);
    }
    return result;
  }

  [[nodiscard]] static const BeamerBase& beamerOf(const DiscoverySystem& discovery) { return *discovery.beamer_; }

  /// Sends one beam as the timer would.
  static void send(BeamerBase& beamer, const std::vector<uint8_t>& beam) { beamer.sendBeam(beam); }
};

namespace
{

/// A beamer that sends nothing.
class SilentBeamer final: public BeamerBase
{
public:
  explicit SilentBeamer(asio::io_context& io): BeamerBase(io, Duration(std::chrono::seconds(1))) {}

protected:
  void sendBeam(const std::vector<uint8_t>& /*beam*/) override {}
};

EnpointList acceptingAt(uint16_t port)
{
  EnpointList endpoints;
  endpoints.push_back({0x7F000001U, port});
  return endpoints;
}

uint16_t findFreePort(asio::io_context& io)
{
  const asio::ip::tcp::acceptor probe(io, asio::ip::tcp::endpoint(asio::ip::tcp::v4(), 0));
  return probe.local_endpoint().port();
}

}  // namespace

/// @test
/// A session opened again before its earlier opening has stopped is announced once, with its new port.
TEST(Beamer, ASessionOpenedAgainIsAnnouncedOnce)
{
  asio::io_context io;
  SilentBeamer beamer(io);

  beamer.startBeaming("beamerTest", acceptingAt(1000U));
  beamer.startBeaming("beamerTest", acceptingAt(2000U));
  EXPECT_EQ(BeamerTestAccess::portsOf(beamer), std::vector<uint16_t> {2000U});
}

/// @test
/// The late stop of a session's earlier opening leaves the announcement of the new one.
TEST(Beamer, ALateStopLeavesTheNewAnnouncement)
{
  asio::io_context io;
  SilentBeamer beamer(io);
  const auto info = kernel::getOwnProcessInfo("beamerTest");

  beamer.startBeaming(info.sessionName, acceptingAt(1000U));
  beamer.startBeaming(info.sessionName, acceptingAt(2000U));
  beamer.stopBeaming(info, acceptingAt(1000U));
  EXPECT_EQ(BeamerTestAccess::portsOf(beamer), std::vector<uint16_t> {2000U});

  beamer.stopBeaming(info, acceptingAt(2000U));
  EXPECT_TRUE(BeamerTestAccess::portsOf(beamer).empty());
}

/// @test
/// On a fixed port, an earlier transport destroyed after the session opened again leaves the new announcement.
TEST(Beamer, AnEarlierTransportDestroyedLateLeavesTheNewAnnouncement)
{
  asio::io_context io;
  const auto port = findFreePort(io);
  Configuration config {};
  config.discovery = TcpDiscovery {};
  PortConfig ports {};
  ports.tcpAcceptor = PinnedPort {port};
  config.portConfig = ports;
  const NetworkExclusions exclusions;
  const auto footprint = std::make_shared<RuntimeNetworkFootprintState>(config, exclusions);
  const auto discovery = DiscoverySystem::make(config, io);
  const auto open = [&]()
  {
    auto transport =
      std::make_unique<EtherTransport>(config, "beamerTest", "beamerTest", discovery, nullptr, exclusions, footprint);
    transport->start(nullptr);
    return transport;
  };

  auto earlier = open();
  earlier->stop();
  const auto again = open();
  earlier.reset();

  EXPECT_EQ(BeamerTestAccess::portsOf(BeamerTestAccess::beamerOf(*discovery)), std::vector<uint16_t> {port});
  again->stop();
}

/// @test
/// The hub gets a beam as it was when it was sent, also when it reads it only after the beam has ended.
TEST(Beamer, aBeamThatEndsWhileTheHubIsSlowArrivesWhole)
{
  asio::io_context io;
  asio::ip::tcp::acceptor acceptor(io, {asio::ip::address_v4::loopback(), 0});
  asio::ip::tcp::socket socket(io);
  socket.connect(acceptor.local_endpoint());
  auto hub = acceptor.accept();
  TcpBeamer beamer(io, socket, std::chrono::seconds(1));
  beamer.setConnected(true);

  // more than a connection takes that nobody reads, so a part of it is still to be sent when its memory changes
  constexpr std::size_t size = 32U * 1024U * 1024U;
  std::vector<uint8_t> beam(size, 1U);
  BeamerTestAccess::send(beamer, beam);
  io.poll();
  std::fill(beam.begin(), beam.end(), uint8_t {2U});

  std::vector<uint8_t> received(beamHeaderSize + size);
  bool isComplete = false;
  asio::async_read(  // NOLINT(misc-include-cleaner)
    hub,
    asio::buffer(received),
    [&](const asio::error_code& error, std::size_t /*count*/) { isComplete = !error; });
  io.restart();
  io.run_for(std::chrono::seconds(30));
  ASSERT_TRUE(isComplete);
  EXPECT_EQ(std::count(received.begin() + beamHeaderSize, received.end(), uint8_t {1U}), size);
}

}  // namespace sen::components::ether
