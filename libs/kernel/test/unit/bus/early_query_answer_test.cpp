// === early_query_answer_test.cpp =====================================================================================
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
#include "sen/core/meta/var.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object_list.h"
#include "sen/core/obj/object_provider.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel_config.h"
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

// Two kernels in one process. Each has a transport that keeps what it sends until it is handed to the other side.

namespace
{

constexpr std::size_t ownerSide = 0U;
constexpr std::size_t readerSide = 1U;

class MyClassImpl: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(MyClassImpl)

  using MyClassBase::MyClassBase;

  ~MyClassImpl() override = default;
};

/// A join or a message, as one side sent it.
struct Sent
{
  bool join = false;
  sen::TransportMode mode = sen::TransportMode::confirmed;
  uint32_t participant = 0U;  // the one that joined, or the one that a message is for
  uint32_t bus = 0U;
  std::string busName;
  std::vector<uint8_t> bytes;
};

class HeldTransport;

/// What each side sent and is not handed over yet, and each side's transport.
class Wire
{
public:
  void push(std::size_t to, Sent sent)
  {
    const std::scoped_lock lock(mutex_);
    waiting_.at(to).push_back(std::move(sent));
  }

  void setTransport(std::size_t side, HeldTransport* transport) { transports_.at(side) = transport; }

  /// Hands over what both sides sent, and what they answer, until neither has said anything for that long.
  void settle(std::chrono::milliseconds quiet = std::chrono::milliseconds(20));

  /// The same, but not before the reader has been told of an object. False: it was told of none for a long time.
  [[nodiscard]] bool settleAnswered();

private:
  /// How many it handed over.
  std::size_t handOver(std::size_t side);

private:
  std::array<HeldTransport*, 2U> transports_ {nullptr, nullptr};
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

  void start(sen::kernel::TransportListener* listener) override { listener_ = listener; }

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
    wire_.push(1U - side_, Sent {true, sen::TransportMode::confirmed, participant.get(), bus.get(), busName, {}});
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

  void stop() noexcept override {}

  [[nodiscard]] sen::kernel::TransportStats fetchStats() const override { return {}; }

  TimerId startTimer(std::chrono::steady_clock::duration timeout, std::function<void()>&& timeoutCallback) override
  {
    std::ignore = timeout;
    std::ignore = timeoutCallback;
    const TimerId id(++lastTimer_);
    return id;
  }

  bool cancelTimer(TimerId id) override
  {
    std::ignore = id;
    return true;
  }

  /// The next message that this side sends is answered before it is sent, as far as the sender can tell.
  void answerNextAtOnce() noexcept { answeredAtOnce_ = true; }

  /// Whether it was.
  [[nodiscard]] bool wasAnsweredAtOnce() const noexcept { return wasAnswered_; }

  /// Hands this side something the other side sent.
  void receive(const Sent& sent, const sen::kernel::ProcessInfo& from)
  {
    const sen::kernel::BusId bus(sent.bus);
    if (sent.join)
    {
      sen::kernel::ParticipantAddr addr;
      addr.proc = sen::kernel::ProcessId(from.processId);
      addr.id = sen::ObjectOwnerId(sent.participant);
      listener_->remoteParticipantJoinedBus(addr, from, bus, sent.busName);
      return;
    }

    auto buffer = listener_->getBufferManager().getBuffer(sent.bytes.size());
    buffer->assign(sent.bytes.begin(), sent.bytes.end());
    const auto span = sen::makeConstSpan(buffer->data(), buffer->size());
    if (sent.mode == sen::TransportMode::multicast)
    {
      listener_->remoteBroadcastMessageReceived(bus, span, std::move(buffer));
    }
    else
    {
      listener_->remoteMessageReceived(sen::ObjectOwnerId(sent.participant), bus, span, std::move(buffer), true);
    }
  }

private:
  void send(const sen::kernel::ParticipantAddr& to,
            const sen::kernel::BusId& busId,
            sen::TransportMode mode,
            std::initializer_list<sen::MemBlockPtr> blocks)
  {
    Sent sent {false, mode, to.id.get(), busId.get(), {}, {}};
    for (const auto& block: blocks)
    {
      const auto bytes = sen::makeConstSpan(block->data(), block->size());
      sent.bytes.insert(sent.bytes.end(), bytes.begin(), bytes.end());
    }
    wire_.push(1U - side_, std::move(sent));

    if (answeredAtOnce_.exchange(false))
    {
      wasAnswered_ = wire_.settleAnswered();
    }
  }

private:
  Wire& wire_;
  std::size_t side_;
  sen::kernel::ProcessInfo info_;
  sen::kernel::TransportListener* listener_ = nullptr;
  std::atomic<uint64_t> lastTimer_ {0U};
  std::atomic_bool answeredAtOnce_ {false};
  std::atomic_bool wasAnswered_ {false};
};

std::size_t Wire::handOver(std::size_t side)
{
  std::deque<Sent> all;
  {
    const std::scoped_lock lock(mutex_);
    all.swap(waiting_.at(side));
  }
  for (const auto& sent: all)
  {
    transports_.at(side)->receive(sent, transports_.at(1U - side)->getOwnInfo());
  }
  return all.size();
}

void Wire::settle(std::chrono::milliseconds quiet)
{
  for (auto last = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - last < quiet;)
  {
    const auto toOwner = handOver(ownerSide);
    const auto toReader = handOver(readerSide);
    if (toOwner + toReader != 0U)
    {
      last = std::chrono::steady_clock::now();
    }
    std::this_thread::sleep_for(std::chrono::microseconds(100));
  }
}

