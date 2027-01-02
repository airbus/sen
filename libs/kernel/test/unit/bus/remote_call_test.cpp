// === remote_call_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "../support/memory_network.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/native_object.h"
#include "sen/core/obj/object_list.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "test_kernel/stl/inbox.stl.h"
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

constexpr uint32_t ownerProcess = 1U;
constexpr uint32_t readerProcess = 2U;

// The first byte of a message between kernels, as the bus numbers it (MessageCategory).
constexpr uint8_t methodCallConfirmed = 3U;
constexpr uint8_t methodResponse = 4U;

class Published final: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(Published)

public:
  using MyClassBase::MyClassBase;
  ~Published() override = default;
};

/// Keeps the size of the last text given to it, and answers with a text of the size it was asked for.
class Mailbox final: public test::InboxBase
{
public:
  SEN_NOCOPY_NOMOVE(Mailbox)

public:
  explicit Mailbox(const std::string& name): InboxBase(name, sen::VarMap {}) {}
  ~Mailbox() override = default;

public:
  [[nodiscard]] std::size_t getLastSize() const noexcept { return lastSize_; }

protected:
  std::string takeImpl(const std::string& text, uint32_t answerSize) override
  {
    lastSize_ = text.size();
    std::string answer(answerSize, 'y');
    return answer;
  }

private:
  std::atomic<std::size_t> lastSize_ {0U};
};

/// Publishes one object on the bus.
class Owner
{
public:
  SEN_NOCOPY_NOMOVE(Owner)

public:
  explicit Owner(std::shared_ptr<sen::NativeObject> object): object_(std::move(object))
  {
    component_.onRun(
      [this](auto& api)
      {
        source_ = api.getSource("session.bus");
        source_->add(object_);
        return api.execLoop(std::chrono::milliseconds(10), []() {});
      });
    component_.onUnload(
      [this](auto&& /*api*/)
      {
        source_.reset();
        return sen::kernel::done();
      });
  }
  ~Owner() = default;

  [[nodiscard]] sen::kernel::TestComponent& getComponent() noexcept { return component_; }
  [[nodiscard]] uint32_t getObjectId() const noexcept { return object_->getId().get(); }

private:
  sen::kernel::TestComponent component_;
  std::shared_ptr<sen::NativeObject> object_;
  std::shared_ptr<sen::ObjectSource> source_;
};

/// Looks at one object by its name.
class Reader
{
public:
  SEN_NOCOPY_NOMOVE(Reader)

public:
  explicit Reader(const std::string& objectName)
  {
    component_.onRun(
      [this, objectName](auto& api)
      {
        api.getTypes().add(test::MyClassInterface::meta());
        std::ignore = objects_.onAdded([this](const auto& /*added*/) { found_ = true; });
        source_ = api.getSource("session.bus");
        const auto query = "SELECT test.MyClass FROM session.bus WHERE name = \"" + objectName + "\"";
        interest_ = sen::Interest::make(query, api.getTypes());
        source_->addSubscriber(interest_, &objects_, true);
        return api.execLoop(std::chrono::milliseconds(10), []() {});
      });
    component_.onUnload(
      [this](auto&& /*api*/)
      {
        source_->removeSubscriber(interest_, &objects_, true);
        source_.reset();
        return sen::kernel::done();
      });
  }
  ~Reader() = default;

  [[nodiscard]] sen::kernel::TestComponent& getComponent() noexcept { return component_; }
  [[nodiscard]] bool hasFoundItsObject() const noexcept { return found_; }

private:
  sen::kernel::TestComponent component_;
  std::shared_ptr<sen::Interest> interest_;
  std::shared_ptr<sen::ObjectSource> source_;
  sen::ObjectList<test::MyClassInterface> objects_;
  std::atomic<bool> found_ {false};
};

/// Gives one text, once, to an object found by its name, and asks for an answer of some size.
class Caller
{
public:
  SEN_NOCOPY_NOMOVE(Caller)

public:
  Caller(const std::string& objectName, std::string text, uint32_t answerSize)
  {
    component_.onRun(
      [this, objectName, text = std::move(text), answerSize](auto& api)
      {
        api.getTypes().add(test::InboxInterface::meta());
        std::ignore = objects_.onAdded(
          [this, text, answerSize, queue = api.getWorkQueue()](const auto& added)
          {
            for (auto* object: added)
            {
              try
              {
                object->take(text,
                             answerSize,
                             {queue,
                              [this, answerSize](const auto& result)
                              { answered_ = !result.isError() && result.getValue().size() == answerSize; }});
              }
              catch (const std::exception& /*error*/)
              {
                refused_ = true;
              }
            }
          });
        source_ = api.getSource("session.bus");
        const auto query = "SELECT test.Inbox FROM session.bus WHERE name = \"" + objectName + "\"";
        interest_ = sen::Interest::make(query, api.getTypes());
        source_->addSubscriber(interest_, &objects_, true);
        return api.execLoop(std::chrono::milliseconds(10), []() {});
      });
    component_.onUnload(
      [this](auto&& /*api*/)
      {
        source_->removeSubscriber(interest_, &objects_, true);
        source_.reset();
        return sen::kernel::done();
      });
  }
  ~Caller() = default;

  [[nodiscard]] sen::kernel::TestComponent& getComponent() noexcept { return component_; }
  [[nodiscard]] bool wasAnswered() const noexcept { return answered_; }
  [[nodiscard]] bool wasRefused() const noexcept { return refused_; }

private:
  sen::kernel::TestComponent component_;
  std::shared_ptr<sen::Interest> interest_;
  std::shared_ptr<sen::ObjectSource> source_;
  sen::ObjectList<test::InboxInterface> objects_;
  std::atomic<bool> answered_ {false};
  std::atomic<bool> refused_ {false};
};

