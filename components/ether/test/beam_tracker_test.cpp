// === beam_tracker_test.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "beam_tracker.h"
#include "util.h"

// generated code
#include "stl/discovery.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"
#include "sen/kernel/util.h"

// google test
#include <gtest/gtest.h>

// asio
#include <asio/io_context.hpp>

// std
#include <chrono>
#include <cstdint>
#include <future>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::components::ether
{
namespace
{

/// A tracker fed by hand, which keeps what it finds.
class HandFedTracker final: public BeamTrackerBase
{
public:
  explicit HandFedTracker(asio::io_context& io)
    : BeamTrackerBase(
        io,
        [this](const BeamInfo& info) { found_.push_back(info); },
        [](const kernel::ProcessInfo& /*info*/) {},
        {})
  {
  }

  void start(kernel::RunApi& /*api*/) override {}

  void receive(kernel::RunApi& api, SessionPresenceBeam beam) { beamReceived(api, std::move(beam), std::nullopt); }

  [[nodiscard]] const std::vector<BeamInfo>& getFound() const noexcept { return found_; }

private:
  std::vector<BeamInfo> found_;
};

/// A beam of a program on another host that accepts connections on this port, or on none when 0.
SessionPresenceBeam makeBeam(uint16_t port)
{
  SessionPresenceBeam beam {};
  beam.info.hostId = kernel::getHostId() + 1U;
  beam.info.processId = 7U;
  beam.info.sessionName = "beamTrackerTest";
  beam.info.appName = "peer";
  beam.beamPeriod = Duration(std::chrono::seconds(1));
  if (port != 0U)
  {
    beam.endpoints.push_back({0x7F000001U, port});
  }
  return beam;
}

/// Gives the beams to the tracker from a component, since the tracker tells the kernel of a program it finds.
[[nodiscard]] bool feed(HandFedTracker& tracker, const std::vector<SessionPresenceBeam>& beams)
{
  std::promise<void> fed;
  auto done = fed.get_future();
  bool first = true;

  kernel::TestComponent component;
  component.onRun(
    [&](kernel::RunApi& api)
    {
      return api.execLoop(Duration(std::chrono::milliseconds(10)),
                          [&]()
                          {
                            if (std::exchange(first, false))
                            {
                              for (const auto& beam: beams)
                              {
                                tracker.receive(api, beam);
                              }
                              fed.set_value();
                            }
                          });
    });

  kernel::KernelConfig config;
  auto params = config.getParams();
  params.crashReportDisabled = true;
  config.setParams(std::move(params));

  kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.component.instance = &component;
  toLoad.component.info.name = "beam-tracker-test";
  toLoad.config.group = 2U;
  config.addToLoad(std::move(toLoad));

  kernel::Kernel testKernel(std::move(config));
  std::ignore = testKernel.run(kernel::KernelBlockMode::doNotBlock);
  const auto status = done.wait_for(std::chrono::seconds(10));
  testKernel.requestStop();
  return status == std::future_status::ready;
}

}  // namespace

/// @test
/// Beams of a program that stays are found once.
TEST(BeamTracker, BeamsOfAProgramThatStaysAreFoundOnce)
{
  asio::io_context io;
  HandFedTracker tracker(io);
  ASSERT_TRUE(feed(tracker, {makeBeam(5000U), makeBeam(5000U), makeBeam(5000U)}));

  EXPECT_EQ(tracker.getFound().size(), 1U);
}

/// @test
/// A program that leaves its session and comes back on another port before its beam expires is found again, there.
TEST(BeamTracker, AProgramBackOnAnotherPortIsFoundAgain)
{
  asio::io_context io;
  HandFedTracker tracker(io);
  ASSERT_TRUE(feed(tracker, {makeBeam(5000U), makeBeam(5000U), makeBeam(6000U), makeBeam(6000U)}));

  ASSERT_EQ(tracker.getFound().size(), 2U);
  EXPECT_EQ(tracker.getFound().back().endpoints.front().port, 6000U);
}

/// @test
/// An old beam that arrives beside the new ones does not take the old port back.
TEST(BeamTracker, AnOldBeamDoesNotTakeTheOldPortBack)
{
  asio::io_context io;
  HandFedTracker tracker(io);
  ASSERT_TRUE(feed(tracker, {makeBeam(5000U), makeBeam(6000U), makeBeam(5000U), makeBeam(6000U)}));

  ASSERT_EQ(tracker.getFound().size(), 2U);
  EXPECT_EQ(tracker.getFound().back().endpoints.front().port, 6000U);
}

/// @test
/// A beam without endpoints changes nothing.
TEST(BeamTracker, ABeamWithoutEndpointsChangesNothing)
{
  asio::io_context io;
  HandFedTracker tracker(io);
  ASSERT_TRUE(feed(tracker, {makeBeam(5000U), makeBeam(6000U), makeBeam(0U), makeBeam(6000U)}));

  ASSERT_EQ(tracker.getFound().size(), 2U);
  EXPECT_EQ(tracker.getFound().back().endpoints.front().port, 6000U);
}

}  // namespace sen::components::ether
