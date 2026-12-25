// === send_task_test.cpp ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "bus_handler.h"
#include "discovery.h"
#include "ether_transport.h"
#include "network_exclusion.h"
#include "network_footprint.h"
#include "output_queue.h"
#include "process_handler.h"
#include "send_task.h"

// sen
#include "sen/core/base/memory_block.h"
#include "sen/core/base/span.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// google test
#include <gtest/gtest.h>

// asio
#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/post.hpp>

// std
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <numeric>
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

/// Sends up to 50 values in one task and then posts itself again, as the real handlers do.
class QueueSender
{
public:
  explicit QueueSender(asio::io_context& io): io_(io), queue_(QueueConfig {}) {}

  void push(int value)
  {
    queue_.push(std::move(value));
    sendTask_.post(io_, [this]() { send(); });
  }

  [[nodiscard]] std::size_t getSentCount() const noexcept { return sentCount_.load(std::memory_order_acquire); }

  /// Only for the i/o thread, or after it has stopped.
  [[nodiscard]] std::size_t getSendRuns() const noexcept { return sendRuns_; }
  [[nodiscard]] const std::vector<int>& getSent() const noexcept { return sent_; }

private:
  void send()
  {
    ++sendRuns_;
    std::array<int, 50> buffer {};
    const auto count = queue_.dequeueBulk(buffer.begin(), buffer.size());
    sent_.insert(sent_.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(count));
    sentCount_.fetch_add(count, std::memory_order_release);
    if (count != 0U)
    {
      sendTask_.post(io_, [this]() { send(); });
    }
  }

private:
  asio::io_context& io_;
  OutputQueue<int> queue_;
  SendTask sendTask_;
  std::vector<int> sent_;
  std::size_t sendRuns_ = 0;
  std::atomic<std::size_t> sentCount_ {0};
};

/// True if the values are 0 to count - 1, each one once.
[[nodiscard]] bool holdsEachValueOnce(std::vector<int> values, int count)
{
  std::vector<int> expected(static_cast<std::size_t>(count));
  std::iota(expected.begin(), expected.end(), 0);
  std::sort(values.begin(), values.end());
  return values == expected;
}

/// A task whose first copy throws, so that posting it fails.
class ThrowsOnFirstCopy
{
public:
  ThrowsOnFirstCopy(bool& throwNextCopy, int& runs): throwNextCopy_(throwNextCopy), runs_(runs) {}
  ThrowsOnFirstCopy(const ThrowsOnFirstCopy& other): throwNextCopy_(other.throwNextCopy_), runs_(other.runs_)
  {
    if (std::exchange(throwNextCopy_, false))
    {
      throw std::runtime_error("copy failed");
    }
  }
  ThrowsOnFirstCopy(ThrowsOnFirstCopy&& other) noexcept = default;
  ~ThrowsOnFirstCopy() = default;
  ThrowsOnFirstCopy& operator=(const ThrowsOnFirstCopy& other) = delete;
  ThrowsOnFirstCopy& operator=(ThrowsOnFirstCopy&& other) = delete;

  void operator()() const { ++runs_; }

private:
  bool& throwNextCopy_;
  int& runs_;
};

}  // namespace

/// @test
/// Four threads push while the i/o thread is busy. Only one send task waits, and every value is sent.
TEST(SendTask, PushesWhileTheThreadIsBusyLeaveOneWaitingTask)
{
  constexpr int threadCount = 4;
  constexpr int pushesPerThread = 10000;

  asio::io_context io;
  QueueSender sender(io);

  // keeps the i/o thread busy until every push is done
  std::promise<void> pushesDone;
  asio::post(io, [done = pushesDone.get_future().share()]() { done.wait(); });
  std::thread ioThread([&io]() { io.run(); });

  std::vector<std::thread> pushers;
  pushers.reserve(threadCount);
  for (int thread = 0; thread < threadCount; ++thread)
  {
    pushers.emplace_back(
      [&sender, thread]()
      {
        for (int i = 0; i < pushesPerThread; ++i)
        {
          sender.push(thread * pushesPerThread + i);
        }
      });
  }
  for (auto& pusher: pushers)
  {
    pusher.join();
  }

  // runs after the tasks that are waiting now, and before any later one
  std::size_t runsBeforeMarker = 0;
  asio::post(io, [&]() { runsBeforeMarker = sender.getSendRuns(); });

  pushesDone.set_value();
  ioThread.join();  // run() returns once the queue is empty and nothing is posted

  EXPECT_EQ(runsBeforeMarker, 1U);
  EXPECT_TRUE(holdsEachValueOnce(sender.getSent(), threadCount * pushesPerThread));
}

