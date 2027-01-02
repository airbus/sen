// === pending_object_test.cpp =========================================================================================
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
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace
{

constexpr uint32_t ownerProcess = 1U;
constexpr uint32_t readerProcess = 2U;

// The first byte of a message between kernels, as the bus numbers it (MessageCategory).
constexpr uint8_t controlMessage = 0U;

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

}  // namespace

/// @test
/// The removal of an object that waits for its class is taken in, and the next announcement of an object of
/// that class is handled.
TEST(PendingObject, aRemovalOfAnObjectThatWaitsForItsClassIsTakenIn)
{
  sen::kernel::test::MemoryNetwork network;

  std::atomic<bool> ready {false};
  std::atomic<int> classRequests {0};
  network.setFilter(
    [&](uint32_t from, const std::vector<uint8_t>& bytes)
    {
      if (from == readerProcess && isControlMessage<sen::kernel::RemoteParticipantReady>(bytes))
      {
        ready = true;
      }
      if (from == readerProcess && isControlMessage<sen::kernel::TypesInfoRequest>(bytes))
      {
        ++classRequests;
      }
      return false;
    });

  Member owner;
  sen::kernel::test::MemoryNetwork::Connector ownerConnector(network, ownerProcess);
  sen::kernel::KernelConfig ownerConfig;
  addComponent(ownerConfig, ownerConnector, "network");
  addComponent(ownerConfig, owner.getComponent(), "owner");

  Member reader;
  sen::kernel::test::MemoryNetwork::Connector readerConnector(network, readerProcess);
  sen::kernel::KernelConfig readerConfig;
  addComponent(readerConfig, readerConnector, "network");
  addComponent(readerConfig, reader.getComponent(), "reader");

  sen::kernel::TestKernel ownerKernel(std::move(ownerConfig));
  sen::kernel::TestKernel readerKernel(std::move(readerConfig));
  ASSERT_TRUE(stepUntil(readerKernel, [&]() { return ready.load(); }));

  // an object of a class that nobody here knows, so the reader asks for the class and keeps the object waiting
  constexpr uint32_t interestId = 3U;
  sen::kernel::ObjectAdded ghost;
  ghost.className = "elsewhere.Ghost";
  ghost.typeHash = 0x600D600DU;
  ghost.name = "ghost";
  ghost.id = 7U;

  network.broadcast("bus", makeControlMessage(sen::kernel::ObjectsPublished {0U, {{interestId, {ghost}}}}));
  ASSERT_TRUE(stepUntil(readerKernel, [&]() { return classRequests == 1; }));

  network.broadcast("bus", makeControlMessage(sen::kernel::ObjectsRemoved {{{interestId, {ghost.id}}}}));

  // Two messages can be taken in on two threads at once, and the removal shows nothing, so it is given time.
  std::this_thread::sleep_for(std::chrono::milliseconds(200));

  ghost.id = 8U;
  network.broadcast("bus", makeControlMessage(sen::kernel::ObjectsPublished {0U, {{interestId, {ghost}}}}));
  EXPECT_TRUE(stepUntil(readerKernel, [&]() { return classRequests == 2; }));
}
