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
#include "util.h"

// sen
#include "sen/core/base/memory_block.h"
#include "sen/core/base/scope_guard.h"
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/runtime.stl.h"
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
#include <asio/ip/tcp.hpp>
#include <asio/ip/udp.hpp>
#include <asio/read.hpp>   // NOLINT(misc-include-cleaner)
#include <asio/write.hpp>  // NOLINT(misc-include-cleaner)

// std
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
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

  /// A transport that can also hold connections, and says after this time that a process has not connected.
  [[nodiscard]] std::unique_ptr<EtherTransport> makeTransport(
    std::chrono::steady_clock::duration connectionPatience) const
  {
    return std::make_unique<EtherTransport>(config_,
                                            "etherTransportTest",
                                            "etherTransportTest",
                                            discovery_,
                                            kernel::getDefaultTracerFactory()("etherTransportTest"),
                                            exclusions_,
                                            runtimeFootprint_,
                                            connectionPatience);
  }

  /// The beam period of the configuration, by which the transport reckons how long another side may need.
  void setBeamPeriod(std::chrono::milliseconds period)
  {
    std::get<TcpDiscovery>(config_.discovery).beamPeriod = period;
  }

private:
  Configuration config_ = makeConfiguration();
  NetworkExclusions exclusions_;
  asio::io_context discoveryIo_;
  std::shared_ptr<DiscoverySystem> discovery_;
  std::shared_ptr<RuntimeNetworkFootprintState> runtimeFootprint_;
};

/// The beam of a process that has to connect to the transport, because its number is the higher one.
[[nodiscard]] BeamInfo makeBeam(const EtherTransport& transport, uint32_t number)
{
  BeamInfo beam {};
  beam.process = transport.getOwnInfo();
  beam.process.processId += number;
  beam.process.appName = "process" + std::to_string(number);
  beam.process.hostName = "otherHost";
  beam.endpoints.push_back({asio::ip::make_address_v4("192.0.2.7").to_uint(), 4242U});
  return beam;
}

/// The other end of a connection to a transport, played by hand.
class RemoteProcess
{
public:
  RemoteProcess(asio::io_context& io, uint16_t port): socket_(io)
  {
    socket_.connect({asio::ip::address_v4::loopback(), port});
  }

  /// Takes a connection of the transport.
  explicit RemoteProcess(asio::ip::tcp::socket socket): socket_(std::move(socket)) {}

  [[nodiscard]] asio::ip::tcp::socket& getSocket() noexcept { return socket_; }

  /// Says who it is.
  void sayHello(const kernel::ProcessInfo& info)
  {
    Hello hello {};
    hello.info = info;
    hello.udpPort = 4243U;
    hello.version.kernel = kernel::getKernelProtocolVersion();
    hello.version.ether = etherProtocolVersion;
    send(ControlMessage {hello});
  }

  /// Says who it is, and returns once the transport has taken note of it.
  void introduce(const kernel::ProcessInfo& info)
  {
    sayHello(info);
    while (!std::holds_alternative<Ready>(receive()))
    {
      // the transport says hello first
    }
  }

private:
  static constexpr uint8_t controlMessage = 1U;

  void send(const ControlMessage& message)
  {
    std::vector<uint8_t> bytes;
    ResizableBufferWriter writer(bytes);
    OutputStream out(writer);
    out.writeUInt8(controlMessage);
    out.writeUInt32(SerializationTraits<ControlMessage>::serializedSize(message));
    SerializationTraits<ControlMessage>::write(out, message);
    asio::write(socket_, asio::buffer(bytes));  // NOLINT(misc-include-cleaner)
  }

  [[nodiscard]] ControlMessage receive()
  {
    std::array<uint8_t, 5U> header {};
    asio::read(socket_, asio::buffer(header));  // NOLINT(misc-include-cleaner)

    uint8_t category = 0U;
    uint32_t size = 0U;
    InputStream in(header);
    in.readUInt8(category);
    in.readUInt32(size);

    std::vector<uint8_t> payload(size);
    asio::read(socket_, asio::buffer(payload));  // NOLINT(misc-include-cleaner)
    return readFromBuffer<ControlMessage>(payload);
  }

private:
  asio::ip::tcp::socket socket_;
};

/// A program that the transport has to connect to, at one of these ports of this machine.
[[nodiscard]] BeamInfo makeBeamAt(const EtherTransport& transport, const std::vector<uint16_t>& ports)
{
  BeamInfo beam {};
  beam.process = transport.getOwnInfo();
  beam.process.processId -= 1U;
  for (const auto port: ports)
  {
    beam.endpoints.push_back({asio::ip::address_v4::loopback().to_uint(), port});
  }
  return beam;
}

