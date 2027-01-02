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
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <initializer_list>
#include <iostream>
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

  void emitConfirmed() { somethingElseHappened(1); }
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
    all_.at(to).push_back(sent);
    waiting_.at(to).push_back(std::move(sent));
  }

  [[nodiscard]] std::deque<Sent> take(std::size_t to)
  {
    const std::scoped_lock lock(mutex_);
    return std::exchange(waiting_.at(to), {});
  }

  void setTransport(std::size_t side, HeldTransport* transport) { transports_.at(side).store(transport); }

  /// Everything ever sent to this side, in order.
  [[nodiscard]] std::vector<Sent> getAllSentTo(std::size_t side) const
  {
    const std::scoped_lock lock(mutex_);
    return all_.at(side);
  }

  [[nodiscard]] HeldTransport* getTransport(std::size_t side) const { return transports_.at(side).load(); }

private:
  std::array<std::atomic<HeldTransport*>, 2U> transports_ {nullptr, nullptr};
  mutable std::mutex mutex_;
  std::array<std::deque<Sent>, 2U> waiting_;
  std::array<std::vector<Sent>, 2U> all_;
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
    holdIfAsked(to, mode);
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
      sen::kernel::ParticipantAddr addr {};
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

  /// Tells this side that a process is gone, as the network does.
  void lose(uint32_t process)
  {
    if (auto* listener = listener_.load(); listener != nullptr)
    {
      listener->remoteProcessLost(sen::kernel::ProcessId(process));
    }
  }

  /// How many best-effort messages this side has sent.
  [[nodiscard]] uint64_t getBestEffortCount() const { return bestEffort_; }

  /// How many confirmed messages this side has sent.
  [[nodiscard]] uint64_t getConfirmedCount() const { return confirmed_; }

  /// The next confirmed events or values wait in the transport until letGo().
  void holdNext()
  {
    const std::scoped_lock lock(holdMutex_);
    holdNext_ = true;
    released_ = false;
    heldFor_ = 0U;
  }

  /// Waits until something is held. Returns the process it goes to, or zero after 10 s.
  [[nodiscard]] uint32_t waitUntilHeld()
  {
    std::unique_lock lock(holdMutex_);
    holdChanged_.wait_for(lock, std::chrono::seconds(10), [this]() { return heldFor_ != 0U; });
    return heldFor_;
  }

  void letGo()
  {
    const std::scoped_lock lock(holdMutex_);
    holdNext_ = false;
    released_ = true;
    holdChanged_.notify_all();
  }

private:
  void holdIfAsked(const sen::kernel::ParticipantAddr& to, sen::TransportMode mode)
  {
    std::unique_lock lock(holdMutex_);
    if (!holdNext_ || mode != sen::TransportMode::confirmed)
    {
      return;
    }

    holdNext_ = false;
    heldFor_ = to.proc.get();
    holdChanged_.notify_all();
    holdChanged_.wait(lock, [this]() { return released_; });
  }

  void send(const sen::kernel::ParticipantAddr& to,
            const sen::kernel::BusId& busId,
            sen::TransportMode mode,
            std::initializer_list<sen::MemBlockPtr> blocks)
  {
    if (mode != sen::TransportMode::confirmed)
    {
      ++bestEffort_;
      return;
    }

    ++confirmed_;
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
  std::atomic<uint64_t> bestEffort_ {0U};
  std::atomic<uint64_t> confirmed_ {0U};
  std::mutex holdMutex_;
  std::condition_variable holdChanged_;
  bool holdNext_ = false;
  bool released_ = false;
  uint32_t heldFor_ = 0U;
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

namespace
{

/// The messages by which a program joins the bus and asks for the owner's objects, taken once from a real reader.
/// They are handed to another owner as often as a test wants, for remote programs that do not exist.
[[nodiscard]] std::vector<Sent> recordASubscriber()
{
  Wire wire;
  auto emitter = std::make_shared<Emitter>("emitter", sen::VarMap {});
  std::shared_ptr<sen::ObjectSource> ownerSource;
  HeldComponent owner(wire, ownerSide);
  owner.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      ownerSource = api.getSource("net.bus");
      ownerSource->add(emitter);
      return sen::kernel::done();
    });
  owner.onRun([&](auto& api) { return api.execLoop(std::chrono::seconds(1), [&]() {}); });

  std::atomic<std::size_t> shown {0U};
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
      readerSource->addSubscriber(sen::Interest::make("SELECT * FROM net.bus", api.getTypes()), &list, true);
      return sen::kernel::done();
    });
  reader.onRun([&](auto& api) { return api.execLoop(std::chrono::seconds(1), [&]() {}); });

  sen::kernel::TestKernel ownerKernel(&owner);
  sen::kernel::TestKernel readerKernel(&reader);
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (shown == 0U && std::chrono::steady_clock::now() < end)
  {
    handOver(wire);
    ownerKernel.step();
    readerKernel.step();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  EXPECT_EQ(shown, 1U);

  readerSource->removeSubscriber(&list, false);
  ownerSource.reset();
  readerSource.reset();
  return wire.getAllSentTo(ownerSide);
}

