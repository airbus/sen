// === remote_proxy_test.cpp ===========================================================================================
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
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/native_object.h"
#include "sen/core/obj/object_provider.h"
#include "sen/core/obj/object_source.h"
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
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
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

//--------------------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------------------

class MyClassImpl final: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(MyClassImpl)

public:
  using MyClassBase::MyClassBase;
  ~MyClassImpl() override = default;

public:
  using MyClassBase::commit;
};

/// Joins the transports of two kernels of this program. Messages wait until the test delivers them, one at a time.
class Link
{
  SEN_NOCOPY_NOMOVE(Link)

public:
  Link() = default;
  ~Link() = default;

public:
  void start(std::size_t end, sen::kernel::TransportListener* listener) { ends_.at(end).listener = listener; }

  void join(std::size_t end, sen::ObjectOwnerId participant, sen::kernel::BusId bus, const std::string& busName)
  {
    ends_.at(end).participants.push_back({participant, bus, busName});
  }

  void send(std::size_t from, sen::ObjectOwnerId to, sen::kernel::BusId bus, bool toAll, std::vector<uint8_t> bytes)
  {
    const std::scoped_lock lock(mutex_);
    messages_.push_back({1U - from, to, bus, toAll, std::make_shared<std::vector<uint8_t>>(std::move(bytes))});
  }

  /// Tells each end of the participants of the other.
  void connect()
  {
    for (std::size_t end = 0U; end < ends_.size(); ++end)
    {
      sen::kernel::ProcessInfo info {};
      info.processId = static_cast<uint32_t>(2U - end);
      info.appName = "peer";
      for (const auto& participant: ends_.at(1U - end).participants)
      {
        const sen::kernel::ParticipantAddr address {sen::kernel::ProcessId(info.processId), participant.id};
        ends_.at(end).listener->remoteParticipantJoinedBus(address, info, participant.bus, participant.busName);
      }
    }

    // each end answers with a message once it knows the other
    waitUntil(
      [this]()
      {
        const std::scoped_lock lock(mutex_);
        return messages_.size() >= ends_.size();
      });
  }

  /// Tells each end that the program at the other is gone. What was still under way is lost.
  void disconnect()
  {
    for (std::size_t end = 0U; end < ends_.size(); ++end)
    {
      ends_.at(end).listener->remoteProcessLost(sen::kernel::ProcessId(static_cast<uint32_t>(2U - end)));
    }
    const std::scoped_lock lock(mutex_);
    messages_.clear();
  }

  /// Delivers the messages and their answers, until none is left.
  void deliverAll()
  {
    while (true)
    {
      Message message;
      {
        const std::scoped_lock lock(mutex_);
        if (messages_.empty())
        {
          return;
        }
        message = std::move(messages_.front());
        messages_.pop_front();
      }
      deliver(std::move(message));
    }
  }

private:
  struct Participant
  {
    sen::ObjectOwnerId id;
    sen::kernel::BusId bus;
    std::string busName;
  };

  struct End
  {
    sen::kernel::TransportListener* listener = nullptr;
    std::vector<Participant> participants;
  };

  struct Message
  {
    std::size_t end = 0U;
    sen::ObjectOwnerId to {0U};
    sen::kernel::BusId bus {0U};
    bool toAll = false;
    std::shared_ptr<std::vector<uint8_t>> bytes;
  };

  using BufferHandle = sen::kernel::TransportListener::ByteBufferHandle;

  void deliver(Message message)
  {
    auto* listener = ends_.at(message.end).listener;
    const auto span = sen::makeConstSpan(message.bytes->data(), message.bytes->size());
    const std::weak_ptr<std::vector<uint8_t>> inUse = message.bytes;
    BufferHandle handle(message.bytes.get(), [bytes = message.bytes](auto* /*buffer*/) {});
    message.bytes.reset();

    if (message.toAll)
    {
      listener->remoteBroadcastMessageReceived(message.bus, span, std::move(handle));
    }
    else
    {
      listener->remoteMessageReceived(message.to, message.bus, span, std::move(handle), true);
    }

    // the kernel lets go of a handled message when it takes others, so send some that reach nobody
    waitUntil(
      [&]()
      {
        static constexpr std::array<uint8_t, 1U> nothing {};
        for (int i = 0; i < 8; ++i)
        {
          listener->remoteMessageReceived(
            sen::ObjectOwnerId(0U), message.bus, sen::makeConstSpan(nothing.data(), nothing.size()), {}, true);
        }
        return inUse.expired();
      });
  }