/// Waits for the transport to connect here.
[[nodiscard]] std::optional<RemoteProcess> waitForTransport(asio::io_context& io, asio::ip::tcp::acceptor& acceptor)
{
  std::optional<RemoteProcess> result;
  acceptor.async_accept(
    [&](const asio::error_code& error, asio::ip::tcp::socket socket)
    {
      if (!error)
      {
        result.emplace(std::move(socket));
      }
    });
  io.restart();
  io.run_for(std::chrono::seconds(30));
  acceptor.cancel();
  io.restart();
  io.poll();
  return result;
}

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

constexpr std::size_t largestIpv4Datagram = 65507U;

/// Another reader of the group 239.255.0.50.
class GroupReader
{
public:
  explicit GroupReader(uint16_t port)
  {
    const auto group = asio::ip::make_address_v4("239.255.0.50");
    socket_.open(asio::ip::udp::v4());
    socket_.set_option(asio::ip::udp::socket::reuse_address(true));
#ifdef _WIN32
    socket_.bind(asio::ip::udp::endpoint(asio::ip::address_v4::any(), port));
#else
    socket_.bind(asio::ip::udp::endpoint(group, port));
#endif
    socket_.set_option(asio::ip::multicast::join_group(group));
  }

  /// The size of the next datagram, or 0 when none arrives within five seconds.
  [[nodiscard]] std::size_t next()
  {
    std::size_t received = 0U;
    socket_.async_receive(asio::buffer(datagram_),
                          [&received](const asio::error_code& error, std::size_t size)
                          {
                            if (!error)
                            {
                              received = size;
                            }
                          });
    io_.restart();
    io_.run_for(std::chrono::seconds(5));
    if (received == 0U)
    {
      socket_.cancel();
      io_.restart();
      io_.run();
    }
    return received;
  }

private:
  asio::io_context io_;
  asio::ip::udp::socket socket_ {io_};
  std::vector<uint8_t> datagram_ = std::vector<uint8_t>(largestIpv4Datagram + 1U);
};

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
    join();
  }

  void TearDown() override { transport_->stop(); }

  void join() { transport_->localParticipantJoinedBus(ObjectOwnerId {1U}, kernel::BusId {7U}, "demo"); }

  /// Leaves the bus, and returns once its socket is closed.
  void leave()
  {
    transport_->localParticipantLeftBus(ObjectOwnerId {1U}, kernel::BusId {7U}, "demo");
    std::promise<void> done;
    std::ignore = transport_->startTimer(std::chrono::milliseconds(0), [&done]() { done.set_value(); });
    done.get_future().wait();
  }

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
  const auto largestData = largestIpv4Datagram - busHeaderSize - kernelHeaderSize;
  GroupReader reader(port);

  std::ignore = send(largestData);
  EXPECT_EQ(reader.next(), largestIpv4Datagram);

  // One byte more is lost on the way out, so the next datagram to arrive is the small one sent after it.
  constexpr std::size_t smallData = 10U;
  std::ignore = send(largestData + 1U);
  std::ignore = send(smallData);
  EXPECT_EQ(reader.next(), busHeaderSize + kernelHeaderSize + smallData);
}

/// @test
/// A best-effort message on a bus that was left goes nowhere, and one on a bus that was joined again arrives.
/// @requirements(SEN-365, SEN-908)
TEST_F(EtherTransportSendTest, ABusThatIsJoinedAgainIsSentTo)
{
  constexpr std::size_t whileAway = 20U;
  constexpr std::size_t afterwards = 30U;
  GroupReader reader(port);

  std::ignore = send(10U);
  ASSERT_EQ(reader.next(), busHeaderSize + kernelHeaderSize + 10U);

  leave();
  std::ignore = send(whileAway);
  join();
  std::ignore = send(afterwards);
  EXPECT_EQ(reader.next(), busHeaderSize + kernelHeaderSize + afterwards);
}

namespace
{

/// Counts the broadcasts that reach it. They arrive on the transport's own thread.
class CountingListener final: public kernel::TransportListener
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
    heard_.fetch_add(1U);
  }

  void remoteMessageReceived(ObjectOwnerId /*to*/,
                             kernel::BusId /*busId*/,
                             Span<const uint8_t> /*msg*/,
                             ByteBufferHandle /*buffer*/,
                             bool /*ensureNotDropped*/) override
  {
  }

  [[nodiscard]] std::size_t heard() const noexcept { return heard_.load(); }

private:
  ByteBufferManager bufferManager_;
  std::atomic<std::size_t> heard_ {0U};
};