/// @test
/// Four threads push while the i/o thread is sending. Every value is sent.
TEST(SendTask, EveryPushIsSentWhileTheThreadRuns)
{
  constexpr int rounds = 1000;
  constexpr int threadCount = 4;
  constexpr int pushesPerThread = 100;
  constexpr auto patience = std::chrono::seconds(10);  // only a failing run waits this long

  asio::io_context io;
  auto work = asio::make_work_guard(io);
  QueueSender sender(io);
  std::thread ioThread([&io]() { io.run(); });

  for (int round = 0; round < rounds; ++round)
  {
    std::vector<std::thread> pushers;
    pushers.reserve(threadCount);
    for (int thread = 0; thread < threadCount; ++thread)
    {
      pushers.emplace_back(
        [&sender, round, thread]()
        {
          const int first = (round * threadCount + thread) * pushesPerThread;
          for (int i = 0; i < pushesPerThread; ++i)
          {
            sender.push(first + i);
          }
        });
    }
    for (auto& pusher: pushers)
    {
      pusher.join();
    }

    const auto pushed = static_cast<std::size_t>(round + 1) * threadCount * pushesPerThread;
    const auto deadline = std::chrono::steady_clock::now() + patience;
    while (sender.getSentCount() < pushed && std::chrono::steady_clock::now() < deadline)
    {
      std::this_thread::yield();
    }
    if (sender.getSentCount() != pushed)
    {
      ADD_FAILURE() << "round " << round << ": " << pushed - sender.getSentCount() << " pushed values never left";
      break;
    }
  }

  work.reset();
  ioThread.join();

  EXPECT_TRUE(holdsEachValueOnce(sender.getSent(), rounds * threadCount * pushesPerThread));
}

/// @test
/// After a post that throws, the next one posts again.
TEST(SendTask, PostsAgainAfterAPostThatThrew)
{
  asio::io_context io;
  SendTask sendTask;
  bool throwNextCopy = true;
  int runs = 0;
  const ThrowsOnFirstCopy task(throwNextCopy, runs);

  EXPECT_THROW(sendTask.post(io, task), std::runtime_error);
  sendTask.post(io, task);
  io.run();

  EXPECT_EQ(runs, 1);
}

namespace
{

/// Does nothing. The handlers need a listener only for its buffers.
class SilentListener final: public kernel::TransportListener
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

/// A bus handler and a process handler whose tasks the test runs one at a time.
class SendTurnsTest: public testing::Test
{
protected:
  static constexpr std::size_t pushesPerTurn = 100;  // a send task takes 50 for a bus, 10 for a process
  static constexpr std::size_t floodTurns = 20;
  static constexpr std::size_t maxTurns = 10;
  static constexpr std::size_t giveUpTurns = 200;

  SendTurnsTest()
    : discovery_(DiscoverySystem::make(config_, discoveryIo_))
    , runtimeFootprint_(std::make_shared<RuntimeNetworkFootprintState>(config_, exclusions_))
    , transport_(std::make_unique<EtherTransport>(config_,
                                                  "sendTurnsTest",
                                                  "sendTurnsTest",
                                                  discovery_,
                                                  nullptr,
                                                  exclusions_,
                                                  runtimeFootprint_))
    , tracer_(kernel::getDefaultTracerFactory()("sendTurnsTest"))
  {
    asio::ip::tcp::acceptor acceptor(io_, {asio::ip::address_v4::loopback(), 0});
    peer_.connect(acceptor.local_endpoint());
    asio::ip::tcp::socket socket(io_);
    acceptor.accept(socket);

    process_ = ProcessHandler::make(transport_.get(), &listener_, std::move(socket), io_, *tracer_);
    bus_ = BusHandler::make(1U,
                            kernel::BusId {1U},
                            "sendTurnsTest",
                            kernel::ProcessId {1U},
                            &listener_,
                            0U,
                            io_,
                            config_,
                            *tracer_,
                            transport_->getCounters(),
                            exclusions_.multicast);

    auto payload = std::make_shared<ResizableHeapBlock>();
    payload->resize(64U);
    payload_ = std::move(payload);
  }