  static void waitUntil(const std::function<bool()>& done)
  {
    for (int i = 0; i < 10000; ++i)
    {
      if (done())
      {
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ADD_FAILURE() << "waited too long for the other kernel";
  }

private:
  std::array<End, 2U> ends_;
  std::mutex mutex_;
  std::deque<Message> messages_;
};

class LinkTransport final: public sen::kernel::Transport
{
  SEN_NOCOPY_NOMOVE(LinkTransport)

public:
  LinkTransport(const std::string& sessionName, std::shared_ptr<Link> link, std::size_t end)
    : Transport(sessionName), link_(std::move(link)), end_(end)
  {
    info_.processId = static_cast<uint32_t>(end + 1U);
    info_.sessionName = sessionName;
  }
  ~LinkTransport() override = default;

public:
  void start(sen::kernel::TransportListener* listener) override { link_->start(end_, listener); }

  void sendTo(sen::kernel::ParticipantAddr& to,
              sen::kernel::BusId& busId,
              sen::TransportMode mode,
              sen::MemBlockPtr data) override
  {
    const auto span = data->getConstSpan();
    link_->send(end_, to.id, busId, mode == sen::TransportMode::multicast, {span.begin(), span.end()});
  }

  void sendTo(sen::kernel::ParticipantAddr& to,
              sen::kernel::BusId& busId,
              sen::TransportMode mode,
              sen::MemBlockPtr data1,
              sen::MemBlockPtr data2) override
  {
    const auto first = data1->getConstSpan();
    const auto second = data2->getConstSpan();
    std::vector<uint8_t> bytes(first.begin(), first.end());
    bytes.insert(bytes.end(), second.begin(), second.end());
    link_->send(end_, to.id, busId, mode == sen::TransportMode::multicast, std::move(bytes));
  }

  void localParticipantJoinedBus(sen::ObjectOwnerId participant,
                                 sen::kernel::BusId bus,
                                 const std::string& busName) override
  {
    link_->join(end_, participant, bus, busName);
  }

  void localParticipantLeftBus(sen::ObjectOwnerId /*participant*/,
                               sen::kernel::BusId /*bus*/,
                               const std::string& /*busName*/) override
  {
  }

  [[nodiscard]] const sen::kernel::ProcessInfo& getOwnInfo() const noexcept override { return info_; }
  void stop() noexcept override {}
  [[nodiscard]] sen::kernel::TransportStats fetchStats() const override { return {}; }

  TimerId startTimer(std::chrono::steady_clock::duration /*timeout*/,
                     std::function<void()>&& /*timeoutCallback*/) override
  {
    return {1U};
  }
  bool cancelTimer(TimerId /*id*/) override { return true; }

private:
  std::shared_ptr<Link> link_;
  std::size_t end_;
  sen::kernel::ProcessInfo info_ {};
};

/// A component whose kernel uses one end of a link.
class LinkedComponent final: public sen::kernel::TestComponent
{
  SEN_NOCOPY_NOMOVE(LinkedComponent)

public:
  LinkedComponent(std::shared_ptr<Link> link, std::size_t end): link_(std::move(link)), end_(end) {}
  ~LinkedComponent() override = default;

  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& api) override
  {
    api.installTransportFactory(
      [link = link_, end = end_](const std::string& sessionName, std::unique_ptr<sen::kernel::Tracer> /*tracer*/)
      { return std::make_unique<LinkTransport>(sessionName, link, end); },
      1U);
    return sen::Ok();
  }

private:
  std::shared_ptr<Link> link_;
  std::size_t end_;
};

/// An owner of one object and a reader, each in its own kernel. The object starts with prop 6 and note 1.
class RemoteProxy: public testing::Test
{
protected:
  using Reader = sen::Subscription<test::MyClassInterface>;

  void SetUp() override
  {
    owner_.onInit(
      [this](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        ownerBus_ = api.getSource("net.test");
        object_->setNextProp(6);
        object_->setNextNote(1);
        ownerBus_->add(object_);
        return sen::kernel::done();
      });
    owner_.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });

