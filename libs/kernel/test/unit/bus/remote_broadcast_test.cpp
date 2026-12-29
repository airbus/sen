// === remote_broadcast_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/base/result.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/object_provider.h"
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using sen::kernel::BusId;
using sen::kernel::ParticipantAddr;
using sen::kernel::ProcessId;
using sen::kernel::ProcessInfo;

constexpr const char* busAddress = "net.test";
constexpr const char* queryOfTheFirst = "SELECT test.MyClass FROM net.test WHERE prop >= 0";
constexpr const char* queryOfTheSecond = "SELECT test.MyClass FROM net.test WHERE prop >= -1";

/// What a message starts with, as remote processes write it.
enum class Category : uint8_t
{
  control = 0U,
  objectUpdate = 1U,
  events = 5U,
};

/// The control messages that a peer reads or writes, by their position in the ControlMessage variant.
enum class Control : uint32_t
{
  ready = 0U,
  interestStarted = 1U,
  objectsPublished = 3U,
  stateRequest = 6U,
  stateResponse = 7U,
};

[[nodiscard]] sen::TimeStamp at(int64_t nanoseconds) { return sen::TimeStamp(sen::Duration(nanoseconds)); }

/// Writes a message with the given function.
[[nodiscard]] std::vector<uint8_t> makeMessage(Category category, const std::function<void(sen::OutputStream&)>& body)
{
  std::vector<uint8_t> message;
  sen::ResizableBufferWriter writer(message);
  sen::OutputStream out(writer);
  out.writeUInt8(static_cast<uint8_t>(category));
  body(out);
  return message;
}

/// A component in another process that publishes one object of class MyClass to those who ask with its query.
struct Peer
{
  uint32_t id = 0U;
  uint32_t objectId = 0U;
  std::string query;
  std::string objectName;
};

/// The other processes of the session, as seen through the transport. Peers answer the messages of the kernel at once,
/// on the thread that sends them: the kernel only queues what it receives.
class Network
{
public:
  SEN_NOCOPY_NOMOVE(Network)

public:
  Network() = default;
  ~Network() = default;

public:
  void add(Peer peer) { peers_.push_back(std::move(peer)); }

  /// While held, the peers do not answer the requests for the state of their objects.
  void holdStateResponses(bool hold)
  {
    const std::lock_guard lock(mutex_);
    holdStateResponses_ = hold;
    if (!hold)
    {
      for (const auto& [peer, message]: heldResponses_)
      {
        sendTo(peer, message);
      }
      heldResponses_.clear();
    }
  }

  [[nodiscard]] std::size_t heldResponseCount()
  {
    const std::lock_guard lock(mutex_);
    return heldResponses_.size();
  }

  /// Broadcasts a new value of the property.
  void broadcastProp(uint32_t objectId, int32_t value, int64_t time)
  {
    broadcast(makeMessage(Category::objectUpdate,
                          [&](auto& out)
                          {
                            out.writeUInt32(objectId);
                            out.writeTimestamp(at(time));
                            out.writeUInt32(propertySize);
                            writeProp(out, value);
                          }));
  }

  /// Broadcasts one message with an event of each of the given objects.
  void broadcastSomethingHappened(const std::vector<uint32_t>& objectIds)
  {
    const auto eventId = sen::MetaTypeTrait<test::MyClassInterface>::meta()->searchEventByName("somethingHappened");
    broadcast(makeMessage(Category::events,
                          [&](auto& out)
                          {
                            for (const auto objectId: objectIds)
                            {
                              out.writeUInt32(objectId);
                              out.writeUInt32(eventId->getId().get());
                              out.writeTimestamp(at(1));
                              out.writeUInt32(0U);
                            }
                          }));
  }

public:  // called by the transport
  void start(sen::kernel::TransportListener* listener)
  {
    const std::lock_guard lock(mutex_);
    listener_ = listener;
  }

