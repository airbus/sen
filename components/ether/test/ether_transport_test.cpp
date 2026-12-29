// === ether_transport_test.cpp ========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "closed_connection.h"
#include "discovery.h"
#include "ether_transport.h"
#include "log_lines.h"
#include "network_exclusion.h"
#include "network_footprint.h"
#include "silent_listener.h"

// sen
#include "sen/core/base/memory_block.h"
#include "sen/core/base/scope_guard.h"
#include "sen/core/base/span.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"
#include "stl/sen/kernel/network_footprint.stl.h"

// google test
#include <gtest/gtest.h>

// asio
#include <asio/buffer.hpp>
#include <asio/error_code.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/multicast.hpp>
#include <asio/ip/udp.hpp>

// std
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::components::ether
{

namespace
{

class EtherTransportTest: public testing::Test
{
protected:
  EtherTransportTest()
    : discovery_(DiscoverySystem::make(config_, discoveryIo_))
    , runtimeFootprint_(std::make_shared<RuntimeNetworkFootprintState>(config_, exclusions_))
  {
  }

  [[nodiscard]] static Configuration makeConfiguration()
  {
    Configuration config {};
    config.discovery = TcpDiscovery {};
    return config;
  }

  [[nodiscard]] std::unique_ptr<EtherTransport> makeTransport() const
  {
    return std::make_unique<EtherTransport>(
      config_, "etherTransportTest", "etherTransportTest", discovery_, nullptr, exclusions_, runtimeFootprint_);
  }

  /// A transport that can also hold connections.
  [[nodiscard]] std::unique_ptr<EtherTransport> makeConnectingTransport() const
  {
    return std::make_unique<EtherTransport>(config_,
                                            "etherTransportTest",
                                            "etherTransportTest",
                                            discovery_,
                                            kernel::getDefaultTracerFactory()("etherTransportTest"),
                                            exclusions_,
                                            runtimeFootprint_);
  }

  /// Changes the configuration as if its network card had gone away, on the transport's thread, which reads it.
  void loseTheCard(EtherTransport& transport)
  {
    std::promise<void> done;
    std::ignore = transport.startTimer(std::chrono::milliseconds(0),
                                       [&]()
                                       {
                                         config_.networkDevice = "noSuchCard";
                                         done.set_value();
                                       });
    done.get_future().wait();
  }

  /// Where the running transport accepts connections.
  [[nodiscard]] uint16_t getAcceptorPort() const
  {
    for (const auto& port: runtimeFootprint_->snapshot().ports)
    {
      if (port.kind == kernel::NetworkFootprintPortKind::tcpAcceptor && port.value.has_value())
      {
        return std::get<uint16_t>(*port.value);
      }
    }
    throw std::logic_error("the transport accepts no connections");
  }

private:
  Configuration config_ = makeConfiguration();
  NetworkExclusions exclusions_;
  asio::io_context discoveryIo_;
  std::shared_ptr<DiscoverySystem> discovery_;
  std::shared_ptr<RuntimeNetworkFootprintState> runtimeFootprint_;
};

}  // namespace

/// @test
/// Clears a pending one-hour timer on stop, so stop completes without throwing and a later
/// cancelTimer with the old timer id returns false.
/// @requirements(SEN-365, SEN-908)
TEST_F(EtherTransportTest, ClearPendingTimers)
{
  auto transport = makeTransport();
  transport->start(nullptr);

  auto timerId = transport->startTimer(std::chrono::hours(1), []() {});

  EXPECT_NO_THROW(transport->stop());
  EXPECT_FALSE(transport->cancelTimer(timerId));
}

/// @test
/// Stops from a callback running in the transport executor without freeing the io_context under
/// asio::io_context::run(). The executor can then return and be joined by final cleanup.
/// @requirements(SEN-365, SEN-908)
TEST_F(EtherTransportTest, StopFromExecutorThreadKeepsSchedulerAlive)
{
  auto transport = makeTransport();
  transport->start(nullptr);

  std::promise<void> stopped;
  auto stoppedFuture = stopped.get_future();
  ASSERT_NE(transport->startTimer(std::chrono::milliseconds(0),
                                  [&transport, &stopped]()
                                  {
                                    transport->stop();
                                    stopped.set_value();
                                  }),
            TimerId {0ULL});

  ASSERT_EQ(stoppedFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);
  EXPECT_NO_THROW(transport->stop());
}

/// @test
/// Waits for a running handler before destroying scheduler-owned timers, while handlers already
/// queued behind it are abandoned after io_context::stop().
/// @requirements(SEN-365, SEN-908)
TEST_F(EtherTransportTest, StopWaitsForRunningHandlerAndDropsQueuedHandlers)
{
  auto transport = makeTransport();
  transport->start(nullptr);

  std::mutex callbackMutex;
  std::condition_variable callbackCondition;
  bool callbackEntered = false;
  bool releaseCallback = false;
  std::atomic<unsigned int> callbacks {0U};

  ASSERT_NE(transport->startTimer(std::chrono::milliseconds(0),
                                  [&]()
                                  {
                                    ++callbacks;
                                    std::unique_lock lock(callbackMutex);
                                    callbackEntered = true;
                                    callbackCondition.notify_one();
                                    callbackCondition.wait(lock, [&]() { return releaseCallback; });
                                  }),
            TimerId {0ULL});

  {
    std::unique_lock lock(callbackMutex);
    if (!callbackCondition.wait_for(lock, std::chrono::seconds(5), [&]() { return callbackEntered; }))
    {
      releaseCallback = true;
      lock.unlock();
      callbackCondition.notify_one();
      transport->stop();
      FAIL() << "transport executor did not invoke the timer callback";
    }
  }

  constexpr unsigned int queuedHandlerCount = 64U;
  for (unsigned int index = 0; index < queuedHandlerCount; ++index)
  {
    ASSERT_NE(transport->startTimer(std::chrono::milliseconds(0), [&callbacks]() { ++callbacks; }), TimerId {0ULL});
  }

  auto stopFuture = std::async(std::launch::async, [&transport]() { transport->stop(); });
  EXPECT_EQ(stopFuture.wait_for(std::chrono::milliseconds(50)), std::future_status::timeout);

  {
    std::lock_guard lock(callbackMutex);
    releaseCallback = true;
  }
  callbackCondition.notify_one();

  ASSERT_EQ(stopFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);
  EXPECT_EQ(callbacks, 1U);
}

/// @test
/// Races timer creation and cancellation with expiry and shutdown. Timer creation either completes
/// before the context is cleared or returns the invalid id after shutdown; it never dereferences a
/// context concurrently being destroyed.
/// @requirements(SEN-365, SEN-908)
TEST_F(EtherTransportTest, TimerOperationsRemainSafeDuringShutdown)
{
  auto transport = makeTransport();
  transport->start(nullptr);

  constexpr unsigned int timerCount = 512U;
  std::atomic<unsigned int> callbacks {0U};
  std::vector<TimerId> timerIds;
  timerIds.reserve(timerCount);
  for (unsigned int index = 0; index < timerCount; ++index)
  {
    timerIds.push_back(transport->startTimer(std::chrono::milliseconds(index % 2U), [&callbacks]() { ++callbacks; }));
  }

  std::thread canceller(
    [&]()
    {
      for (const auto id: timerIds)
      {
        std::ignore = transport->cancelTimer(id);
      }
    });

  // Without a pause this loop can keep the locks from the stop for a long time.
  constexpr unsigned int timersBetweenPauses = 64U;
  std::atomic<bool> stopCreatingTimers {false};
  std::thread creator(
    [&]()
    {
      for (unsigned int created = 1U; !stopCreatingTimers; ++created)
      {
        const auto id = transport->startTimer(std::chrono::hours(1), []() {});
        if (id != TimerId {0ULL})
        {
          std::ignore = transport->cancelTimer(id);
        }
        if (created % timersBetweenPauses == 0U)
        {
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
      }
    });

  transport->stop();
  stopCreatingTimers = true;
  canceller.join();
  creator.join();

  EXPECT_EQ(transport->startTimer(std::chrono::hours(1), []() {}), TimerId {0ULL});
  EXPECT_LE(callbacks, timerCount);
}

/// A transport that has joined bus 7, whose group is 239.255.0.50, port 50997.
class EtherTransportSendTest: public ::testing::Test
{
protected:
  static constexpr uint16_t port = 50997U;
  static constexpr std::size_t kernelHeaderSize = 17U;
  static constexpr std::size_t busHeaderSize = 8U;

  void SetUp() override
  {
    config_.discovery = TcpDiscovery {};
    config_.busConfig.multicastPort = port;
    config_.busConfig.multicastRange =
      MulticastRange {ByteRange {239U, 239U}, ByteRange {255U, 255U}, ByteRange {0U, 0U}, ByteRange {50U, 50U}};
    discovery_ = DiscoverySystem::make(config_, discoveryIo_);
    footprint_ = std::make_shared<RuntimeNetworkFootprintState>(config_, exclusions_);
    transport_ = std::make_unique<EtherTransport>(config_,
                                                  "etherTransportSendTest",
                                                  "etherTransportSendTest",
                                                  discovery_,
                                                  kernel::getDefaultTracerFactory()("etherTransportSendTest"),
                                                  exclusions_,
                                                  footprint_);
    transport_->start(&listener_);
    transport_->localParticipantJoinedBus(ObjectOwnerId {1U}, bus_, "demo");
  }

  void TearDown() override { transport_->stop(); }

  /// Sends a best-effort message to the bus as the kernel does: its header, and its data in a pooled block.
  std::shared_ptr<FixedMemoryBlock> send(std::size_t dataSize)
  {
    auto block = pool_->getBlockPtr();
    block->resize(dataSize);
    auto header = std::make_shared<ResizableHeapBlock>();
    header->resize(kernelHeaderSize);
    kernel::ParticipantAddr to {};
    transport_->sendTo(to, bus_, TransportMode::multicast, header, block);
    return block;
  }

  [[nodiscard]] EtherTransport& getTransport() const { return *transport_; }

private:
  Configuration config_ {};
  NetworkExclusions exclusions_;
  asio::io_context discoveryIo_;
  std::shared_ptr<DiscoverySystem> discovery_;
  std::shared_ptr<RuntimeNetworkFootprintState> footprint_;
  SilentListener listener_;
  std::unique_ptr<EtherTransport> transport_;
  kernel::BusId bus_ {7U};
  std::shared_ptr<FixedMemoryBlockPool<kernel::maxBestEffortMessageSize>> pool_ =
    FixedMemoryBlockPool<kernel::maxBestEffortMessageSize>::make();
};

/// @test
/// A best-effort message that waits to be sent keeps a copy of its own bytes, not the pooled block as large as the
/// largest datagram that it was written into.
/// @requirements(SEN-365, SEN-908)
TEST_F(EtherTransportSendTest, AWaitingBestEffortMessageKeepsOnlyItsBytes)
{
  // The transport's own thread is held, so that nothing is sent while the test looks.
  std::promise<void> entered;
  std::promise<void> release;
  auto released = release.get_future().share();
  auto releaseOnExit = sen::makeScopeGuard([&release]() { release.set_value(); });
  ASSERT_NE(getTransport().startTimer(std::chrono::milliseconds(0),
                                      [&entered, released]()
                                      {
                                        entered.set_value();
                                        released.wait();
                                      }),
            TimerId {0ULL});
  ASSERT_EQ(entered.get_future().wait_for(std::chrono::seconds(5)), std::future_status::ready);

  const auto block = send(100U);
  EXPECT_EQ(block.use_count(), 1) << "the waiting message keeps the pooled block";
}

/// @test
/// A best-effort message whose header and data together exceed the largest best-effort message is refused, and one
/// of exactly that size is taken.
/// @requirements(SEN-365, SEN-908)
TEST_F(EtherTransportSendTest, ABestEffortMessageIsRefusedPastTheLargestSize)
{
  const auto largestData = kernel::maxBestEffortMessageSize - kernelHeaderSize;
  EXPECT_NO_THROW(std::ignore = send(largestData));
  EXPECT_ANY_THROW(std::ignore = send(largestData + 1U));
}

/// @test
/// A best-effort message goes out as one datagram of the bus's header, the kernel's header and the data: one that
/// fits in an IPv4 datagram arrives whole at another reader of the group, and one a byte larger does not.
/// @requirements(SEN-365, SEN-908)
TEST_F(EtherTransportSendTest, ABestEffortMessageIsOneDatagramUpToTheIpv4Limit)
{
#ifdef __APPLE__
  GTEST_SKIP() << "macOS gives a UDP socket room to send 9,216 bytes, so no datagram near the limit leaves";
#endif
  constexpr std::size_t largestIpv4Datagram = 65507U;
  const auto largestData = largestIpv4Datagram - busHeaderSize - kernelHeaderSize;

  asio::io_context io;
  asio::ip::udp::socket reader(io);
  const auto group = asio::ip::make_address_v4("239.255.0.50");
  reader.open(asio::ip::udp::v4());
  reader.set_option(asio::ip::udp::socket::reuse_address(true));
#ifdef _WIN32
  reader.bind(asio::ip::udp::endpoint(asio::ip::address_v4::any(), port));
#else
  reader.bind(asio::ip::udp::endpoint(group, port));
#endif
  reader.set_option(asio::ip::multicast::join_group(group));

  std::vector<uint8_t> datagram(largestIpv4Datagram + 1U);
  auto next = [&]() -> std::size_t
  {
    std::size_t received = 0U;
    reader.async_receive(asio::buffer(datagram),
                         [&received](const asio::error_code& error, std::size_t size)
                         {
                           if (!error)
                           {
                             received = size;
                           }
                         });
    io.restart();
    io.run_for(std::chrono::seconds(5));
    if (received == 0U)
    {
      reader.cancel();
      io.restart();
      io.run();
    }
    return received;
  };

  std::ignore = send(largestData);
  EXPECT_EQ(next(), largestIpv4Datagram);

  // One byte more is lost on the way out, so the next datagram to arrive is the small one sent after it.
  constexpr std::size_t smallData = 10U;
  std::ignore = send(largestData + 1U);
  std::ignore = send(smallData);
  EXPECT_EQ(next(), busHeaderSize + kernelHeaderSize + smallData);
}

#ifdef __linux__

/// @test
/// A connection that cannot be bound to the network card is closed with a warning, and the next one is accepted again.
TEST_F(EtherTransportTest, GoesOnAcceptingWhenItsCardIsGone)
{
  const LogLines log;
  SilentListener listener;
  auto transport = makeConnectingTransport();
  transport->start(&listener);
  loseTheCard(*transport);

  asio::io_context io;
  EXPECT_TRUE(isClosedByTheOther(io, getAcceptorPort()));
  EXPECT_TRUE(isClosedByTheOther(io, getAcceptorPort()));

  transport->stop();  // the last line may come after the last close
  EXPECT_EQ(log.count("closed a connection from another program"), 2U);
  EXPECT_EQ(log.count("i/o thread error"), 0U);
}

#endif

}  // namespace sen::components::ether
