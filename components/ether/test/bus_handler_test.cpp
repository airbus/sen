// === bus_handler_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "bus_handler.h"

// component
#include "network_exclusion.h"
#include "stats.h"
#include "util.h"

// sen
#include "sen/core/base/memory_block.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/source_location.h"
#include "sen/core/base/span.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// gtest
#include <gtest/gtest.h>

// asio
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>

// std
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::components::ether
{

namespace
{

[[nodiscard]] MulticastRange makeSingleAddressRange(const std::string& address)
{
  const auto bytes = asio::ip::make_address_v4(address).to_bytes();
  return {
    ByteRange {bytes.at(0), bytes.at(0)},
    ByteRange {bytes.at(1), bytes.at(1)},
    ByteRange {bytes.at(2), bytes.at(2)},
    ByteRange {bytes.at(3), bytes.at(3)},
  };
}

/// Hands out buffers and ignores what reaches it.
class QuietListener final: public kernel::TransportListener
{
public:
  ByteBufferManager& getBufferManager() override { return bufferManager_; }

  void remoteProcessLost(kernel::ProcessId /*who*/) override {}

  void remoteParticipantJoinedBus(kernel::ParticipantAddr /*addr*/,
                                  const kernel::ProcessInfo& /*processInfo*/,
                                  kernel::BusId /*bus*/,
                                  std::string /*busName*/) override
  {
  }

  void remoteParticipantLeftBus(kernel::ParticipantAddr /*addr*/,
                                kernel::BusId /*bus*/,
                                std::string /*busName*/) override
  {
  }

  void remoteBroadcastMessageReceived(kernel::BusId /*busId*/,
                                      Span<const uint8_t> /*msg*/,
                                      ByteBufferHandle /*buffer*/) override
  {
  }

  void remoteMessageReceived(ObjectOwnerId /*to*/,
                             kernel::BusId /*busId*/,
                             Span<const uint8_t> /*msg*/,
                             ByteBufferHandle /*buffer*/,
                             bool /*ensureNotDropped*/) override
  {
  }

private:
  ByteBufferManager bufferManager_;
};

/// Keeps the names that are plotted.
class PlottedNames final: public kernel::Tracer
{
public:
  void frameStart(std::string_view /*name*/) override {}
  void frameEnd(std::string_view /*name*/) override {}
  void message(std::string_view /*name*/) override {}
  void plot(std::string_view name, float64_t /*value*/) override { names.emplace_back(name); }
  void plot(std::string_view name, int64_t /*value*/) override { names.emplace_back(name); }

  std::vector<std::string> names;  // NOLINT(misc-non-private-member-variables-in-classes)

protected:
  void zoneStart(std::string_view /*name*/, const SourceLocation& /*location*/) override {}
  void zoneEnd() override {}
};

/// Counts the bus messages of other processes that reach it.
class CountingListener final: public kernel::TransportListener
{
public:
  [[nodiscard]] std::size_t getReceived() const noexcept { return received_; }
  void clear() noexcept { received_ = 0U; }

  ByteBufferManager& getBufferManager() override { return bufferManager_; }
  void remoteProcessLost(kernel::ProcessId /*who*/) override {}
  void remoteParticipantJoinedBus(kernel::ParticipantAddr /*addr*/,
                                  const kernel::ProcessInfo& /*processInfo*/,
                                  kernel::BusId /*bus*/,
                                  std::string /*busName*/) override
  {
  }
  void remoteParticipantLeftBus(kernel::ParticipantAddr /*addr*/,
                                kernel::BusId /*bus*/,
                                std::string /*busName*/) override
  {
  }
  void remoteBroadcastMessageReceived(kernel::BusId /*busId*/,
                                      Span<const uint8_t> /*msg*/,
                                      ByteBufferHandle /*buffer*/) override
  {
    ++received_;
  }
  void remoteMessageReceived(ObjectOwnerId /*to*/,
                             kernel::BusId /*busId*/,
                             Span<const uint8_t> /*msg*/,
                             ByteBufferHandle /*buffer*/,
                             bool /*ensureNotDropped*/) override
  {
  }

private:
  ByteBufferManager bufferManager_;
  std::size_t received_ = 0U;
};

void runReady(asio::io_context& io)
{
  while (io.poll() != 0U)
  {
  }
  io.restart();  // poll() stops the context once it runs out of work
}

/// Two bus handlers on one bus: one reads, one sends. The test runs the reader's tasks by hand.
class TwoProcessesOnABus: public testing::Test
{
protected:
  TwoProcessesOnABus()
  {
    auto payload = std::make_shared<ResizableHeapBlock>();
    payload->resize(64U);
    message_ = std::move(payload);
  }

  void TearDown() override
  {
    // so that no task outlives its handler
    reader_->stop();
    other_->stop();
    runReady(io_);
    runReady(otherIo_);
  }

  void startReading() { reader_->startReading(); }

  void runOne() { std::ignore = io_.poll_one(); }

  void runAll() { runReady(io_); }

  void otherSends()
  {
    other_->broadcast(MemBlockPtr(message_));
    runReady(otherIo_);
  }

  [[nodiscard]] std::size_t getReceived() const noexcept { return listener_.getReceived(); }
  void clearReceived() noexcept { listener_.clear(); }

  /// Waits a second at most for the first message of the other process.
  [[nodiscard]] bool waitForTheFirst()
  {
    for (int i = 0; i < 100 && getReceived() == 0U; ++i)
    {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      runReady(io_);
    }
    return getReceived() != 0U;
  }

private:
  [[nodiscard]] static Configuration makeConfiguration()
  {
    Configuration config {};
    config.busConfig.multicastRange =
      MulticastRange {ByteRange {239, 239}, ByteRange {255, 255}, ByteRange {0, 0}, ByteRange {46, 46}};
    config.busConfig.multicastPort = 30996U;
    config.multicastTtl = MulticastTtl {0};  // the datagrams stay on this host
    return config;
  }

  [[nodiscard]] std::shared_ptr<BusHandler> makeHandler(const std::string& name,
                                                        uint32_t processId,
                                                        asio::io_context& io)
  {
    return BusHandler::make(1U,
                            kernel::BusId {1U},
                            name,
                            kernel::ProcessId {processId},
                            &listener_,
                            0U,
                            io,
                            config_,
                            *tracer_,
                            counters_,
                            {});
  }

private:
  Configuration config_ = makeConfiguration();
  TransportCounters counters_;
  CountingListener listener_;
  std::unique_ptr<kernel::Tracer> tracer_ = kernel::getDefaultTracerFactory()("twoProcessesOnABus");
  asio::io_context io_;
  asio::io_context otherIo_;
  std::shared_ptr<BusHandler> reader_ = makeHandler("reader", 1U, io_);
  std::shared_ptr<BusHandler> other_ = makeHandler("other", 2U, otherIo_);
  MemBlockPtr message_;
};

}  // namespace

/// @test
/// Allocates two configured buses distinct addresses from a 20-address multicast range, reports
/// no self-collisions, and computes a collision probability of 1 - exp(-1/20), below the warning
/// threshold.
/// @requirements(SEN-909)
TEST(BusHandler, LowCollisionRisk)
{
  constexpr double warningThreshold = 0.05;
  const MulticastRange range {ByteRange {239, 239}, ByteRange {192, 192}, ByteRange {0, 0}, ByteRange {0, 19}};
  const std::vector<kernel::BusAddress> configuredBusAddresses {{"session", "first"}, {"session", "second"}};

  const auto result = analyzeConfiguredMulticastBuses(configuredBusAddresses, 15000, range, {});

  ASSERT_TRUE(result.isOk());
  const auto& analysis = result.getValue();
  ASSERT_EQ(analysis.allocations.size(), 2U);
  EXPECT_EQ(analysis.usableAddressCount, 20U);
  EXPECT_TRUE(analysis.selfCollisions.empty());
  EXPECT_NE(analysis.allocations.at(0).groupAddress, analysis.allocations.at(1).groupAddress);
  EXPECT_NEAR(analysis.collisionProbability, 1.0 - std::exp(-1.0 / 20.0), 1e-12);
  EXPECT_LT(analysis.collisionProbability, warningThreshold);
}

/// @test
/// Reports the self-collision when a one-address range forces both configured buses onto
/// 239.192.0.10, computing a collision probability of 1 - exp(-1) and formatting a message that
/// names both buses, the shared address, and the sessionId and busId fields.
/// @requirements(SEN-909)
TEST(BusHandler, DetectsMulticastCollision)
{
  const auto range = makeSingleAddressRange("239.192.0.10");
  const std::vector<kernel::BusAddress> configuredBusAddresses {
    {"session", "first"},
    {"session", "second"},
    {"session", "first"},
  };

  const auto result = analyzeConfiguredMulticastBuses(configuredBusAddresses, 15000, range, {});

  ASSERT_TRUE(result.isOk());
  const auto& analysis = result.getValue();
  ASSERT_EQ(analysis.allocations.size(), 2U);
  ASSERT_EQ(analysis.selfCollisions.size(), 1U);
  EXPECT_EQ(analysis.usableAddressCount, 1U);
  EXPECT_NEAR(analysis.collisionProbability, 1.0 - std::exp(-1.0), 1e-12);
  EXPECT_EQ(analysis.allocations.at(0).groupAddress, asio::ip::make_address_v4("239.192.0.10"));
  EXPECT_EQ(analysis.allocations.at(1).groupAddress, asio::ip::make_address_v4("239.192.0.10"));

  const auto message = formatMulticastSelfCollision(analysis.selfCollisions);
  EXPECT_NE(message.find("session.first"), std::string::npos);
  EXPECT_NE(message.find("session.second"), std::string::npos);
  EXPECT_NE(message.find("239.192.0.10"), std::string::npos);
  EXPECT_NE(message.find("sessionId="), std::string::npos);
  EXPECT_NE(message.find("busId="), std::string::npos);
}

/// @test
/// Reports an error when exclusions remove the complete multicast range.
/// @requirements(SEN-909)
TEST(BusHandler, RejectsFullyExcludedRange)
{
  const auto range = makeSingleAddressRange("239.192.0.10");
  const auto onlyAddress = asio::ip::make_address_v4("239.192.0.10").to_uint();
  MulticastExclusions exclusions;
  exclusions.add(onlyAddress, onlyAddress);

  const auto result =
    analyzeConfiguredMulticastBuses({kernel::BusAddress {"session", "bus"}}, 15000, range, exclusions);

  ASSERT_TRUE(result.isError());
  EXPECT_NE(result.getError().find("no usable addresses"), std::string::npos);
}

/// @test
/// The sending queue of a bus is plotted under a name that begins with the bus's name.
/// @requirements(SEN-909)
TEST(BusHandler, PlotsItsQueueUnderItsBusName)
{
  Configuration config {};
  config.busConfig.multicastPort = 50993U;
  config.busConfig.multicastRange = makeSingleAddressRange("239.255.0.48");

  asio::io_context io;
  QuietListener listener;
  PlottedNames plotted;
  TransportCounters counters;
  MulticastExclusions exclusions;
  auto handler = BusHandler::make(
    1U, kernel::BusId {7U}, "demo", kernel::ProcessId {1U}, &listener, 0U, io, config, plotted, counters, exclusions);

  auto payload = std::make_shared<ResizableHeapBlock>();
  payload->resize(4U);
  handler->broadcast(std::move(payload));

  ASSERT_FALSE(plotted.names.empty()) << "nothing was plotted";
  for (const auto& name: plotted.names)
  {
    EXPECT_EQ(name.rfind("demo", 0U), 0U) << "plotted as '" << name << "'";
  }
}

/// @test
/// A bus handler lives until its waiting send task has run, even when nothing else holds it.
/// @requirements(SEN-909)
TEST(BusHandler, LivesUntilItsSendTaskHasRun)
{
  Configuration config {};
  config.busConfig.multicastRange = makeSingleAddressRange("239.255.0.46");
  config.busConfig.multicastPort = 50996U;
  config.multicastTtl = MulticastTtl {0};  // the datagram stays on this host

  QuietListener listener;
  TransportCounters counters;
  const auto tracer = kernel::getDefaultTracerFactory()("busHandlerTest");
  asio::io_context io;

  // it does not read, so no read holds it
  auto handler = BusHandler::make(
    1U, kernel::BusId {1U}, "bus", kernel::ProcessId {1U}, &listener, 0U, io, config, *tracer, counters, {});
  const std::weak_ptr<BusHandler> observer = handler;

  auto message = std::make_shared<ResizableHeapBlock>();
  message->resize(64U);
  handler->broadcast(std::move(message));
  handler.reset();

  ASSERT_FALSE(observer.expired());
  io.run();
  EXPECT_TRUE(observer.expired());
}

/// @test
/// One read of a bus takes several of the datagrams that wait, up to the limit, and the next reads take the others.
/// @requirements(SEN-909)
TEST_F(TwoProcessesOnABus, OneReadTakesWhatWaits)
{
  constexpr std::size_t sent = 80U;  // more than one read takes

  startReading();
  otherSends();
  if (!waitForTheFirst())
  {
    GTEST_SKIP() << "multicast does not loop back on this host";
  }
  clearReceived();

  for (std::size_t i = 0U; i < sent; ++i)
  {
    otherSends();
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(200));  // so that many wait

  runOne();
  EXPECT_GT(getReceived(), 1U);
  EXPECT_LE(getReceived(), datagramsPerRead);

  for (int i = 0; i < 100 && getReceived() < sent; ++i)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    runAll();
  }
  EXPECT_GE(getReceived(), sent);  // another test on this host can use the bus too
}

}  // namespace sen::components::ether