bool Wire::settleAnswered()
{
  constexpr std::size_t answers = 2U;  // that there is an object, then its values
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  for (std::size_t answered = 0U; answered < answers; answered += handOver(readerSide))
  {
    if (std::chrono::steady_clock::now() >= end)
    {
      return false;
    }
    handOver(ownerSide);
    std::this_thread::sleep_for(std::chrono::microseconds(100));
  }
  settle(std::chrono::milliseconds(200));  // the reader takes the last answer in a thread of its own
  return true;
}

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
        transport_ = transport.get();
        return transport;
      },
      1U);
    return sen::kernel::TestComponent::preload(std::move(api));
  }

  [[nodiscard]] HeldTransport& getTransport() const { return *transport_; }

private:
  Wire& wire_;
  std::size_t side_;
  HeldTransport* transport_ = nullptr;
};

void addComponent(sen::kernel::KernelConfig& config,
                  sen::kernel::Component& component,
                  const std::string& name,
                  uint32_t group)
{
  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.component.instance = &component;
  toLoad.component.info.name = name;
  toLoad.component.config.group = group;
  toLoad.config.group = group;
  config.addToLoad(std::move(toLoad));
}

/// A program with two components, of which only the second has an object, and a program that reads.
class EarlyQueryAnswer: public testing::Test
{
protected:
  using List = sen::ObjectList<test::MyClassInterface>;

  void SetUp() override
  {
    idle_.onInit([this](sen::kernel::InitApi&& api) { return join(api, idleSource_); });
    owner_.onInit(
      [this](sen::kernel::InitApi&& api)
      {
        auto result = join(api, ownerSource_);
        ownerSource_->add(object_);
        return result;
      });
    reader_.onInit(
      [this](sen::kernel::InitApi&& api)
      {
        api.getTypes().add(test::MyClassInterface::meta());
        types_ = &api.getTypes();
        return join(api, readerSource_);
      });
    reader_.onRun(
      [this](auto& api)
      {
        return api.execLoop(std::chrono::seconds(1),
                            [this]()
                            {
                              if (const auto action = std::exchange(action_, nullptr))
                              {
                                action();
                              }
                            });
      });

    const auto runIdle = [](sen::kernel::RunApi& api) { return api.execLoop(std::chrono::seconds(1), []() {}); };
    idle_.onRun(runIdle);
    owner_.onRun(runIdle);

    // the groups start one after the other, so the idle component is met first and asked first
    sen::kernel::KernelConfig config;
    addComponent(config, idle_, "idle", 2U);
    addComponent(config, owner_, "owner", 3U);
    ownerKernel_ = std::make_unique<sen::kernel::TestKernel>(std::move(config));
    readerKernel_ = std::make_unique<sen::kernel::TestKernel>(&reader_);
    cycle(3U);
  }

  void TearDown() override
  {
    action_ = [this]() { readerSource_->removeSubscriber(&list_, true); };
    cycle(2U);
    idleSource_.reset();
    ownerSource_.reset();
    readerSource_.reset();
    readerKernel_.reset();
    ownerKernel_.reset();
  }

  void cycle(std::size_t count)
  {
    for (std::size_t i = 0U; i < count; ++i)
    {
      wire_.settle();
      ownerKernel_->step();
      readerKernel_->step();
    }
  }

  /// Goes on until the reader is shown an object. The first steps of a program can be slow under a checker.
  void cycleUntilShown()
  {
    constexpr std::size_t mostSteps = 100U;
    for (std::size_t i = 0U; i < mostSteps && getShownCount() == 0U; ++i)
    {
      cycle(1U);
    }
  }

  void ask(bool answeredAtOnce)
  {
    action_ = [this, answeredAtOnce]()
    {
      if (answeredAtOnce)
      {
        reader_.getTransport().answerNextAtOnce();
      }
      readerSource_->addSubscriber(sen::Interest::make("SELECT test.MyClass FROM net.bus", *types_), &list_, true);
    };
  }

  [[nodiscard]] bool wasAnsweredAtOnce() const { return reader_.getTransport().wasAnsweredAtOnce(); }

  [[nodiscard]] std::size_t getShownCount() const { return list_.getObjects().size(); }

private:
  [[nodiscard]] static sen::kernel::PassResult join(sen::kernel::InitApi& api,
                                                    std::shared_ptr<sen::ObjectSource>& source)
  {
    source = api.getSource("net.bus");
    return sen::kernel::done();
  }

private:
  Wire wire_;
  HeldComponent idle_ {wire_, ownerSide};
  sen::kernel::TestComponent owner_;
  HeldComponent reader_ {wire_, readerSide};
  std::shared_ptr<MyClassImpl> object_ = std::make_shared<MyClassImpl>("object", sen::VarMap {});
  std::shared_ptr<sen::ObjectSource> idleSource_;
  std::shared_ptr<sen::ObjectSource> ownerSource_;
  std::shared_ptr<sen::ObjectSource> readerSource_;
  sen::CustomTypeRegistry* types_ = nullptr;
  std::function<void()> action_;
  List list_;
  std::unique_ptr<sen::kernel::TestKernel> ownerKernel_;
  std::unique_ptr<sen::kernel::TestKernel> readerKernel_;
};

}  // namespace

/// @test
/// A query shows the object of a component that is asked second.
/// @requirements(SEN-363)
TEST_F(EarlyQueryAnswer, TheSecondComponentIsRead)
{
  ask(false);
  cycleUntilShown();
  EXPECT_EQ(getShownCount(), 1U);
}

/// @test
/// The first question reaches the whole program. An answer that is back before the second question is sent counts.
/// @requirements(SEN-363)
TEST_F(EarlyQueryAnswer, AnAnswerBeforeTheQuestionIsKept)
{
  ask(true);
  cycleUntilShown();
  EXPECT_TRUE(wasAnsweredAtOnce());
  EXPECT_EQ(getShownCount(), 1U);
}