  void TearDown() override
  {
    // run what is left, so that no task outlives its handler
    runAll();
  }

  void pushToBus() { bus_->broadcast(MemBlockPtr(payload_)); }
  void pushDirect() { process_->sendBusMessageUnicast(to_, busId_, payload_); }
  void pushConfirmed() { process_->sendBusMessageConfirmed(to_, busId_, payload_); }
  [[nodiscard]] std::size_t getTcpSentBytes() const { return transport_->getCounters().tcpSentBytes; }

  /// Runs at most one task.
  void runOne() { std::ignore = io_.poll_one(); }

  /// Runs all waiting tasks.
  void runAll()
  {
    while (io_.poll() != 0U)
    {
    }
    io_.restart();  // poll() stops the context once it runs out of work
  }

  /// Pushes many best-effort messages, then runs one task.
  void turn(const std::function<void()>& pushBestEffort)
  {
    for (std::size_t i = 0; i < pushesPerTurn; ++i)
    {
      pushBestEffort();
    }
    runOne();
  }

  /// Counts how many turns a confirmed message needs to leave while best-effort messages keep coming.
  [[nodiscard]] std::size_t countTurnsForConfirmed(const std::function<void()>& pushBestEffort)
  {
    for (std::size_t i = 0; i < floodTurns; ++i)
    {
      turn(pushBestEffort);
    }

    pushConfirmed();

    std::size_t turns = 0;
    while (getTcpSentBytes() == 0U && turns < giveUpTurns)
    {
      turn(pushBestEffort);
      ++turns;
    }
    return turns;
  }

private:
  [[nodiscard]] static Configuration makeConfiguration()
  {
    Configuration config {};
    config.discovery = TcpDiscovery {};
    config.busOutQueue.maxSize = 100U;  // most of the flood is dropped; each dropped push posted a task too
    config.busConfig.multicastRange =
      MulticastRange {ByteRange {239, 239}, ByteRange {255, 255}, ByteRange {0, 0}, ByteRange {45, 45}};
    config.busConfig.multicastPort = 50995U;
    config.multicastTtl = MulticastTtl {0};  // the datagrams stay on this host
    return config;
  }

private:
  Configuration config_ = makeConfiguration();
  NetworkExclusions exclusions_;
  asio::io_context discoveryIo_;
  std::shared_ptr<DiscoverySystem> discovery_;
  std::shared_ptr<RuntimeNetworkFootprintState> runtimeFootprint_;
  std::unique_ptr<EtherTransport> transport_;
  std::unique_ptr<kernel::Tracer> tracer_;
  SilentListener listener_;
  asio::io_context io_;
  asio::ip::tcp::socket peer_ {io_};
  std::shared_ptr<ProcessHandler> process_;
  std::shared_ptr<BusHandler> bus_;
  MemBlockPtr payload_;
  kernel::ParticipantAddr to_ {};
  kernel::BusId busId_ {1U};
};

}  // namespace

/// @test
/// A confirmed message leaves soon, even when messages to the bus come faster than they can be sent.
TEST_F(SendTurnsTest, ConfirmedMessageLeavesDuringABusFlood)
{
  const auto turns = countTurnsForConfirmed([this]() { pushToBus(); });
  EXPECT_LE(turns, maxTurns);
}

/// @test
/// The same when the messages go directly to one process.
TEST_F(SendTurnsTest, ConfirmedMessageLeavesDuringADirectFlood)
{
  // the UDP socket is not open here, so these messages fail to send, but the turns still count
  const auto turns = countTurnsForConfirmed([this]() { pushDirect(); });
  EXPECT_LE(turns, maxTurns);
}

/// @test
/// Confirmed messages pushed while others are being sent all leave.
TEST_F(SendTurnsTest, EveryConfirmedMessageLeavesWhileATransferIsUnderWay)
{
  constexpr std::size_t rounds = 100;
  constexpr std::size_t pushesPerRound = 3;

  pushConfirmed();
  runAll();
  const auto messageBytes = getTcpSentBytes();
  ASSERT_NE(messageBytes, 0U);

  for (std::size_t i = 0; i < rounds; ++i)
  {
    for (std::size_t j = 0; j < pushesPerRound; ++j)
    {
      pushConfirmed();
    }
    runOne();
  }
  runAll();

  EXPECT_EQ(getTcpSentBytes(), (1U + rounds * pushesPerRound) * messageBytes);
}

}  // namespace sen::components::ether
