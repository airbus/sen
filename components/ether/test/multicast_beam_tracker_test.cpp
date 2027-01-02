// === multicast_beam_tracker_test.cpp =================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "multicast_beam_tracker.h"
#include "util.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/discovery.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// google test
#include <gtest/gtest.h>

// asio
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/udp.hpp>

// std
#include <array>
#include <chrono>
#include <cstdint>
#include <future>
#include <vector>

namespace sen::components::ether
{
namespace
{

constexpr auto* group = "239.255.0.77";

[[nodiscard]] uint16_t findFreePort(asio::io_context& io)
{
  const asio::ip::udp::socket socket(io, asio::ip::udp::endpoint(asio::ip::udp::v4(), 0U));
  return socket.local_endpoint().port();
}

[[nodiscard]] std::vector<uint8_t> makeBeam(uint32_t processId)
{
  SessionPresenceBeam beam {};
  beam.protocolVersion = static_cast<uint16_t>(etherProtocolVersion);
  beam.info.hostId = 1U;
  beam.info.processId = processId;
  beam.beamPeriod = Duration {std::chrono::minutes(1)};
  beam.endpoints.push_back({0U, 4242U});
  beam.endpoints.push_back({asio::ip::address_v4::loopback().to_uint(), 4242U});

  std::vector<uint8_t> bytes;
  ResizableBufferWriter writer(bytes);
  OutputStream out(writer);
  SerializationTraits<SessionPresenceBeam>::write(out, beam);
  return bytes;
}

/// Sends the beam of a program twice and that of another one, until the tracker has reported two, and returns these.
[[nodiscard]] std::vector<BeamInfo> hear(kernel::RunApi& api, asio::ip::udp::socket& speaker, asio::io_context& io)
{
  MulticastDiscovery discovery {};
  discovery.mcastGroup = group;
  discovery.port = findFreePort(io);
  Configuration config {};
  config.discovery = discovery;

  std::vector<BeamInfo> found;
  MulticastBeamTracker tracker(
    io,
    config,
    [&found](const BeamInfo& beam) { found.push_back(beam); },
    [](const kernel::ProcessInfo& /*process*/) {});
  tracker.start(api);

  speaker.connect({asio::ip::make_address_v4(group), discovery.port});
  const std::array beams {makeBeam(1U), makeBeam(1U), makeBeam(2U)};
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (found.size() < 2U && std::chrono::steady_clock::now() < end)
  {
    for (const auto& beam: beams)
    {
      speaker.send(asio::buffer(beam));
    }
    io.run_one_for(std::chrono::milliseconds(100));
  }
  return found;
}

/// @test
/// A beam tells from which address it came. An address 0.0.0.0 in it leads nowhere and is left out, and does not make a
/// program a new one when it beams again.
TEST(MulticastBeamTracker, ABeamHasItsSenderAndTheAddressesThatLeadSomewhere)
{
  std::promise<void> done;
  kernel::TestComponent component;
  component.onRun(
    [&done](kernel::RunApi& api)
    {
      asio::io_context io;
      asio::ip::udp::socket speaker(io, asio::ip::udp::endpoint(asio::ip::udp::v4(), 0U));
      EnpointList expected;
      expected.push_back({asio::ip::address_v4::loopback().to_uint(), 4242U});
      uint32_t number = 0U;
      for (const auto& beam: hear(api, speaker, io))
      {
        ++number;
        EXPECT_EQ(beam.process.processId, number);
        EXPECT_EQ(beam.sender, speaker.local_endpoint().address().to_v4());
        EXPECT_EQ(beam.endpoints, expected);
      }
      EXPECT_EQ(number, 2U);
      done.set_value();
      return api.execLoop(std::chrono::seconds(1), []() {});
    });

  const kernel::TestKernel kernel(&component);
  done.get_future().wait();
}

}  // namespace
}  // namespace sen::components::ether