/// A transport of a session whose buses use multicast, and a socket that speaks on their group as
/// another program on this machine would. The range holds one address, so every bus has it.
class EtherTransportBusTest: public testing::Test
{
protected:
  static constexpr const char* busGroup = "239.255.0.47";

  EtherTransportBusTest()
    : discovery_(DiscoverySystem::make(config_, discoveryIo_))
    , runtimeFootprint_(std::make_shared<RuntimeNetworkFootprintState>(config_, exclusions_))
  {
  }

  void SetUp() override
  {
    transport_ = std::make_unique<EtherTransport>(config_,
                                                  "etherTransportBusTest",
                                                  "etherTransportBusTest",
                                                  discovery_,
                                                  kernel::getDefaultTracerFactory()("etherTransportBusTest"),
                                                  exclusions_,
                                                  runtimeFootprint_);
    transport_->start(&listener_);
    speaker_.open(asio::ip::udp::v4());
  }

  void TearDown() override { transport_->stop(); }

  void join() { transport_->localParticipantJoinedBus(ObjectOwnerId {2U}, bus_, "demo"); }
  void leave() { transport_->localParticipantLeftBus(ObjectOwnerId {2U}, bus_, "demo"); }

  /// Sends what the bus handler of another program would send: its process, the size of what
  /// follows, and that.
  void speak(std::size_t times)
  {
    std::vector<uint8_t> datagram;
    ResizableBufferWriter writer(datagram);
    OutputStream out(writer);
    out.writeUInt32(transport_->getOwnInfo().processId + 1U);
    out.writeUInt32(4U);
    out.writeUInt32(0U);

    const asio::ip::udp::endpoint group(asio::ip::make_address_v4(busGroup), busPort_);
    for (std::size_t i = 0U; i < times; ++i)
    {
      speaker_.send_to(asio::buffer(datagram), group);
    }
  }

  /// Speaks until something more is heard, ten seconds at most.
  [[nodiscard]] bool isHeard()
  {
    const auto before = listener_.heard();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline)
    {
      speak(1U);
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      if (listener_.heard() > before)
      {
        return true;
      }
    }
    return false;
  }

  /// Speaks so many times, each time when the one before has been heard, and returns how often it was heard in all.
  [[nodiscard]] std::size_t hearEach(std::size_t times)
  {
    const auto before = heardWhenQuiet();
    for (std::size_t i = 0U; i < times; ++i)
    {
      const auto last = listener_.heard();
      speak(1U);
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
      while (listener_.heard() == last && std::chrono::steady_clock::now() < deadline)
      {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
    return heardWhenQuiet() - before;
  }

  /// Speaks until nothing of it is heard, ten seconds at most.
  [[nodiscard]] bool isNotHeardAnyMore()
  {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline)
    {
      const auto before = heardWhenQuiet();
      speak(20U);
      if (heardWhenQuiet() == before)
      {
        return true;
      }
    }
    return false;
  }

  /// What has been heard once nothing more comes for a while.
  [[nodiscard]] std::size_t heardWhenQuiet() const
  {
    auto heard = listener_.heard();
    for (auto last = heard + 1U; last != heard;)
    {
      last = heard;
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
      heard = listener_.heard();
    }
    return heard;
  }

  /// A port that is free on this machine: tests that run side by side must not hear each other.
  [[nodiscard]] static uint16_t pickFreeUdpPort()
  {
    asio::io_context io;
    const asio::ip::udp::socket socket(io, asio::ip::udp::endpoint(asio::ip::udp::v4(), 0U));
    return socket.local_endpoint().port();
  }

  [[nodiscard]] static Configuration makeConfiguration(uint16_t busPort)
  {
    Configuration config {};
    config.discovery = TcpDiscovery {};
    config.busConfig.multicastDisabled = false;
    config.busConfig.multicastPort = busPort;
    const auto group = asio::ip::make_address_v4(busGroup).to_bytes();
    for (std::size_t i = 0U; i < group.size(); ++i)
    {
      config.busConfig.multicastRange.at(i) = ByteRange {group.at(i), group.at(i)};
    }
    return config;
  }

private:
  kernel::BusId bus_ {7U};
  uint16_t busPort_ = pickFreeUdpPort();
  Configuration config_ = makeConfiguration(busPort_);
  NetworkExclusions exclusions_;
  asio::io_context discoveryIo_;
  std::shared_ptr<DiscoverySystem> discovery_;
  std::shared_ptr<RuntimeNetworkFootprintState> runtimeFootprint_;
  CountingListener listener_;
  std::unique_ptr<EtherTransport> transport_;
  asio::io_context speakerIo_;
  asio::ip::udp::socket speaker_ {speakerIo_};
};

}  // namespace