/// Lets a remote program join the owner's bus and subscribe.
void joinAndSubscribe(HeldTransport& owner, const std::vector<Sent>& messages, uint32_t process)
{
  sen::kernel::ProcessInfo info = owner.getOwnInfo();
  info.processId = process;
  info.appName = "remote" + std::to_string(process);

  for (auto message: messages)
  {
    // each program's participant has an address of its own
    message.participant += process;
    owner.receive(message, info);
  }
}

/// A kernel with emitters on net.bus, stepped by a thread of its own. The first of them emit in each step.
class SteppedOwner
{
public:
  SEN_NOCOPY_NOMOVE(SteppedOwner)

  SteppedOwner(std::size_t objectCount, std::size_t emittingCount, bool confirmed): owner_(wire_, ownerSide)
  {
    owner_.onInit(
      [this, objectCount](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        source_ = api.getSource("net.bus");
        for (std::size_t i = 0U; i < objectCount; ++i)
        {
          emitters_.push_back(std::make_shared<Emitter>("emitter" + std::to_string(i), sen::VarMap {}));
          source_->add(emitters_.back());
        }
        return sen::kernel::done();
      });
    owner_.onRun(
      [this, emittingCount, confirmed](auto& api)
      {
        return api.execLoop(std::chrono::seconds(1),
                            [this, emittingCount, confirmed]()
                            {
                              for (std::size_t i = 0U; i < emittingCount; ++i)
                              {
                                confirmed ? emitters_[i]->emitConfirmed() : emitters_[i]->emitOne();
                              }
                            });
      });
    kernel_ = std::make_unique<sen::kernel::TestKernel>(&owner_);
    kernel_->step(2);
    thread_ = std::thread(
      [this]()
      {
        while (!stop_)
        {
          kernel_->step();
          ++steps_;
        }
      });
  }

  ~SteppedOwner()
  {
    stop_ = true;
    thread_.join();
    source_.reset();
  }

  [[nodiscard]] HeldTransport& getTransport() const { return *wire_.getTransport(ownerSide); }

  /// Waits until done() holds, up to the limit, and returns whether it does.
  [[nodiscard]] static bool waitFor(const std::function<bool()>& done,
                                    std::chrono::seconds limit = std::chrono::seconds(10))
  {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (!done() && std::chrono::steady_clock::now() < end)
    {
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return done();
  }

  void waitSteps(uint64_t count)
  {
    const auto until = steps_ + count;
    EXPECT_TRUE(waitFor([&]() { return steps_ >= until; }));
  }

private:
  Wire wire_;
  std::vector<std::shared_ptr<Emitter>> emitters_;
  std::shared_ptr<sen::ObjectSource> source_;
  HeldComponent owner_;
  std::unique_ptr<sen::kernel::TestKernel> kernel_;
  std::atomic<bool> stop_ {false};
  std::atomic<uint64_t> steps_ {0U};
  std::thread thread_;
};

}  // namespace

