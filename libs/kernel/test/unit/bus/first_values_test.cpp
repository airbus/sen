// === first_values_test.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "../support/memory_network.h"

// implementation
#include "bus_protocol.stl.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object_list.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace
{

constexpr uint32_t ownerProcess = 1U;
constexpr uint32_t readerProcess = 2U;

// The first byte of a message between kernels, as the bus numbers it (MessageCategory).
constexpr uint8_t controlMessage = 0U;

constexpr const char* query = "SELECT test.MyClass FROM session.bus";

/// Takes part in the bus with no objects and no interests.
class Member
{
public:
  SEN_NOCOPY_NOMOVE(Member)

public:
  Member()
  {
    component_.onRun(
      [this](auto& api)
      {
        source_ = api.getSource("session.bus");
        return api.execLoop(std::chrono::milliseconds(10), []() {});
      });
    component_.onUnload(
      [this](auto&& /*api*/)
      {
        source_.reset();
        return sen::kernel::done();
      });
  }
  ~Member() = default;

  [[nodiscard]] sen::kernel::TestComponent& getComponent() noexcept { return component_; }

private:
  sen::kernel::TestComponent component_;
  std::shared_ptr<sen::ObjectSource> source_;
};

/// Joins the bus, looks at every object of the test class while it is told to ask, and keeps their names.
class Reader
{
public:
  SEN_NOCOPY_NOMOVE(Reader)

public:
  Reader()
  {
    component_.onRun(
      [this](auto& api)
      {
        api.getTypes().add(test::MyClassInterface::meta());
        std::ignore = objects_.onAdded(
          [this](const auto& added)
          {
            const std::lock_guard lock(mutex_);
            for (const auto* object: added)
            {
              names_.insert(std::string(object->asObject().getName()));
            }
          });
        interest_ = sen::Interest::make(query, api.getTypes());
        source_ = api.getSource("session.bus");
        hasJoined_ = true;
        return api.execLoop(std::chrono::milliseconds(10), [this]() { followAsking(); });
      });
    component_.onUnload(
      [this](auto&& /*api*/)
      {
        setAsking(false);
        followAsking();
        source_.reset();
        return sen::kernel::done();
      });
  }
  ~Reader() = default;

  [[nodiscard]] sen::kernel::TestComponent& getComponent() noexcept { return component_; }
  [[nodiscard]] bool hasJoined() const noexcept { return hasJoined_; }
  [[nodiscard]] bool isAsking() const noexcept { return isAsking_; }
  void setAsking(bool asking) noexcept { shallAsk_ = asking; }
  [[nodiscard]] std::set<std::string> getNames() const
  {
    const std::lock_guard lock(mutex_);
    return names_;
  }

private:
  void followAsking()
  {
    if (const bool shallAsk = shallAsk_; shallAsk != isAsking_)
    {
      if (shallAsk)
      {
        source_->addSubscriber(interest_, &objects_, true);
      }
      else
      {
        source_->removeSubscriber(interest_, &objects_, true);
      }
      isAsking_ = shallAsk;
    }
  }

private:
  sen::kernel::TestComponent component_;
  std::atomic<bool> hasJoined_ {false};
  std::atomic<bool> shallAsk_ {false};
  std::atomic<bool> isAsking_ {false};
  std::shared_ptr<sen::Interest> interest_;
  std::shared_ptr<sen::ObjectSource> source_;
  sen::ObjectList<test::MyClassInterface> objects_;
  mutable std::mutex mutex_;
  std::set<std::string> names_;
};

void addComponent(sen::kernel::KernelConfig& config, sen::kernel::Component& component, const char* name)
{
  sen::kernel::KernelConfig::ComponentToLoad toLoad;
  toLoad.component.instance = &component;
  toLoad.component.info.name = name;
  toLoad.config.group = 2;
  config.addToLoad(std::move(toLoad));
}

/// The bytes of a control message, as another program sends them.
template <typename T>
[[nodiscard]] std::vector<uint8_t> makeControlMessage(T&& payload)
{
  const sen::kernel::ControlMessage message(std::forward<T>(payload));
  std::vector<uint8_t> bytes;
  sen::ResizableBufferWriter writer(bytes);
  sen::OutputStream out(writer);
  out.writeUInt8(controlMessage);
  sen::SerializationTraits<sen::kernel::ControlMessage>::write(out, message);
  return bytes;
}

/// Whether the bytes are a control message of this kind.
template <typename T>
[[nodiscard]] bool isControlMessage(const std::vector<uint8_t>& bytes)
{
  if (bytes.empty() || bytes.front() != controlMessage)
  {
    return false;
  }

  sen::InputStream in(sen::makeConstSpan(bytes).subspan(1U));
  sen::kernel::ControlMessage message;
  sen::SerializationTraits<sen::kernel::ControlMessage>::read(in, message);
  return std::holds_alternative<T>(message);
}

/// The value of the only property, or its first two bytes.
[[nodiscard]] std::vector<uint8_t> makeState(bool isCut)
{
  const auto* property = test::MyClassInterface::meta()->searchPropertyByName("prop");
  std::vector<uint8_t> state;
  sen::ResizableBufferWriter writer(state);
  sen::OutputStream out(writer);
  out.writeUInt32(property->getId().get());
  out.writeUInt32(sizeof(int32_t));
  if (isCut)
  {
    out.writeUInt16(7U);
  }
  else
  {
    out.writeInt32(7);
  }
  return state;
}

/// Steps the kernel until the condition holds. Messages between kernels are handled on other threads.
template <typename Condition>
[[nodiscard]] bool stepUntil(sen::kernel::TestKernel& kernel, Condition&& condition)
{
  constexpr int maxSteps = 2000;
  for (int i = 0; i < maxSteps && !condition(); ++i)
  {
    kernel.step();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return condition();
}

/// Which of the two parts that bring the first values is cut.
enum class CutPart
{
  announcement,
  answer,
};

class FirstValues: public ::testing::TestWithParam<CutPart>
{
};

}  // namespace

INSTANTIATE_TEST_SUITE_P(Cut, FirstValues, ::testing::Values(CutPart::announcement, CutPart::answer));

/// @test
/// An object whose first values cannot be read is not shown, to none of the components that ask for it, not even long
/// after it arrived. An object that arrives with it is shown.
TEST_P(FirstValues, thatCannotBeReadLeaveTheObjectOut)
{
  sen::kernel::test::MemoryNetwork network;

  std::atomic<int> greetings {0};
  std::atomic<int> stateRequests {0};
  network.setFilter(
    [&](uint32_t from, const std::vector<uint8_t>& bytes)
    {
      if (from == readerProcess && isControlMessage<sen::kernel::RemoteParticipantReady>(bytes))
      {
        ++greetings;
      }
      if (from == readerProcess && isControlMessage<sen::kernel::ObjectsStateRequest>(bytes))
      {
        ++stateRequests;
      }
      return false;
    });

  Member owner;
  sen::kernel::test::MemoryNetwork::Connector ownerConnector(network, ownerProcess);
  sen::kernel::KernelConfig ownerConfig;
  addComponent(ownerConfig, ownerConnector, "network");
  addComponent(ownerConfig, owner.getComponent(), "owner");

  Reader first;
  Reader second;
  Reader late;
  sen::kernel::test::MemoryNetwork::Connector readerConnector(network, readerProcess);
  sen::kernel::KernelConfig readerConfig;
  addComponent(readerConfig, readerConnector, "network");
  addComponent(readerConfig, first.getComponent(), "first");
  addComponent(readerConfig, second.getComponent(), "second");
  addComponent(readerConfig, late.getComponent(), "late");

  std::optional<sen::kernel::TestKernel> ownerKernel;
  sen::kernel::TestKernel readerKernel(std::move(readerConfig));
  ASSERT_TRUE(stepUntil(readerKernel, [&]() { return first.hasJoined() && second.hasJoined() && late.hasJoined(); }));

  // the three components greet the owner, and its own greeting is answered once
  ownerKernel.emplace(std::move(ownerConfig));
  ASSERT_TRUE(stepUntil(readerKernel, [&]() { return greetings == 4; }));

  // one after the other, so that the order is always the same
  for (auto* reader: {&first, &second})
  {
    reader->setAsking(true);
    ASSERT_TRUE(stepUntil(readerKernel, [&]() { return reader->isAsking(); }));
  }

  // two objects in one message, so that the good one is shown after the other was tried
  const auto type = test::MyClassInterface::meta();
  const auto interestId = sen::Interest::make(query, sen::CustomTypeRegistry())->getId().get();
  const auto makeObject = [&](uint32_t id, const char* name)
  {
    sen::kernel::ObjectAdded object;
    object.className = type->getQualifiedName();
    object.typeHash = type->getHash().get();
    object.name = name;
    object.id = id;
    return object;
  };
  auto broken = makeObject(7U, "broken");
  const auto whole = makeObject(8U, "whole");
  if (GetParam() == CutPart::announcement)
  {
    broken.state = makeState(true);
  }
  network.broadcast("bus", makeControlMessage(sen::kernel::ObjectsPublished {0U, {{interestId, {broken, whole}}}}));
  ASSERT_TRUE(stepUntil(readerKernel, [&]() { return stateRequests == 1; }));

  sen::kernel::ObjectState brokenState;
  brokenState.id = broken.id;
  brokenState.state = makeState(GetParam() == CutPart::answer);
  sen::kernel::ObjectState wholeState;
  wholeState.id = whole.id;
  wholeState.state = makeState(false);
  network.broadcast(
    "bus", makeControlMessage(sen::kernel::ObjectsStateResponse {0U, {{interestId, {brokenState, wholeState}}}}));

  const std::set<std::string> onlyTheWhole {"whole"};
  EXPECT_TRUE(stepUntil(readerKernel, [&]() { return !first.getNames().empty() && !second.getNames().empty(); }));
  EXPECT_EQ(first.getNames(), onlyTheWhole);
  EXPECT_EQ(second.getNames(), onlyTheWhole);

  // what arrived for an object is kept for some seconds only
  network.expireTimers();
  late.setAsking(true);
  EXPECT_TRUE(stepUntil(readerKernel, [&]() { return !late.getNames().empty(); }));
  EXPECT_EQ(late.getNames(), onlyTheWhole);

  for (auto* reader: {&first, &second, &late})
  {
    reader->setAsking(false);
    EXPECT_TRUE(stepUntil(readerKernel, [&]() { return !reader->isAsking(); }));
  }
}