  void stop()
  {
    const std::lock_guard lock(mutex_);
    listener_ = nullptr;
  }

  void localParticipantJoined(BusId bus, const std::string& busName)
  {
    const std::lock_guard lock(mutex_);
    if (listener_ == nullptr || joined_)
    {
      return;
    }
    joined_ = true;
    bus_ = bus;
    for (const auto& peer: peers_)
    {
      listener_->remoteParticipantJoinedBus(addressOf(peer), ProcessInfo {}, bus, busName);
    }
  }

  void received(const ParticipantAddr& to, sen::Span<const uint8_t> message)
  {
    const std::lock_guard lock(mutex_);
    sen::InputStream in(message);
    uint8_t category = 0U;
    uint32_t control = 0U;
    in.readUInt8(category);
    if (static_cast<Category>(category) != Category::control)
    {
      return;
    }
    in.readUInt32(control);

    for (const auto& peer: peers_)
    {
      if (addressOf(peer).proc == to.proc)
      {
        answer(peer, to.id.get(), static_cast<Control>(control), in);
      }
    }
  }

private:
  static constexpr uint32_t propertySize = 12U;

  [[nodiscard]] static ParticipantAddr addressOf(const Peer& peer) { return {ProcessId(peer.id), peer.id}; }

  static void writeProp(sen::OutputStream& out, int32_t value)
  {
    out.writeUInt32(sen::MetaTypeTrait<test::MyClassInterface>::meta()->searchPropertyByName("prop")->getId().get());
    out.writeUInt32(sizeof(value));
    out.writeInt32(value);
  }

  void answer(const Peer& peer, uint32_t kernelParticipant, Control control, sen::InputStream& in)
  {
    if (control == Control::ready)
    {
      sendTo(peer, makeControl(Control::ready, [&](auto& out) { out.writeUInt32(kernelParticipant); }));
    }
    else if (control == Control::interestStarted)
    {
      std::string query;
      uint32_t interestId = 0U;
      in.readString(query);
      in.readUInt32(interestId);
      // a query that comes twice is answered once, as a real owner does it
      if (query == peer.query && answeredQueries_.emplace(peer.id, kernelParticipant, interestId).second)
      {
        sendTo(peer, makePublication(peer, kernelParticipant, interestId));
      }
    }
    else if (control == Control::stateRequest)
    {
      uint32_t owner = 0U;
      uint32_t requestCount = 0U;
      uint32_t interestId = 0U;
      in.readUInt32(owner);
      in.readUInt32(requestCount);
      in.readUInt32(interestId);

      auto response = makeStateResponse(peer, kernelParticipant, interestId);
      if (holdStateResponses_)
      {
        heldResponses_.emplace_back(peer, std::move(response));
      }
      else
      {
        sendTo(peer, response);
      }
    }
  }

  [[nodiscard]] static std::vector<uint8_t> makeControl(Control control,
                                                        const std::function<void(sen::OutputStream&)>& body)
  {
    return makeMessage(Category::control,
                       [&](auto& out)
                       {
                         out.writeUInt32(static_cast<uint32_t>(control));
                         body(out);
                       });
  }

  [[nodiscard]] static std::vector<uint8_t> makePublication(const Peer& peer, uint32_t owner, uint32_t interestId)
  {
    const auto meta = sen::MetaTypeTrait<test::MyClassInterface>::meta();
    return makeControl(Control::objectsPublished,
                       [&](auto& out)
                       {
                         out.writeUInt32(owner);
                         out.writeUInt32(1U);  // one interest
                         out.writeUInt32(interestId);
                         out.writeUInt32(1U);  // one object
                         out.writeString(meta->getQualifiedName());
                         out.writeUInt32(meta->getHash().get());
                         out.writeString(peer.objectName);
                         out.writeUInt32(peer.objectId);
                         out.writeUInt32(0U);  // no static properties
                         out.writeTimestamp(at(0));
                       });
  }