    reader_.onInit(
      [this](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        api.getTypes().add(test::MyClassInterface::meta());
        readerBus_ = api.getSource("net.test");
        readerQueue_ = api.getWorkQueue();
        return sen::kernel::done();
      });
    reader_.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });

    ownerKernel_ = std::make_unique<sen::kernel::TestKernel>(&owner_);
    readerKernel_ = std::make_unique<sen::kernel::TestKernel>(&reader_);
    ownerKernel_->step(2U);
    readerKernel_->step(2U);
    link_->connect();
    link_->deliverAll();
  }

  void TearDown() override
  {
    ownerBus_.reset();
    readerBus_.reset();
    readerKernel_.reset();
    ownerKernel_.reset();
  }

  /// Subscribes the reader, and steps both kernels until it has seen what there is.
  void subscribe(Reader& subscription, const std::string& query)
  {
    subscription.attachTo(readerBus_, sen::Interest::make(query, readerKernel_->getTypes()), true);
    readerKernel_->step();
    link_->deliverAll();
    stepOwner();
    readerKernel_->step(2U);
  }

  /// Steps the owner until its last change is out. The reader has it, but does not look yet.
  void stepOwner()
  {
    ownerKernel_->step(3U);
    link_->deliverAll();
  }

  /// The programs lose each other, and the reader sees that the object is gone. Then they connect again.
  void loseAndConnectAgain()
  {
    link_->disconnect();
    ownerKernel_->step(2U);
    readerKernel_->step(2U);
    link_->connect();
    link_->deliverAll();
    stepOwner();
    readerKernel_->step(2U);
  }

  [[nodiscard]] MyClassImpl& getObject() noexcept { return *object_; }
  [[nodiscard]] sen::impl::WorkQueue* getReaderQueue() const noexcept { return readerQueue_; }
  void stepReader() { readerKernel_->step(); }

  /// Asks the object that the reader sees for its prop, and notes the answers.
  void askForProp(const Reader& reader, std::vector<std::string>& answers)
  {
    ASSERT_EQ(reader.list.getObjects().size(), 1U);
    auto& object = (*reader.list.getObjects().begin())->asObject();
    object.invokeUntyped(object.getClass()->searchMethodByName("getProp"),
                         {},
                         {readerQueue_,
                          [&answers](const sen::MethodResult<sen::Var>& result)
                          { answers.emplace_back(result.isOk() ? "answered" : "error"); }});
  }

private:
  std::shared_ptr<Link> link_ = std::make_shared<Link>();
  std::shared_ptr<MyClassImpl> object_ = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});
  std::shared_ptr<sen::ObjectSource> ownerBus_;
  std::shared_ptr<sen::ObjectSource> readerBus_;
  sen::impl::WorkQueue* readerQueue_ = nullptr;
  LinkedComponent owner_ {link_, 0U};
  LinkedComponent reader_ {link_, 1U};
  std::unique_ptr<sen::kernel::TestKernel> ownerKernel_;
  std::unique_ptr<sen::kernel::TestKernel> readerKernel_;
};

/// An owner of one object, and a program with two readers, one of them slow. The object starts with prop 6 and note 1,
/// and the slow reader follows it while its prop is above 5.
class RemoteProxyOfTwoReaders: public testing::Test
{
protected:
  using Reader = sen::Subscription<test::MyClassInterface>;

  void SetUp() override
  {
    owner_.onInit(
      [this](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        ownerBus_ = api.getSource("net.test");
        object_->setNextProp(6);
        object_->setNextNote(1);
        ownerBus_->add(object_);
        return sen::kernel::done();
      });
    owner_.onRun(
      [this](auto& api)
      {
        return api.execLoop(std::chrono::seconds(1),
                            [this, &api]()
                            {
                              if (auto work = std::exchange(ownerWork_, nullptr))
                              {
                                work(api.getTime());
                              }
                            });
      });

    fast_.onInit(
      [this](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        api.getTypes().add(test::MyClassInterface::meta());
        fastBus_ = api.getSource("net.test");
        return sen::kernel::done();
      });
    fast_.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });

    slow_.onInit(
      [this](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        slowBus_ = api.getSource("net.test");
        return sen::kernel::done();
      });
    slow_.onRun([this](auto& api) { return api.execLoop(std::chrono::seconds(100), [this]() { ++slowCycles_; }); });

    ownerKernel_ = std::make_unique<sen::kernel::TestKernel>(&owner_);
    sen::kernel::KernelConfig config;
    config.addToLoad(makeToLoad("fast", fast_));
    config.addToLoad(makeToLoad("slow", slow_));
    readerKernel_ = std::make_unique<sen::kernel::TestKernel>(std::move(config));

    ownerKernel_->step(2U);
    runSlowReader();
    link_->connect();
    link_->deliverAll();

    inSlow_ = std::make_unique<Reader>();
    inSlow_->attachTo(slowBus_, makeInterest("SELECT test.MyClass FROM net.test WHERE prop > 5"), true);
    runSlowReader();
    stepOwner();
    stepOwner();
    runSlowReader();
    ASSERT_EQ(inSlow_->list.getObjects().size(), 1U);
    ASSERT_EQ((*inSlow_->list.getObjects().begin())->getNote(), 1);
  }

  void TearDown() override
  {
    inSlow_.reset();
    ownerBus_.reset();
    fastBus_.reset();
    slowBus_.reset();
    readerKernel_.reset();
    ownerKernel_.reset();
  }

  /// Takes the object out of the slow reader's query, changes its note, and starts the query of the fast reader. The
  /// slow reader has not looked since.
  void leaveSlowReader(Reader& inFast)
  {
    object_->setNextProp(4);
    stepOwner();
    object_->setNextNote(2);
    stepOwner();
    inFast.attachTo(fastBus_, makeInterest("SELECT test.MyClass FROM net.test WHERE prop < 0"), true);
    stepOwner();
  }

  /// Steps the owner until its last change is out. The readers have it, but do not look yet.
  void stepOwner()
  {
    ownerKernel_->step(3U);
    link_->deliverAll();
  }

  /// Steps the readers until the slow one has looked too.
  void runSlowReader()
  {
    const auto before = slowCycles_.load();
    for (int i = 0; i < 1000 && slowCycles_ == before; ++i)
    {
      readerKernel_->step();
    }
    ASSERT_NE(slowCycles_, before);
  }

  void stepFastReader()
  {
    const auto before = slowCycles_.load();
    readerKernel_->step(2U);
    ASSERT_EQ(slowCycles_, before);
  }

  [[nodiscard]] MyClassImpl& getObject() noexcept { return *object_; }
  [[nodiscard]] Link& getLink() noexcept { return *link_; }
  void stepOwnerOnly(std::size_t count) { ownerKernel_->step(count); }
  void inNextOwnerCycle(std::function<void(sen::TimeStamp)> work) { ownerWork_ = std::move(work); }

