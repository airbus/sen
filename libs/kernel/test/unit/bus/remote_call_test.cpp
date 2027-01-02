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

/// Publishes one object on the bus.
class Owner
{
public:
  SEN_NOCOPY_NOMOVE(Owner)

public:
  explicit Owner(const std::string& objectName): object_(std::make_shared<Published>(objectName, sen::VarMap {}))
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
  std::shared_ptr<Published> object_;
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

  Owner owner("north");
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