  [[nodiscard]] static std::vector<uint8_t> makeStateResponse(const Peer& peer, uint32_t owner, uint32_t interestId)
  {
    return makeControl(Control::stateResponse,
                       [&](auto& out)
                       {
                         out.writeUInt32(owner);
                         out.writeUInt32(1U);  // one interest
                         out.writeUInt32(interestId);
                         out.writeUInt32(1U);  // one object
                         out.writeUInt32(peer.objectId);
                         out.writeTimestamp(at(0));
                         out.writeUInt32(propertySize);
                         writeProp(out, 0);
                       });
  }

  void sendTo(const Peer& peer, const std::vector<uint8_t>& message)
  {
    if (listener_ != nullptr)
    {
      auto buffer = copyToBuffer(message);
      const auto span = sen::makeConstSpan(buffer->data(), buffer->size());
      listener_->remoteMessageReceived(addressOf(peer).id, bus_, span, std::move(buffer), true);
    }
  }

  void broadcast(const std::vector<uint8_t>& message)
  {
    const std::lock_guard lock(mutex_);
    if (listener_ != nullptr)
    {
      auto buffer = copyToBuffer(message);
      const auto span = sen::makeConstSpan(buffer->data(), buffer->size());
      listener_->remoteBroadcastMessageReceived(bus_, span, std::move(buffer));
    }
  }

  [[nodiscard]] sen::kernel::TransportListener::ByteBufferHandle copyToBuffer(const std::vector<uint8_t>& message)
  {
    auto buffer = listener_->getBufferManager().getBuffer(message.size());
    std::memcpy(buffer->data(), message.data(), message.size());
    return buffer;
  }

private:
  std::recursive_mutex mutex_;
  sen::kernel::TransportListener* listener_ = nullptr;
  std::vector<Peer> peers_;
  std::vector<std::pair<Peer, std::vector<uint8_t>>> heldResponses_;
  std::set<std::tuple<uint32_t, uint32_t, uint32_t>> answeredQueries_;  // peer, participant that asks, query
  BusId bus_ {0U};
  bool joined_ = false;
  bool holdStateResponses_ = false;
};

/// Connects a session of the kernel to the network of the test.
class NetworkTransport final: public sen::kernel::Transport
{
public:
  SEN_NOCOPY_NOMOVE(NetworkTransport)

public:
  NetworkTransport(const std::string& sessionName, Network& network): Transport(sessionName), network_(network) {}
  ~NetworkTransport() override = default;

public:
  void start(sen::kernel::TransportListener* listener) override { network_.start(listener); }

  void sendTo(ParticipantAddr& to, BusId& /*busId*/, sen::TransportMode /*mode*/, sen::MemBlockPtr data) override
  {
    network_.received(to, data->getConstSpan());
  }

  void sendTo(ParticipantAddr& /*to*/,
              BusId& /*busId*/,
              sen::TransportMode /*mode*/,
              sen::MemBlockPtr /*data1*/,
              sen::MemBlockPtr /*data2*/) override
  {
    // no peer reads updates, events or calls
  }

  void localParticipantJoinedBus(sen::ObjectOwnerId /*participant*/, BusId bus, const std::string& busName) override
  {
    network_.localParticipantJoined(bus, busName);
  }

  void localParticipantLeftBus(sen::ObjectOwnerId /*participant*/, BusId /*bus*/, const std::string& /*name*/) override
  {
    // no peer looks at who leaves
  }

  [[nodiscard]] const ProcessInfo& getOwnInfo() const noexcept override { return ownInfo_; }
  void stop() noexcept override { network_.stop(); }
  [[nodiscard]] sen::kernel::TransportStats fetchStats() const override { return {}; }

  TimerId startTimer(std::chrono::steady_clock::duration /*timeout*/, std::function<void()>&& /*callback*/) override
  {
    return {++lastTimer_};
  }

