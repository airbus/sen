// === events_while_subscribing_test.cpp ===============================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/base/span.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_list.h"
#include "sen/core/obj/object_provider.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/test_kernel.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated
#include "test_kernel/stl/my_class.stl.h"

// gtest
#include <gtest/gtest.h>

// std
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

// Two kernels in one process. Each has a transport that holds what it sends until the test hands it to the other side.
// Best-effort messages are dropped: only the sending side of the events matters here.

namespace
{

constexpr std::size_t ownerSide = 0U;
constexpr std::size_t readerSide = 1U;

/// An object that emits one event whenever it is told to.
class Emitter: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(Emitter)

  using MyClassBase::MyClassBase;

  ~Emitter() override = default;

  void emitOne() { somethingHappened(); }
};

/// A join or a message, as one side sent it.
struct Sent
{
  bool join = false;
  uint32_t participant = 0U;  // the participant that joined, or the address a message carries
  uint32_t bus = 0U;
  std::string busName;
  std::vector<uint8_t> bytes;
};

class HeldTransport;

/// What each side sent and is not handed over yet, and each side's transport once its kernel has made it.
class Wire
{
public:
  void push(std::size_t to, Sent sent)
  {
    const std::scoped_lock lock(mutex_);
    waiting_.at(to).push_back(std::move(sent));
  }

  [[nodiscard]] std::deque<Sent> take(std::size_t to)
  {
    const std::scoped_lock lock(mutex_);
    return std::exchange(waiting_.at(to), {});
  }

  void setTransport(std::size_t side, HeldTransport* transport) { transports_.at(side).store(transport); }

  [[nodiscard]] HeldTransport* getTransport(std::size_t side) const { return transports_.at(side).load(); }

private:
  std::array<std::atomic<HeldTransport*>, 2U> transports_ {nullptr, nullptr};
  std::mutex mutex_;
  std::array<std::deque<Sent>, 2U> waiting_;
};

class HeldTransport final: public sen::kernel::Transport
{
public:
  SEN_NOCOPY_NOMOVE(HeldTransport)

  HeldTransport(const std::string& sessionName, Wire& wire, std::size_t side)
    : Transport(sessionName), wire_(wire), side_(side)
  {
    info_.hostId = 1U;
    info_.processId = static_cast<uint32_t>(side + 1U);
    info_.sessionId = 1U;
    info_.sessionName = sessionName;
    info_.appName = side == ownerSide ? "owner" : "reader";
  }

  ~HeldTransport() override = default;

  void start(sen::kernel::TransportListener* listener) override { listener_.store(listener); }

  void sendTo(sen::kernel::ParticipantAddr& to,
              sen::kernel::BusId& busId,
              sen::TransportMode mode,
              sen::MemBlockPtr data) override
  {
    send(to, busId, mode, {std::move(data)});
  }

  void sendTo(sen::kernel::ParticipantAddr& to,
              sen::kernel::BusId& busId,
              sen::TransportMode mode,
              sen::MemBlockPtr data1,
              sen::MemBlockPtr data2) override
  {
    send(to, busId, mode, {std::move(data1), std::move(data2)});
  }

  void localParticipantJoinedBus(sen::ObjectOwnerId participant,
                                 sen::kernel::BusId bus,
                                 const std::string& busName) override
  {
    wire_.push(1U - side_, Sent {true, participant.get(), bus.get(), busName, {}});
  }

  void localParticipantLeftBus(sen::ObjectOwnerId participant,
                               sen::kernel::BusId bus,
                               const std::string& busName) override
  {
    std::ignore = participant;
    std::ignore = bus;
    std::ignore = busName;
  }

  [[nodiscard]] const sen::kernel::ProcessInfo& getOwnInfo() const noexcept override { return info_; }

  void stop() noexcept override { listener_.store(nullptr); }

  [[nodiscard]] sen::kernel::TransportStats fetchStats() const override { return {}; }

  // no timer ever runs out here
  TimerId startTimer(std::chrono::steady_clock::duration timeout, std::function<void()>&& timeoutCallback) override
  {
    std::ignore = timeout;
    std::ignore = timeoutCallback;
    const TimerId id(++timers_);
    return id;
  }

  bool cancelTimer(TimerId id) override
  {
    std::ignore = id;
    return true;
  }

  /// Hands this side something the other side sent.
  void receive(const Sent& sent, const sen::kernel::ProcessInfo& from)
  {
    auto* listener = listener_.load();
    if (listener == nullptr)
    {
      return;
    }

    if (sent.join)
    {
      sen::kernel::ParticipantAddr addr;
      addr.proc = sen::kernel::ProcessId(from.processId);
      addr.id = sen::ObjectOwnerId(sent.participant);
      listener->remoteParticipantJoinedBus(addr, from, sen::kernel::BusId(sent.bus), sent.busName);
      return;
    }

    auto buffer = listener->getBufferManager().getBuffer(sent.bytes.size());
    buffer->assign(sent.bytes.begin(), sent.bytes.end());
    const auto span = sen::makeConstSpan(buffer->data(), buffer->size());
    listener->remoteMessageReceived(
      sen::ObjectOwnerId(sent.participant), sen::kernel::BusId(sent.bus), span, std::move(buffer), true);
  }

private:
  void send(const sen::kernel::ParticipantAddr& to,
            const sen::kernel::BusId& busId,
            sen::TransportMode mode,
            std::initializer_list<sen::MemBlockPtr> blocks)
  {
    if (mode != sen::TransportMode::confirmed)
    {
      return;
    }

    Sent sent {false, to.id.get(), busId.get(), {}, {}};
    for (const auto& block: blocks)
    {
      const auto bytes = sen::makeConstSpan(block->data(), block->size());
      sent.bytes.insert(sent.bytes.end(), bytes.begin(), bytes.end());
    }
    wire_.push(1U - side_, std::move(sent));
  }

private:
  Wire& wire_;
  std::size_t side_;
  sen::kernel::ProcessInfo info_;
  std::atomic<sen::kernel::TransportListener*> listener_ {nullptr};
  std::atomic<uint64_t> timers_ {0U};
};

