// === value_set_while_flushing_test.cpp ===============================================================================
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
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/type.h"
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
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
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

class Target final: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(Target)

public:
  using MyClassBase::MyClassBase;
  ~Target() override = default;
};

/// Another process with a participant on every bus, each with a query for all objects of the test class.
class FollowerTransport final: public sen::kernel::Transport
{
public:
  SEN_NOCOPY_NOMOVE(FollowerTransport)

public:
  FollowerTransport(const std::string& sessionName, std::atomic<int>& publications)
    : Transport(sessionName), sessionName_(sessionName), publications_(publications)
  {
  }
  ~FollowerTransport() override = default;

public:
  void start(sen::kernel::TransportListener* listener) override
  {
    const std::lock_guard lock(mutex_);
    listener_ = listener;
  }

  void stop() noexcept override
  {
    const std::lock_guard lock(mutex_);
    listener_ = nullptr;
  }

  void localParticipantJoinedBus(sen::ObjectOwnerId /*participant*/, BusId bus, const std::string& busName) override
  {
    const std::lock_guard lock(mutex_);
    for (const auto& known: buses_)
    {
      if (known.first == bus)
      {
        return;
      }
    }
    buses_.emplace_back(bus, busName);
    listener_->remoteParticipantJoinedBus(follower(buses_.size()), ProcessInfo {}, bus, busName);
  }

  void localParticipantLeftBus(sen::ObjectOwnerId /*participant*/, BusId /*bus*/, const std::string& /*name*/) override
  {
    // the follower does not look at who leaves
  }

  void sendTo(ParticipantAddr& to, BusId& busId, sen::TransportMode /*mode*/, sen::MemBlockPtr data) override
  {
    const std::lock_guard lock(mutex_);
    sen::InputStream in(data->getConstSpan());
    uint8_t category = 0U;
    in.readUInt8(category);
    if (category != 0U)
    {
      return;
    }

    uint32_t control = 0U;
    in.readUInt32(control);
    if (control == readyMessage)
    {
      send(busId, readyMessage, [&](auto& out) { out.writeUInt32(to.id.get()); });
      send(busId,
           interestStartedMessage,
           [&](auto& out)
           {
             out.writeString("SELECT test.MyClass FROM " + sessionName_ + "." + nameOf(busId));
             out.writeUInt32(1U);
           });
    }
    else if (control == objectsPublishedMessage)
    {
      ++publications_;
    }
  }

  void sendTo(ParticipantAddr& /*to*/,
              BusId& /*busId*/,
              sen::TransportMode /*mode*/,
              sen::MemBlockPtr /*data1*/,
              sen::MemBlockPtr /*data2*/) override
  {
    // the follower does not read values
  }

  [[nodiscard]] const ProcessInfo& getOwnInfo() const noexcept override { return ownInfo_; }
  [[nodiscard]] sen::kernel::TransportStats fetchStats() const override { return {}; }

  TimerId startTimer(std::chrono::steady_clock::duration /*timeout*/, std::function<void()>&& /*callback*/) override
  {
    return {++lastTimer_};
  }

  bool cancelTimer(TimerId /*id*/) override { return true; }

private:
  // the positions of the messages in the ControlMessage variant
  static constexpr uint32_t readyMessage = 0U;
  static constexpr uint32_t interestStartedMessage = 1U;
  static constexpr uint32_t objectsPublishedMessage = 3U;

  [[nodiscard]] static ParticipantAddr follower(std::size_t busNumber)
  {
    return {ProcessId(101U), static_cast<uint32_t>(100U + busNumber)};
  }

  [[nodiscard]] const std::string& nameOf(BusId bus) const
  {
    return buses_[0].first == bus ? buses_[0].second : buses_[1].second;
  }

  void send(BusId bus, uint32_t control, const std::function<void(sen::OutputStream&)>& body)
  {
    std::vector<uint8_t> message;
    sen::ResizableBufferWriter writer(message);
    sen::OutputStream out(writer);
    out.writeUInt8(0U);
    out.writeUInt32(control);
    body(out);

    auto buffer = listener_->getBufferManager().getBuffer(message.size());
    std::memcpy(buffer->data(), message.data(), message.size());
    const auto span = sen::makeConstSpan(buffer->data(), buffer->size());
    const auto from = follower(buses_[0].first == bus ? 1U : 2U);
    listener_->remoteMessageReceived(from.id, bus, span, std::move(buffer), true);
  }

private:
  std::string sessionName_;
  std::atomic<int>& publications_;
  std::recursive_mutex mutex_;
  sen::kernel::TransportListener* listener_ = nullptr;
  std::vector<std::pair<BusId, std::string>> buses_;
  ProcessInfo ownInfo_ {};
  std::atomic<uint64_t> lastTimer_ = 0U;
};