  bool cancelTimer(TimerId /*id*/) override { return true; }

private:
  Network& network_;
  ProcessInfo ownInfo_ {};
  std::atomic<uint64_t> lastTimer_ = 0U;
};

/// Subscribes to the objects of a query, and counts the events of each.
class Reader: public sen::kernel::Component
{
public:
  SEN_NOCOPY_NOMOVE(Reader)

public:
  Reader(Network& network, std::string query, bool opensAtOnce = true)
    : network_(network), query_(std::move(query)), mayOpen_(opensAtOnce)
  {
  }
  ~Reader() override = default;

public:
  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& api) override
  {
    api.installTransportFactory([this](const std::string& sessionName, std::unique_ptr<sen::kernel::Tracer> /*tracer*/)
                                { return std::make_unique<NetworkTransport>(sessionName, network_); },
                                1U);
    return sen::Ok();
  }

  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override
  {
    api.getTypes().add(sen::MetaTypeTrait<test::MyClassInterface>::meta());
    openIfAllowed(api);

    auto result = api.execLoop(std::chrono::milliseconds(10), [this, &api]() { openIfAllowed(api); });
    subscription_.reset();
    return result;
  }

public:
  /// Opens the query in the next cycle.
  void open() { mayOpen_ = true; }

  [[nodiscard]] std::size_t objectCount() const { return subscription_ ? subscription_->list.getObjects().size() : 0U; }

  /// The value of the property of the object with this name, or a value no test uses.
  [[nodiscard]] int32_t propOf(std::string_view name) const
  {
    for (const auto* object: subscription_->list.getObjects())
    {
      if (object->asObject().getName() == name)
      {
        return object->getProp();
      }
    }
    return -1000;
  }

  [[nodiscard]] int eventCount() const { return eventCount_; }

private:
  void openIfAllowed(sen::kernel::RunApi& api)
  {
    if (!mayOpen_ || subscription_ != nullptr)
    {
      return;
    }
    subscription_ = api.selectFrom<test::MyClassInterface>(
      busAddress,
      query_,
      [this, &api](const auto& added)
      {
        for (auto* object: added)
        {
          object->onSomethingHappened({api.getWorkQueue(), [this]() { ++eventCount_; }}).keep();
        }
      });
  }

private:
  Network& network_;
  std::string query_;
  std::atomic_bool mayOpen_;
  std::shared_ptr<sen::Subscription<test::MyClassInterface>> subscription_;
  int eventCount_ = 0;
};

[[nodiscard]] sen::kernel::KernelConfig makeConfig(const std::vector<Reader*>& readers)
{
  sen::kernel::KernelConfig config;
  for (std::size_t i = 0U; i < readers.size(); ++i)
  {
    sen::kernel::KernelConfig::ComponentToLoad toLoad;
    toLoad.config.group = 2U;
    toLoad.component.instance = readers[i];
    toLoad.component.config.group = 2U;
    toLoad.component.info.name = "reader" + std::to_string(i);
    config.addToLoad(std::move(toLoad));
  }
  return config;
}

