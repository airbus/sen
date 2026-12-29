// === object_timer_test.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/base/result.h"
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object_provider.h"
#include "sen/core/obj/object_source.h"
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/test_kernel.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{

//--------------------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------------------

/// What the kernel asks of its transport. The test plays the network.
struct Network
{
  std::mutex mutex;
  sen::kernel::TransportListener* listener = nullptr;
  sen::kernel::BusId bus {0U};
  std::size_t sentMessages = 0U;
  uint64_t lastTimer = 0U;
  std::unordered_map<uint64_t, std::function<void()>> timers;
};

class TestTransport final: public sen::kernel::Transport
{
  SEN_NOCOPY_NOMOVE(TestTransport)

public:
  TestTransport(const std::string& sessionName, std::shared_ptr<Network> network)
    : Transport(sessionName), network_(std::move(network))
  {
    info_.processId = 1U;
    info_.sessionName = sessionName;
  }
  ~TestTransport() override = default;

public:
  void start(sen::kernel::TransportListener* listener) override { network_->listener = listener; }
  void stop() noexcept override {}

  void sendTo(sen::kernel::ParticipantAddr& /*to*/,
              sen::kernel::BusId& /*busId*/,
              sen::TransportMode /*mode*/,
              sen::MemBlockPtr /*data*/) override
  {
    countMessage();
  }

  void sendTo(sen::kernel::ParticipantAddr& /*to*/,
              sen::kernel::BusId& /*busId*/,
              sen::TransportMode /*mode*/,
              sen::MemBlockPtr /*data1*/,
              sen::MemBlockPtr /*data2*/) override
  {
    countMessage();
  }

  void localParticipantJoinedBus(sen::ObjectOwnerId /*participant*/,
                                 sen::kernel::BusId bus,
                                 const std::string& /*busName*/) override
  {
    network_->bus = bus;
  }

  void localParticipantLeftBus(sen::ObjectOwnerId /*participant*/,
                               sen::kernel::BusId /*bus*/,
                               const std::string& /*busName*/) override
  {
  }

  [[nodiscard]] const sen::kernel::ProcessInfo& getOwnInfo() const noexcept override { return info_; }
  [[nodiscard]] sen::kernel::TransportStats fetchStats() const override { return {}; }

  TimerId startTimer(std::chrono::steady_clock::duration /*timeout*/, std::function<void()>&& timeoutCallback) override
  {
    const std::scoped_lock lock(network_->mutex);
    network_->timers.emplace(++network_->lastTimer, std::move(timeoutCallback));
    return {network_->lastTimer};
  }

  bool cancelTimer(TimerId id) override
  {
    const std::scoped_lock lock(network_->mutex);
    return network_->timers.erase(id.get()) != 0U;
  }

private:
  void countMessage()
  {
    const std::scoped_lock lock(network_->mutex);
    ++network_->sentMessages;
  }

private:
  std::shared_ptr<Network> network_;
  sen::kernel::ProcessInfo info_ {};
};

class NetworkComponent final: public sen::kernel::TestComponent
{
  SEN_NOCOPY_NOMOVE(NetworkComponent)

public:
  explicit NetworkComponent(std::shared_ptr<Network> network): network_(std::move(network)) {}
  ~NetworkComponent() override = default;

  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& api) override
  {
    api.installTransportFactory(
      [network = network_](const std::string& sessionName, std::unique_ptr<sen::kernel::Tracer> /*tracer*/)
      { return std::make_unique<TestTransport>(sessionName, network); },
      1U);
    return sen::Ok();
  }

private:
  std::shared_ptr<Network> network_;
};

/// The message with which another program publishes an object, laid out as bus_protocol.stl says.
[[nodiscard]] std::vector<uint8_t> makePublication(uint32_t ownerId, uint32_t interestId)
{
  constexpr uint8_t controlMessage = 0U;
  constexpr uint32_t objectsPublished = 3U;
  const auto& type = test::MyClassInterface::meta();

  std::vector<uint8_t> bytes;
  sen::ResizableBufferWriter writer(bytes);
  sen::OutputStream out(writer);
  out.writeUInt8(controlMessage);
  out.writeUInt32(objectsPublished);
  out.writeUInt32(ownerId);
  out.writeUInt32(1U);  // interests
  out.writeUInt32(interestId);
  out.writeUInt32(1U);  // objects
  out.writeString("test.MyClass");
  out.writeUInt32(type->getHash().get());
  out.writeString("myObject");
  out.writeUInt32(5U);  // the object's id
  out.writeUInt32(0U);  // size of its static state
  out.writeTimestamp({});
  return bytes;
}

[[nodiscard]] bool waitUntil(const std::function<bool()>& done)
{
  for (int i = 0; i < 5000; ++i)
  {
    if (done())
    {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return false;
}

}  // namespace

//--------------------------------------------------------------------------------------------------------------
// Tests
//--------------------------------------------------------------------------------------------------------------

/// @test
/// A program is lost after it published an object and before its values arrived. The object's timer is stopped, and
/// does nothing if it had already run out.
TEST(ObjectTimer, DoesNothingOnceTheOtherProgramIsLost)
{
  constexpr uint32_t remoteId = 77U;
  const std::string query = "SELECT test.MyClass FROM net.test";

  auto network = std::make_shared<Network>();
  std::shared_ptr<sen::ObjectSource> source;
  sen::Subscription<test::MyClassInterface> subscription;
  uint32_t interestId = 0U;

  NetworkComponent component(network);
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      api.getTypes().add(test::MyClassInterface::meta());
      source = api.getSource("net.test");
      auto interest = sen::Interest::make(query, api.getTypes());
      interestId = interest->getId().get();
      subscription.attachTo(source, std::move(interest), true);
      return sen::kernel::done();
    });
  component.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });

  sen::kernel::TestKernel kernel(&component);
  kernel.step(2U);

  // the other program joins, and then publishes an object
  sen::kernel::ProcessInfo other {};
  other.processId = 2U;
  const sen::kernel::ParticipantAddr address {sen::kernel::ProcessId(2U), remoteId};
  network->listener->remoteParticipantJoinedBus(address, other, network->bus, "test");
  ASSERT_TRUE(waitUntil(
    [&]()
    {
      const std::scoped_lock lock(network->mutex);
      return network->sentMessages != 0U;
    }));

  const auto publication = makePublication(remoteId, interestId);
  network->listener->remoteMessageReceived(
    remoteId, network->bus, sen::makeConstSpan(publication.data(), publication.size()), {}, true);

  // keep what the timer calls, as if it had run out just before the loss
  std::function<void()> runOut;
  ASSERT_TRUE(waitUntil(
    [&]()
    {
      const std::scoped_lock lock(network->mutex);
      if (network->timers.empty())
      {
        return false;
      }
      runOut = network->timers.begin()->second;
      return true;
    }));

  network->listener->remoteProcessLost(sen::kernel::ProcessId(2U));

  std::size_t sentBefore = 0U;
  {
    const std::scoped_lock lock(network->mutex);
    EXPECT_TRUE(network->timers.empty());
    sentBefore = network->sentMessages;
  }

  runOut();
  {
    const std::scoped_lock lock(network->mutex);
    EXPECT_EQ(network->sentMessages, sentBefore);
  }

  subscription.release(false);
  source.reset();
}