private:
  [[nodiscard]] static sen::kernel::KernelConfig::ComponentToLoad makeToLoad(const std::string& name,
                                                                             sen::kernel::Component& component)
  {
    sen::kernel::KernelConfig::ComponentToLoad result;
    result.config.group = 2;
    result.component.instance = &component;
    result.component.config.group = 2;
    result.component.info.name = name;
    return result;
  }

  [[nodiscard]] std::shared_ptr<sen::Interest> makeInterest(const std::string& query) const
  {
    return sen::Interest::make(query, readerKernel_->getTypes());
  }

private:
  std::shared_ptr<Link> link_ = std::make_shared<Link>();
  std::shared_ptr<MyClassImpl> object_ = std::make_shared<MyClassImpl>("myObject", sen::VarMap {});
  std::shared_ptr<sen::ObjectSource> ownerBus_;
  std::shared_ptr<sen::ObjectSource> fastBus_;
  std::shared_ptr<sen::ObjectSource> slowBus_;
  std::function<void(sen::TimeStamp)> ownerWork_;
  std::atomic<int> slowCycles_ {0};
  std::unique_ptr<Reader> inSlow_;
  LinkedComponent owner_ {link_, 0U};
  LinkedComponent fast_ {link_, 1U};
  sen::kernel::TestComponent slow_;
  std::unique_ptr<sen::kernel::TestKernel> ownerKernel_;
  std::unique_ptr<sen::kernel::TestKernel> readerKernel_;
};

//--------------------------------------------------------------------------------------------------------------
// Tests
//--------------------------------------------------------------------------------------------------------------

/// @test
/// An object that leaves an interest and comes back between two cycles of the reader is shown again, with the values
/// that changed while it was away.
TEST_F(RemoteProxy, AnObjectThatComesBackShowsWhatChangedWhileItWasAway)
{
  std::vector<std::string> told;  // before the reader, whose callbacks write to it until it goes
  Reader reader;
  std::ignore = reader.list.onAdded(
    [&](const auto& added)
    {
      for (const auto* object: added)
      {
        told.push_back("added " + std::to_string(object->getProp()) + " " + std::to_string(object->getNote()));
      }
    });
  std::ignore = reader.list.onRemoved([&](const auto& /*removed*/) { told.emplace_back("removed"); });
  subscribe(reader, "SELECT test.MyClass FROM net.test WHERE prop > 5");
  ASSERT_EQ(told, std::vector<std::string> {"added 6 1"});

  getObject().setNextProp(4);
  stepOwner();
  getObject().setNextNote(2);
  stepOwner();
  getObject().setNextProp(7);
  stepOwner();
  stepReader();

  const std::vector<std::string> expected {"added 6 1", "removed", "added 7 2"};
  EXPECT_EQ(told, expected);

  // later changes arrive too
  getObject().setNextProp(8);
  stepOwner();
  stepReader();
  ASSERT_EQ(reader.list.getObjects().size(), 1U);
  EXPECT_EQ((*reader.list.getObjects().begin())->getProp(), 8);
}