/// @test
/// A program that leaves a bus and joins it again hears each broadcast on it once.
/// @requirements(SEN-365, SEN-908)
TEST_F(EtherTransportBusTest, IsHeardOnceAfterLeavingAndJoiningAgain)
{
  constexpr std::size_t times = 20U;
  join();
  ASSERT_TRUE(isHeard());
  for (int again = 0; again < 3; ++again)
  {
    leave();
    join();
  }
  ASSERT_TRUE(isHeard());

  EXPECT_EQ(hearEach(times), times);
}

/// @test
/// A program that has left a bus hears nothing of it any more.
/// @requirements(SEN-365, SEN-908)
TEST_F(EtherTransportBusTest, IsNotHeardAfterLeaving)
{
  join();
  ASSERT_TRUE(isHeard());
  leave();

  EXPECT_TRUE(isNotHeardAnyMore());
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

/// @test
/// A process that has to connect and does not is reported once, however often its beam comes and goes, and with what
/// helps to find out why.
TEST_F(EtherTransportTest, ReportsAProcessThatDoesNotConnect)
{
  const LogLines log;
  auto transport = makeTransport(std::chrono::milliseconds(50));
  transport->start(nullptr);

  const auto silent = makeBeam(*transport, 1U);
  transport->beamFound(silent);
  ASSERT_TRUE(log.waitFor("process1 on otherHost (192.0.2.7)"));
  EXPECT_EQ(log.count("TCP connections to port " + std::to_string(getAcceptorPort())), 1U);

  transport->beamLost(silent.process);
  transport->beamFound(silent);

  // the waits end in the order they began in, so the second one of the first process is over by then
  transport->beamFound(makeBeam(*transport, 2U));
  ASSERT_TRUE(log.waitFor("process2"));
  EXPECT_EQ(log.count("process1"), 1U);

  transport->stop();
}

/// @test
/// A process whose beam goes away before it had the time to connect is not reported.
TEST_F(EtherTransportTest, SaysNothingAboutAProcessThatLeft)
{
  const LogLines log;
  auto transport = makeTransport(std::chrono::milliseconds(50));
  transport->start(nullptr);

  // no wait can end while the thread of the transport is held here
  std::promise<void> release;
  std::ignore =
    transport->startTimer(std::chrono::milliseconds(0), [held = release.get_future().share()]() { held.wait(); });

  const auto leaving = makeBeam(*transport, 1U);
  transport->beamFound(leaving);
  transport->beamLost(leaving.process);
  transport->beamFound(makeBeam(*transport, 2U));
  release.set_value();

  ASSERT_TRUE(log.waitFor("process2"));
  EXPECT_EQ(log.count("process1"), 0U);

  transport->stop();
}

/// @test
/// A process that stays connected while its beam is lost for a while is not reported when the beam is back.
TEST_F(EtherTransportTest, SaysNothingAboutAConnectedProcessWhoseBeamComesBack)
{
  const LogLines log;
  SilentListener listener;
  auto transport = makeTransport(std::chrono::milliseconds(50));
  transport->start(&listener);

  // a beam has the name of the executable, and a hello the one of the configuration
  const auto beam = makeBeam(*transport, 1U);
  auto info = beam.process;
  info.appName = "configuredName";

  asio::io_context io;
  RemoteProcess remote(io, getAcceptorPort());
  remote.introduce(info);
  transport->beamFound(beam);
  transport->beamLost(beam.process);
  transport->beamFound(beam);

  // the waits end in the order they began in
  transport->beamFound(makeBeam(*transport, 2U));
  ASSERT_TRUE(log.waitFor("process2"));
  EXPECT_EQ(log.count("process1"), 0U);

  transport->stop();
}

/// @test
/// When a process that was reported connects after all, that is said too.
TEST_F(EtherTransportTest, TakesTheReportBackWhenTheProcessConnects)
{
  const LogLines log;
  SilentListener listener;
  auto transport = makeTransport(std::chrono::milliseconds(50));
  transport->start(&listener);

  const auto late = makeBeam(*transport, 1U);
  transport->beamFound(late);
  ASSERT_TRUE(log.waitFor("process1 on otherHost (192.0.2.7)"));

  asio::io_context io;
  RemoteProcess remote(io, getAcceptorPort());
  remote.introduce(late.process);
  EXPECT_TRUE(log.waitFor("process1 on otherHost has connected to this program after all"));

  transport->stop();
}

/// @test
/// With rare beams the other side has more time, because it has to see one first.
TEST_F(EtherTransportTest, WaitsLongerWhenItsBeamsAreRare)
{
  setBeamPeriod(std::chrono::milliseconds(200));
  const LogLines log;
  auto transport = makeTransport(std::chrono::milliseconds(50));
  transport->start(nullptr);

  transport->beamFound(makeBeam(*transport, 1U));
  ASSERT_TRUE(log.waitFor("process1 on otherHost"));
  EXPECT_EQ(log.count("has not done so within 1 s"), 1U);

  transport->stop();
}

/// @test
/// When another program answers at an address of the one that was found, it is left alone and the next address is
/// tried.
TEST_F(EtherTransportTest, GoesOnWhenAnotherProgramAnswers)
{
  SilentListener listener;
  auto transport = makeTransport(std::chrono::seconds(10));
  transport->start(&listener);

  asio::io_context io;
  asio::ip::tcp::acceptor neighbour(io, {asio::ip::address_v4::loopback(), 0U});
  asio::ip::tcp::acceptor wanted(io, {asio::ip::address_v4::loopback(), 0U});
  const auto beam = makeBeamAt(*transport, {neighbour.local_endpoint().port(), wanted.local_endpoint().port()});
  transport->beamFound(beam);

  auto wrong = waitForTransport(io, neighbour);
  ASSERT_TRUE(wrong.has_value());
  auto otherProcess = beam.process;
  otherProcess.processId -= 1U;
  wrong->sayHello(otherProcess);
  EXPECT_TRUE(isClosedByTheOther(io, wrong->getSocket()));

  auto right = waitForTransport(io, wanted);
  ASSERT_TRUE(right.has_value());
  right->introduce(beam.process);

  transport->stop();
}

/// @test
/// A program that announces no address is left out.
TEST_F(EtherTransportTest, IgnoresAProgramWithoutAnAddress)
{
  const LogLines log;
  SilentListener listener;
  auto transport = makeTransport(std::chrono::seconds(10));
  transport->start(&listener);

  transport->beamFound(makeBeamAt(*transport, {}));
  EXPECT_EQ(log.count("names no address"), 1U);

  transport->stop();
}

/// @test
/// When whatever answers at an address closes the connection before a hello, the next address is tried.
TEST_F(EtherTransportTest, GoesOnWhenAnAddressClosesWithoutAHello)
{
  SilentListener listener;
  auto transport = makeTransport(std::chrono::seconds(10));
  transport->start(&listener);

  asio::io_context io;
  asio::ip::tcp::acceptor stranger(io, {asio::ip::address_v4::loopback(), 0U});
  asio::ip::tcp::acceptor wanted(io, {asio::ip::address_v4::loopback(), 0U});
  const auto beam = makeBeamAt(*transport, {stranger.local_endpoint().port(), wanted.local_endpoint().port()});
  transport->beamFound(beam);

  auto closing = waitForTransport(io, stranger);
  ASSERT_TRUE(closing.has_value());
  closing->getSocket().close();

  auto right = waitForTransport(io, wanted);
  ASSERT_TRUE(right.has_value());
  right->introduce(beam.process);

  transport->stop();
}

/// @test
/// A process that has connected is not reported, whether its beam or its connection was there first.
TEST_F(EtherTransportTest, SaysNothingAboutAProcessThatConnected)
{
  constexpr auto patience = std::chrono::seconds(1);

  const LogLines log;
  SilentListener listener;
  auto transport = makeTransport(patience);
  transport->start(&listener);

  asio::io_context io;
  std::vector<RemoteProcess> connected;

  const auto early = makeBeam(*transport, 1U);
  connected.emplace_back(io, getAcceptorPort()).introduce(early.process);
  transport->beamFound(early);

  // a busy machine can take longer than the patience, which proves nothing, and then another process tries
  std::string inTime;
  for (uint32_t number = 2U; inTime.empty() && number < 32U; ++number)
  {
    const auto beam = makeBeam(*transport, number);
    const auto start = std::chrono::steady_clock::now();
    transport->beamFound(beam);
    connected.emplace_back(io, getAcceptorPort()).introduce(beam.process);
    if (std::chrono::steady_clock::now() - start < patience)
    {
      inTime = beam.process.appName + " on ";
    }
  }
  ASSERT_FALSE(inTime.empty());

  // the waits end in the order they began in
  transport->beamFound(makeBeam(*transport, 100U));
  ASSERT_TRUE(log.waitFor("process100"));
  EXPECT_EQ(log.count("process1 on "), 0U);
  EXPECT_EQ(log.count(inTime), 0U);

  transport->stop();
}

}  // namespace sen::components::ether