/// Publishes an object on each of two buses. When told to, adds one more object to one of the buses, and sets the value
/// of the object of the other bus from the callback that tells about the added one.
class Owner final: public sen::kernel::Component
{
public:
  SEN_NOCOPY_NOMOVE(Owner)

public:
  Owner() = default;
  ~Owner() override = default;

public:
  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& api) override
  {
    api.installTransportFactory([this](const std::string& sessionName, std::unique_ptr<sen::kernel::Tracer> /*tracer*/)
                                { return std::make_unique<FollowerTransport>(sessionName, publications); },
                                1U);
    return sen::Ok();
  }

  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override
  {
    const std::array<std::string, 2U> names {"net.first", "net.second"};
    std::array<std::shared_ptr<sen::ObjectSource>, 2U> sources;
    std::array<std::shared_ptr<sen::Subscription<test::MyClassInterface>>, 2U> subscriptions;

    for (std::size_t bus = 0U; bus < names.size(); ++bus)
    {
      sources.at(bus) = api.getSource(names.at(bus));
      targets.at(bus) = std::make_shared<Target>("target", sen::VarMap {});
      std::ignore = sources.at(bus)->add(targets.at(bus));

      subscriptions.at(bus) = api.selectAllFrom<test::MyClassInterface>(names.at(bus),
                                                                        [this, bus](const auto& added)
                                                                        {
                                                                          for (const auto* object: added)
                                                                          {
                                                                            if (object->asObject().getName() == "late")
                                                                            {
                                                                              targets.at(1U - bus)->setNextProp(7);
                                                                              ++setsInCallback;
                                                                            }
                                                                          }
                                                                        });
    }

    std::vector<std::shared_ptr<Target>> late;
    auto result = api.execLoop(std::chrono::milliseconds(10),
                               [&]()
                               {
                                 if (late.size() < lateObjects)
                                 {
                                   late.push_back(std::make_shared<Target>("late", sen::VarMap {}));
                                   std::ignore = sources.at(late.size() - 1U)->add(late.back());
                                 }
                               });
    for (auto& subscription: subscriptions)
    {
      subscription.reset();
    }
    return result;
  }

public:
  std::atomic<int> publications = 0;                // NOLINT(misc-non-private-member-variables-in-classes)
  std::atomic<int> setsInCallback = 0;              // NOLINT(misc-non-private-member-variables-in-classes)
  std::atomic<std::size_t> lateObjects = 0U;        // NOLINT(misc-non-private-member-variables-in-classes)
  std::array<std::shared_ptr<Target>, 2U> targets;  // NOLINT(misc-non-private-member-variables-in-classes)
};

}  // namespace

/// @test
/// A value that a callback for an added object sets on an object of another bus becomes the current one. Done from each
/// of two buses to the other, because the order in which a component flushes its buses is not fixed.
/// @requirements(SEN-369)
TEST(ValueSetWhileFlushing, ACallbackOfAnotherBus)
{
  Owner owner;
  sen::kernel::TestKernel kernel(&owner);

  // both buses have to be followed by the other process
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (owner.publications < 2 && std::chrono::steady_clock::now() < deadline)
  {
    kernel.step();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  ASSERT_GE(owner.publications, 2);
  kernel.step(3U);

  owner.lateObjects = 1U;
  kernel.step(10U);
  ASSERT_EQ(owner.setsInCallback, 1);
  EXPECT_EQ(owner.targets[1U]->getNextProp(), 7);
  EXPECT_EQ(owner.targets[1U]->getProp(), 7) << "set from the first bus on an object of the second";

  owner.lateObjects = 2U;
  kernel.step(10U);
  ASSERT_EQ(owner.setsInCallback, 2);
  EXPECT_EQ(owner.targets[0U]->getNextProp(), 7);
  EXPECT_EQ(owner.targets[0U]->getProp(), 7) << "set from the second bus on an object of the first";
}