/// @test
/// The only subscriber is lost, again and again, while the program sends its events. The flush does not call a remote
/// participant that has gone.
/// @requirements(SEN-369)
TEST(EventsWhileSubscribing, TheOnlySubscriberIsLostWhileEventsAreSent)
{
  constexpr int rounds = 200;
  const auto messages = recordASubscriber();

  SteppedOwner owner(500U, 500U, false);
  auto& transport = owner.getTransport();
  // fewer rounds where the program runs slowly
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(15);
  for (int round = 0; round < rounds && std::chrono::steady_clock::now() < end; ++round)
  {
    const auto before = transport.getBestEffortCount();
    joinAndSubscribe(transport, messages, 101U);
    const auto sending = [&]() { return transport.getBestEffortCount() > before; };
    if (!SteppedOwner::waitFor(sending, std::chrono::seconds(1)))
    {
      // two threads take the messages in, and a request that is taken before its join is lost: ask again
      std::cout << "asked again in round " << round << '\n';
      joinAndSubscribe(transport, messages, 101U);
    }
    ASSERT_TRUE(SteppedOwner::waitFor(sending)) << "round " << round;
    transport.lose(101U);
  }
  owner.waitSteps(2U);
}

/// @test
/// Two programs get confirmed events. While the flush sends to one, the other is lost. The flush does not use a
/// remote participant that has gone.
/// @requirements(SEN-369)
TEST(EventsWhileSubscribing, ASubscriberIsLostWhileAnotherIsSentConfirmedEvents)
{
  const auto messages = recordASubscriber();

  SteppedOwner owner(1U, 1U, true);
  auto& transport = owner.getTransport();
  // Two threads take the messages in, and a request that is taken before its join is lost: each asks twice.
  for (int i = 0; i < 2; ++i)
  {
    joinAndSubscribe(transport, messages, 101U);
    joinAndSubscribe(transport, messages, 202U);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
  owner.waitSteps(3U);

  transport.holdNext();
  const auto heldFor = transport.waitUntilHeld();
  EXPECT_TRUE(heldFor == 101U || heldFor == 202U);
  transport.lose(heldFor == 101U ? 202U : 101U);
  transport.letGo();
  owner.waitSteps(2U);
}

/// @test
/// While the program sends, its only subscriber leaves, comes back and leaves again. The next values are sent during
/// the second loss, and no object that is let go is used for them.
/// @requirements(SEN-369)
TEST(EventsWhileSubscribing, TheOnlySubscriberComesBackForAMoment)
{
  constexpr int rounds = 20;
  const auto messages = recordASubscriber();

  SteppedOwner owner(500U, 1U, true);
  auto& transport = owner.getTransport();
  const auto subscribe = [&]()
  {
    const auto before = transport.getConfirmedCount();
    const auto answered = [&]() { return transport.getConfirmedCount() > before; };
    joinAndSubscribe(transport, messages, 101U);
    if (!SteppedOwner::waitFor(answered, std::chrono::seconds(1)))
    {
      // two threads take the messages in, and a request that is taken before its join is lost: ask again
      joinAndSubscribe(transport, messages, 101U);
    }
    return SteppedOwner::waitFor(answered);
  };

  // fewer rounds where the program runs slowly
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(15);
  for (int round = 0; round < rounds && std::chrono::steady_clock::now() < end; ++round)
  {
    ASSERT_TRUE(subscribe()) << "round " << round;
    transport.holdNext();
    const auto heldFor = transport.waitUntilHeld();
    const auto start = std::chrono::steady_clock::now();
    transport.lose(101U);
    const auto lossTime = std::chrono::steady_clock::now() - start;
    const bool cameBack = subscribe();

    // the program sends its next values at another moment of the second loss in each round
    std::thread sendsAgain(
      [&]()
      {
        std::this_thread::sleep_for(lossTime * (round % 10) / 10);
        transport.letGo();
      });
    transport.lose(101U);
    sendsAgain.join();
    ASSERT_EQ(heldFor, 101U) << "round " << round;
    ASSERT_TRUE(cameBack) << "round " << round;
    owner.waitSteps(2U);
  }
}