/// Steps the kernel until the condition holds. The kernel handles received messages on threads of its own.
[[nodiscard]] bool stepUntil(sen::kernel::TestKernel& kernel, const std::function<bool()>& condition)
{
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (std::chrono::steady_clock::now() < deadline)
  {
    kernel.step();
    if (condition())
    {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return false;
}

}  // namespace

/// @test
/// A broadcast update changes the object it names and no object of another remote participant.
/// @requirements(SEN-369)
TEST(RemoteBroadcast, anUpdateChangesTheObjectItNames)
{
  Network network;
  network.add({101U, 7001U, queryOfTheFirst, "a"});
  network.add({102U, 7002U, queryOfTheFirst, "b"});
  network.add({103U, 7003U, queryOfTheFirst, "c"});
  Reader reader(network, queryOfTheFirst);
  sen::kernel::TestKernel kernel(makeConfig({&reader}));
  ASSERT_TRUE(stepUntil(kernel, [&]() { return reader.objectCount() == 3U; }));

  network.broadcastProp(7002U, 5, 1);
  EXPECT_TRUE(stepUntil(kernel, [&]() { return reader.propOf("b") == 5; }));
  EXPECT_EQ(reader.propOf("a"), 0);
  EXPECT_EQ(reader.propOf("c"), 0);

  network.broadcastProp(7001U, 6, 2);
  EXPECT_TRUE(stepUntil(kernel, [&]() { return reader.propOf("a") == 6; }));
  EXPECT_EQ(reader.propOf("b"), 5);
  EXPECT_EQ(reader.propOf("c"), 0);
}

/// @test
/// Two remote participants whose objects have the same id both apply an update broadcast for that id.
/// @requirements(SEN-369)
TEST(RemoteBroadcast, anUpdateChangesEveryObjectWithItsId)
{
  Network network;
  network.add({101U, 7001U, queryOfTheFirst, "a"});
  network.add({102U, 7001U, queryOfTheSecond, "b"});
  Reader first(network, queryOfTheFirst);
  Reader second(network, queryOfTheSecond, false);
  sen::kernel::TestKernel kernel(makeConfig({&first, &second}));
  ASSERT_TRUE(stepUntil(kernel, [&]() { return first.objectCount() == 1U; }));
  second.open();
  ASSERT_TRUE(stepUntil(kernel, [&]() { return second.objectCount() == 1U; }));

  network.broadcastProp(7001U, 5, 1);
  EXPECT_TRUE(stepUntil(kernel, [&]() { return first.propOf("a") == 5 && second.propOf("b") == 5; }));
}

/// @test
/// An update broadcast after an object was announced and before its state was received is in the object when it
/// appears.
/// @requirements(SEN-369)
TEST(RemoteBroadcast, anUpdateBeforeTheStateIsKept)
{
  Network network;
  network.holdStateResponses(true);
  network.add({101U, 7001U, queryOfTheFirst, "a"});
  network.add({102U, 7002U, queryOfTheFirst, "b"});
  Reader reader(network, queryOfTheFirst);
  sen::kernel::TestKernel kernel(makeConfig({&reader}));
  ASSERT_TRUE(stepUntil(kernel, [&]() { return network.heldResponseCount() == 2U; }));
  EXPECT_EQ(reader.objectCount(), 0U);

  network.broadcastProp(7001U, 5, 1);
  network.holdStateResponses(false);
  ASSERT_TRUE(stepUntil(kernel, [&]() { return reader.objectCount() == 2U; }));
  EXPECT_TRUE(stepUntil(kernel, [&]() { return reader.propOf("a") == 5; }));
  EXPECT_EQ(reader.propOf("b"), 0);
}

/// @test
/// Each event of a broadcast message reaches the object it names, also after an event of an object nobody announced.
/// @requirements(SEN-369)
TEST(RemoteBroadcast, eachEventReachesTheObjectItNames)
{
  Network network;
  network.add({101U, 7001U, queryOfTheFirst, "a"});
  network.add({102U, 7002U, queryOfTheSecond, "b"});
  Reader first(network, queryOfTheFirst);
  Reader second(network, queryOfTheSecond, false);
  sen::kernel::TestKernel kernel(makeConfig({&first, &second}));
  ASSERT_TRUE(stepUntil(kernel, [&]() { return first.objectCount() == 1U; }));
  second.open();
  ASSERT_TRUE(stepUntil(kernel, [&]() { return second.objectCount() == 1U; }));

  network.broadcastSomethingHappened({9999U, 7002U, 7001U, 7002U});
  EXPECT_TRUE(stepUntil(kernel, [&]() { return first.eventCount() == 1 && second.eventCount() == 2; }));
}