/// @test
/// An object of a program that was lost and is back shows its changes, also when the reader has kept the object that it
/// had before.
TEST_F(RemoteProxy, AnObjectOfAProgramThatIsBackShowsItsChanges)
{
  Reader reader;
  subscribe(reader, "SELECT test.MyClass FROM net.test");
  ASSERT_EQ(reader.list.getUntypedObjects().size(), 1U);
  const auto kept = reader.list.getUntypedObjects().front();

  loseAndConnectAgain();
  ASSERT_EQ(reader.list.getObjects().size(), 1U);

  getObject().setNextProp(9);
  stepOwner();
  stepReader();
  EXPECT_EQ((*reader.list.getObjects().begin())->getProp(), 9);
}

/// @test
/// A second interest in an object that the reader already has gives the same proxy, and no change is reported.
TEST_F(RemoteProxy, ASecondInterestReportsNoChange)
{
  Reader first;
  subscribe(first, "SELECT test.MyClass FROM net.test");
  ASSERT_EQ(first.list.getObjects().size(), 1U);
  auto* object = *first.list.getObjects().begin();

  int changes = 0;
  auto guard = object->onPropChanged({getReaderQueue(), [&]() { ++changes; }});

  Reader second;
  subscribe(second, "SELECT test.MyClass FROM net.test WHERE prop > 5");
  stepOwner();
  stepReader();

  ASSERT_EQ(second.list.getObjects().size(), 1U);
  EXPECT_EQ(*second.list.getObjects().begin(), object);
  EXPECT_EQ(changes, 0);
}

/// @test
/// A call stays open when its object goes and comes back between two cycles of the reader.
TEST_F(RemoteProxy, ACallToAnObjectThatComesBackIsAnswered)
{
  std::vector<std::string> answers;
  Reader reader;
  subscribe(reader, "SELECT test.MyClass FROM net.test WHERE prop > 5");

  for (const int prop: {4, 7})
  {
    getObject().setNextProp(prop);
    stepOwner();
  }
  askForProp(reader, answers);
  stepReader();
  stepReader();
  EXPECT_TRUE(answers.empty());

  // the first gets the call, the second its answer
  stepOwner();
  stepOwner();
  stepReader();
  EXPECT_EQ(answers, std::vector<std::string> {"answered"});
}

/// @test
/// A call ends once, with an error, when its object goes, comes back and goes again between two cycles of the reader.
TEST_F(RemoteProxy, ACallToAnObjectThatGoesTwiceEndsOnce)
{
  std::vector<std::string> answers;
  Reader reader;
  subscribe(reader, "SELECT test.MyClass FROM net.test WHERE prop > 5");

  for (const int prop: {4, 7, 4})
  {
    getObject().setNextProp(prop);
    stepOwner();
  }
  askForProp(reader, answers);
  stepReader();
  stepReader();
  EXPECT_EQ(answers, std::vector<std::string> {"error"});

  stepOwner();
  stepOwner();
  stepReader();
  EXPECT_EQ(answers.size(), 1U);
}

/// @test
/// A reader gets the values that an object has now, also when another reader of its program has not looked since the
/// object left its interest.
TEST_F(RemoteProxyOfTwoReaders, OneGetsTheLatestValuesWhileTheOtherHasNotLooked)
{
  Reader inFast;
  leaveSlowReader(inFast);
  getObject().setNextProp(-1);
  stepOwner();
  stepFastReader();

  ASSERT_EQ(inFast.list.getObjects().size(), 1U);
  const auto* object = *inFast.list.getObjects().begin();
  EXPECT_EQ(object->getProp(), -1);
  EXPECT_EQ(object->getNote(), 2);

  // later changes arrive too
  getObject().setNextNote(3);
  stepOwner();
  stepFastReader();
  EXPECT_EQ(object->getNote(), 3);
}

/// @test
/// A change made after the first values were asked for arrives, also when an earlier commit of the same cycle has the
/// same time.
TEST_F(RemoteProxyOfTwoReaders, OneGetsAChangeWithTheTimeOfTheFirstValues)
{
  Reader inFast;
  leaveSlowReader(inFast);
  getObject().setNextProp(-1);
  stepOwnerOnly(3U);
  inNextOwnerCycle(
    [this](sen::TimeStamp now)
    {
      getObject().commit(now);
      getLink().deliverAll();
      getObject().setNextNote(3);
    });
  stepOwner();
  stepFastReader();

  ASSERT_EQ(inFast.list.getObjects().size(), 1U);
  EXPECT_EQ((*inFast.list.getObjects().begin())->getNote(), 3);
}

}  // namespace