void addComponent(sen::kernel::KernelConfig& config, sen::kernel::Component& component, const char* name)
{
  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.component.instance = &component;
  toLoad.component.info.name = name;
  toLoad.config.group = 2;
  config.addToLoad(std::move(toLoad));
}

/// Steps both kernels until the condition holds. Messages between them are handled on other threads.
template <typename Condition>
[[nodiscard]] bool stepUntil(sen::kernel::TestKernel& one, sen::kernel::TestKernel& other, Condition&& condition)
{
  constexpr int maxSteps = 2000;
  for (int i = 0; i < maxSteps && !condition(); ++i)
  {
    one.step();
    other.step();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return condition();
}

}  // namespace

/// @test
/// A call from another program for a method that the class of the object does not have is answered with an
/// error.
TEST(RemoteCall, aCallThatDoesNotFitTheClassIsAnsweredWithAnError)
{
  sen::kernel::test::MemoryNetwork network;

  std::atomic<bool> answered {false};
  network.setFilter(
    [&answered](uint32_t from, const std::vector<uint8_t>& bytes)
    {
      if (from == ownerProcess && !bytes.empty() && bytes.front() == methodResponse)
      {
        answered = true;
      }
      return false;
    });

  Owner owner(std::make_shared<Published>("north", sen::VarMap {}));
  sen::kernel::test::MemoryNetwork::Connector ownerConnector(network, ownerProcess);
  sen::kernel::KernelConfig ownerConfig;
  addComponent(ownerConfig, ownerConnector, "network");
  addComponent(ownerConfig, owner.getComponent(), "owner");

  Reader reader("north");
  sen::kernel::test::MemoryNetwork::Connector readerConnector(network, readerProcess);
  sen::kernel::KernelConfig readerConfig;
  addComponent(readerConfig, readerConnector, "network");
  addComponent(readerConfig, reader.getComponent(), "reader");

  sen::kernel::TestKernel ownerKernel(std::move(ownerConfig));
  sen::kernel::TestKernel readerKernel(std::move(readerConfig));
  ASSERT_TRUE(stepUntil(ownerKernel, readerKernel, [&]() { return reader.hasFoundItsObject(); }));

  // a call of a method that the class does not have
  constexpr uint32_t unknownMethod = 0x600D600DU;
  std::vector<uint8_t> call;
  sen::ResizableBufferWriter writer(call);
  sen::OutputStream out(writer);
  out.writeUInt8(methodCallConfirmed);
  out.writeUInt32(0U);  // the caller
  out.writeUInt32(owner.getObjectId());
  out.writeUInt32(unknownMethod);
  out.writeUInt32(1U);  // the ticket
  out.writeUInt32(0U);  // the size of the arguments
  network.broadcast("bus", call);

  EXPECT_TRUE(stepUntil(ownerKernel, readerKernel, [&]() { return answered.load(); }));
}

class RemoteCallOfSize: public ::testing::TestWithParam<std::pair<std::size_t, std::size_t>>
{
};

/// @test
/// A best-effort call or answer that is too large for one datagram is sent confirmed, and arrives. The largest that
/// fits arrives too. The network refuses a larger message sent best effort, since a datagram cannot carry it.
TEST_P(RemoteCallOfSize, isAnswered)
{
  sen::kernel::test::MemoryNetwork network;

  auto mailbox = std::make_shared<Mailbox>("south");
  Owner owner(mailbox);
  sen::kernel::test::MemoryNetwork::Connector ownerConnector(network, ownerProcess);
  sen::kernel::KernelConfig ownerConfig;
  addComponent(ownerConfig, ownerConnector, "network");
  addComponent(ownerConfig, owner.getComponent(), "owner");

  // a call has 21 bytes in front of its arguments and an answer has 14, and each text has 4 for its length
  const auto [callSize, answerSize] = GetParam();
  const std::string text(callSize - 21U - 4U - sizeof(uint32_t), 'x');
  Caller caller("south", text, static_cast<uint32_t>(answerSize - 14U - 4U));
  sen::kernel::test::MemoryNetwork::Connector callerConnector(network, readerProcess);
  sen::kernel::KernelConfig callerConfig;
  addComponent(callerConfig, callerConnector, "network");
  addComponent(callerConfig, caller.getComponent(), "caller");

  sen::kernel::TestKernel ownerKernel(std::move(ownerConfig));
  sen::kernel::TestKernel callerKernel(std::move(callerConfig));
  ASSERT_TRUE(stepUntil(ownerKernel, callerKernel, [&]() { return caller.wasAnswered() || caller.wasRefused(); }));

  EXPECT_FALSE(caller.wasRefused());
  EXPECT_TRUE(caller.wasAnswered());
  EXPECT_EQ(mailbox->getLastSize(), text.size());
}

INSTANTIATE_TEST_SUITE_P(BestEffort,
                         RemoteCallOfSize,
                         ::testing::Values(std::pair {65499U, 100U},
                                           std::pair {65500U, 100U},
                                           std::pair {65527U, 100U},
                                           std::pair {65528U, 100U},
                                           std::pair {100U, 65499U},
                                           std::pair {100U, 65500U},
                                           std::pair {100U, 65527U},
                                           std::pair {100U, 65528U}));