/// A test component that also gives its kernel the held transport.
class HeldComponent final: public sen::kernel::TestComponent
{
public:
  SEN_NOCOPY_NOMOVE(HeldComponent)

  HeldComponent(Wire& wire, std::size_t side): wire_(wire), side_(side) {}

  ~HeldComponent() override = default;

  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& api) override
  {
    api.installTransportFactory(
      [this](const std::string& sessionName, std::unique_ptr<sen::kernel::Tracer> tracer)
      {
        std::ignore = tracer;
        auto transport = std::make_unique<HeldTransport>(sessionName, wire_, side_);
        wire_.setTransport(side_, transport.get());
        return transport;
      },
      1U);
    return sen::kernel::TestComponent::preload(std::move(api));
  }

private:
  Wire& wire_;
  std::size_t side_;
};

/// Hands each side what the other sent.
void handOver(Wire& wire)
{
  for (const auto side: {ownerSide, readerSide})
  {
    auto* to = wire.getTransport(side);
    auto* from = wire.getTransport(1U - side);
    for (const auto& sent: wire.take(side))
    {
      if (to != nullptr && from != nullptr)
      {
        to->receive(sent, from->getOwnInfo());
      }
    }
  }
}

}  // namespace

/// @test
/// A program that emits events in every cycle takes in a subscriber of another program. Its objects are entered for the
/// subscriber on another thread than the one that sends the events. Only a build with the thread sanitizer sees whether
/// the two share something without a lock.
/// @requirements(SEN-369)
TEST(EventsWhileSubscribing, ASubscriberArrivesWhileEventsAreSent)
{
  constexpr std::size_t objectCount = 2000U;
  constexpr int rounds = 5;

  Wire wire;
  std::vector<std::shared_ptr<Emitter>> emitters;
  std::shared_ptr<sen::ObjectSource> ownerSource;
  HeldComponent owner(wire, ownerSide);
  owner.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      ownerSource = api.getSource("net.bus");
      for (std::size_t i = 0U; i < objectCount; ++i)
      {
        emitters.push_back(std::make_shared<Emitter>("emitter" + std::to_string(i), sen::VarMap {}));
        ownerSource->add(emitters.back());
      }
      return sen::kernel::done();
    });
  owner.onRun(
    [&](auto& api)
    {
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            for (const auto& emitter: emitters)
                            {
                              emitter->emitOne();
                            }
                          });
    });

  std::atomic<bool> wanted {false};
  std::atomic<std::size_t> shown {0U};
  bool subscribed = false;
  sen::ObjectList<sen::Object> list;
  std::shared_ptr<sen::ObjectSource> readerSource;
  HeldComponent reader(wire, readerSide);
  reader.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      readerSource = api.getSource("net.bus");
      std::ignore = list.onAdded(
        [&](const auto& added)
        {
          for ([[maybe_unused]] const auto& object: added.untyped())
          {
            ++shown;
          }
        });
      return sen::kernel::done();
    });
  reader.onRun(
    [&](auto& api)
    {
      return api.execLoop(std::chrono::seconds(1),
                          [&]()
                          {
                            if (wanted && !subscribed)
                            {
                              readerSource->addSubscriber(
                                sen::Interest::make("SELECT * FROM net.bus", api.getTypes()), &list, true);
                              subscribed = true;
                            }
                            else if (!wanted && subscribed)
                            {
                              readerSource->removeSubscriber(&list, true);
                              subscribed = false;
                            }
                          });
    });

  {
    sen::kernel::TestKernel ownerKernel(&owner);
    sen::kernel::TestKernel readerKernel(&reader);

    std::atomic<bool> stop {false};
    std::thread ownerThread(
      [&]()
      {
        while (!stop)
        {
          ownerKernel.step();
        }
      });

    const auto meetFor = [&](std::chrono::seconds limit, const std::function<bool()>& done)
    {
      const auto end = std::chrono::steady_clock::now() + limit;
      while (!done() && std::chrono::steady_clock::now() < end)
      {
        handOver(wire);
        readerKernel.step();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    };

    for (int round = 0; round < rounds; ++round)
    {
      shown = 0U;
      wanted = true;
      meetFor(std::chrono::seconds(10), [&]() { return shown == objectCount; });
      EXPECT_EQ(shown, objectCount) << "in round " << round;

      wanted = false;
      int turns = 0;
      meetFor(std::chrono::seconds(10), [&]() { return ++turns > 20; });
    }

    stop = true;
    ownerThread.join();
    ownerSource.reset();
    readerSource.reset();
  }
}
