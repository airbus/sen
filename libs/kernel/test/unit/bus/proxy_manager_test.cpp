// === proxy_manager_test.cpp ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "bus/local_participant.h"
#include "bus/proxy_manager.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_provider.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "test_kernel/stl/my_class.stl.h"

// gtest
#include <gtest/gtest.h>

// std
#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

namespace
{

class MyClassImpl: public test::MyClassBase
{
public:
  SEN_NOCOPY_NOMOVE(MyClassImpl)

public:
  using MyClassBase::MyClassBase;
  ~MyClassImpl() override = default;
};

/// Stands for the owners on a bus.
class Owners final: public sen::ObjectProvider
{
public:
  using ObjectProvider::notifyObjectsAdded;
  using ObjectProvider::notifyObjectsRemoved;

protected:
  void notifyAddedOnExistingObjects(sen::ObjectProviderListener* /*listener*/) override {}
  void notifyRemovedOnExistingObjects(sen::ObjectProviderListener* /*listener*/) override {}
};

/// Keeps the ids of the objects shown and taken away.
class Shown final: public sen::ObjectProviderListener
{
public:
  [[nodiscard]] const std::vector<sen::ObjectId>& added() const noexcept { return added_; }
  [[nodiscard]] const std::vector<sen::ObjectId>& removed() const noexcept { return removed_; }

protected:
  void onObjectsAdded(const sen::ObjectAdditionList& additions) override
  {
    for (const auto& addition: additions)
    {
      added_.push_back(sen::getObjectId(addition));
    }
  }

  void onObjectsRemoved(const sen::ObjectRemovalList& removals) override
  {
    for (const auto& removal: removals)
    {
      removed_.push_back(removal.objectid);
    }
  }

private:
  std::vector<sen::ObjectId> added_;
  std::vector<sen::ObjectId> removed_;
};

/// Two owners, each with an object; both objects carry one id.
class TwoOwnersOneId: public ::testing::Test
{
protected:
  void SetUp() override
  {
    component_.onInit(
      [this](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        source_ = api.getSource("local.test");
        interest_ = sen::Interest::make("SELECT * FROM local.test", api.getTypes());
        return sen::kernel::done();
      });
    component_.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });
    kernel_ = std::make_unique<sen::kernel::TestKernel>(&component_);

    auto* participant = dynamic_cast<sen::kernel::impl::LocalParticipant*>(source_.get());
    ASSERT_NE(participant, nullptr);
    manager_ = std::make_unique<sen::kernel::impl::ProxyManager>(*participant, interest_, queue_, "");
    owners_.addListener(manager_.get(), false);
    manager_->addListener(&shown_, false);
  }

  void TearDown() override
  {
    if (manager_ != nullptr)
    {
      manager_->removeListener(&shown_, false);
      owners_.removeListener(manager_.get(), false);
    }
    manager_.reset();
    kernel_.reset();
    source_.reset();
  }

  void addBoth()
  {
    add(firstObject, firstOwner);
    add(secondObject, secondOwner);
  }

  void removeFirst() { remove(firstOwner); }
  void removeSecond() { remove(secondOwner); }

  [[nodiscard]] const Shown& shown() const noexcept { return shown_; }
  [[nodiscard]] sen::ObjectId id() const noexcept { return id_; }

private:
  static constexpr uint32_t firstOwner = 101U;
  static constexpr uint32_t secondOwner = 102U;

  void add(const std::shared_ptr<MyClassImpl>& object, uint32_t owner)
  {
    owners_.notifyObjectsAdded(
      {sen::ObjectInstanceDiscovery {object, id_, interest_->getId(), sen::ObjectOwnerId {owner}}});
    manager_->notifyChangesToLocalListeners();
  }

  void remove(uint32_t owner)
  {
    owners_.notifyObjectsRemoved({sen::ObjectRemoval {interest_->getId(), id_, sen::ObjectOwnerId {owner}}});
    manager_->notifyChangesToLocalListeners();
  }

  const std::shared_ptr<MyClassImpl> firstObject = std::make_shared<MyClassImpl>("first", sen::VarMap {});
  const std::shared_ptr<MyClassImpl> secondObject = std::make_shared<MyClassImpl>("second", sen::VarMap {});
  sen::ObjectId id_ = firstObject->getId();
  sen::kernel::TestComponent component_;
  std::shared_ptr<sen::ObjectSource> source_;
  std::shared_ptr<sen::Interest> interest_;
  std::unique_ptr<sen::kernel::TestKernel> kernel_;
  sen::impl::WorkQueue queue_ {1024U, false};
  Owners owners_;
  std::unique_ptr<sen::kernel::impl::ProxyManager> manager_;
  Shown shown_;
};

}  // namespace

/// @test
/// The second owner's removal leaves the first object; the first owner's removal takes it away.
/// @requirements(SEN-351)
TEST_F(TwoOwnersOneId, onlyItsOwnerRemovesAnObject)
{
  addBoth();
  ASSERT_EQ(shown().added(), std::vector<sen::ObjectId> {id()});

  removeSecond();
  EXPECT_TRUE(shown().removed().empty());

  removeFirst();
  EXPECT_EQ(shown().removed(), std::vector<sen::ObjectId> {id()});
}
