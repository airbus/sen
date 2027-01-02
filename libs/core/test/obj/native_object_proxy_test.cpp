// === native_object_proxy_test.cpp ====================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/detail/property_flags.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/native_object.h"

// generated code
#include "stl/example_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace
{

using sen::ConnectionGuard;
using sen::EventCallback;
using sen::PropertyCallback;
using sen::TimeStamp;
using sen::VarList;

struct TestOwner final: example_class::ExampleClassBase
{
  explicit TestOwner(std::string name): ExampleClassBase(std::move(name)) {}
  using ExampleClassBase::commit;
  using ExampleClassBase::invokeAllPropertyCallbacks;
  using ExampleClassBase::senImplEventEmitted;
};

struct TestProxy final: example_class::ExampleClassLocalProxy
{
  using ExampleClassLocalProxy::ExampleClassLocalProxy;
  using ExampleClassLocalProxy::invokeAllPropertyCallbacks;
  using ExampleClassLocalProxy::senImplRemoveTypedConnection;
};

struct ProxyTestFixture
{
  std::shared_ptr<TestOwner> owner;  // NOLINT(misc-non-private-member-variables-in-classes)
  std::shared_ptr<TestProxy> proxy;  // NOLINT(misc-non-private-member-variables-in-classes)

  ProxyTestFixture()
  {
    owner = std::make_shared<TestOwner>("TestOwner");
    sen::impl::getWorkQueue(owner.get())->enable();
    proxy = std::make_shared<TestProxy>(owner.get(), "localProxy");
  }

  [[nodiscard]] sen::impl::WorkQueue* getQueue() const { return sen::impl::getWorkQueue(owner.get()); }
};

/// Has one more value, whose setter does nothing for the proxies beyond taking the writer lock.
struct LockingOwner final: example_class::ExampleClassBase
{
  using ExampleClassBase::commit;
  using ExampleClassBase::ExampleClassBase;

  [[nodiscard]] std::uint32_t getValue() const { return buffer[flags.currentIndex()]; }  // NOLINT

  void setNextValue(std::uint32_t value)
  {
    auto writeLock = createWriterLock();
    flags.setValue(buffer, value);
  }

  void senImplCommitImpl(TimeStamp time) override
  {
    flags.advanceCurrent();
    ExampleClassBase::senImplCommitImpl(time);
  }

  sen::impl::PropBuffer<std::uint32_t> buffer {};  // NOLINT(misc-non-private-member-variables-in-classes)
  sen::impl::PropertyFlags flags;                  // NOLINT(misc-non-private-member-variables-in-classes)
};

struct LockingOwnerProxy final: example_class::ExampleClassLocalProxy
{
  explicit LockingOwnerProxy(LockingOwner* lockingOwner)
    : ExampleClassLocalProxy(lockingOwner, "localProxy"), owner(lockingOwner)
  {
  }

  void drainInputsImpl(TimeStamp lastCommitTime) override
  {
    ExampleClassLocalProxy::drainInputsImpl(lastCommitTime);
    value = owner->getValue();
  }

  LockingOwner* owner;      // NOLINT(misc-non-private-member-variables-in-classes)
  std::uint32_t value = 0;  // NOLINT(misc-non-private-member-variables-in-classes)
};

}  // namespace

/// @test
/// Reports itself as local, mirrors the owner's id and name, and casts to a proxy object but not to
/// a remote object.
/// @requirements(SEN-351, SEN-583)
TEST(NativeObjectProxy, IdentityAndPolymorphicCasts)
{
  const ProxyTestFixture fixture;

  EXPECT_FALSE(fixture.proxy->isRemote());
  EXPECT_EQ(fixture.proxy->getId(), fixture.owner->getId());
  EXPECT_EQ(fixture.proxy->getName(), fixture.owner->getName());
  EXPECT_EQ(fixture.proxy->getLocalName(), "localProxy.TestOwner");
  EXPECT_EQ(fixture.proxy->getClass()->getName(), "ExampleClass");

  EXPECT_EQ(fixture.proxy->asProxyObject(), fixture.proxy.get());
  EXPECT_EQ(std::as_const(*fixture.proxy).asProxyObject(), fixture.proxy.get());

  EXPECT_EQ(fixture.proxy->asRemoteObject(), nullptr);
  EXPECT_EQ(std::as_const(*fixture.proxy).asRemoteObject(), nullptr);
}

/// @test
/// Queues a property set made on the proxy onto the owner's work queue, the owner sees the new
/// value only after the queue runs and a commit.
/// @requirements(SEN-351, SEN-573)
TEST(NativeObjectProxy, SendWorkToOwnerQueue)
{
  const ProxyTestFixture fixture;

  fixture.proxy->setNextProp1("updated_via_proxy");

  EXPECT_NE(fixture.owner->getProp1(), "updated_via_proxy");

  while (fixture.getQueue()->executeAll())
  {
  }

  fixture.owner->commit(TimeStamp {100});
  EXPECT_EQ(fixture.owner->getProp1(), "updated_via_proxy");
}

/// @test
/// Pulls committed owner state into the proxy on drainInputs, firing the proxy's property-changed
/// callback and adopting the owner's commit time.
/// @requirements(SEN-351, SEN-573, SEN-574)
TEST(NativeObjectProxy, DrainInputsSynchronizesStateAndFiresEvents)
{
  const ProxyTestFixture fixture;
  bool propertyTriggered = false;
  PropertyCallback callback(fixture.getQueue(), [&](const auto&) { propertyTriggered = true; });
  auto guard = fixture.proxy->onProp1Changed(std::move(callback));

  fixture.owner->setNextProp1("new_synced_value");
  fixture.owner->commit(TimeStamp {200});

  EXPECT_NE(fixture.proxy->getProp1(), "new_synced_value");

  fixture.proxy->drainInputs();

  EXPECT_EQ(fixture.proxy->getProp1(), "new_synced_value");

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_TRUE(propertyTriggered);
  EXPECT_EQ(fixture.proxy->getLastCommitTime().sinceEpoch().getNanoseconds(), 200);
}

/// @test
/// Fires no property-changed callback from drainInputs when a new commit leaves the property
/// values unchanged.
/// @requirements(SEN-573)
TEST(NativeObjectProxy, DrainInputsDoesNotFireWhenUnchanged)
{
  const ProxyTestFixture fixture;

  fixture.owner->setNextProp1("stable_value");
  fixture.owner->commit(TimeStamp {100});
  fixture.proxy->drainInputs();

  while (fixture.getQueue()->executeAll())
  {
  }

  bool propertyTriggered = false;
  PropertyCallback callback(fixture.getQueue(), [&](const auto&) { propertyTriggered = true; });
  auto guard = fixture.proxy->onProp1Changed(std::move(callback));

  fixture.owner->commit(TimeStamp {200});
  fixture.proxy->drainInputs();

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_FALSE(propertyTriggered);
}

/// @test
/// Reads every value the owner sets under its writer lock, the ones set after the first drain included.
/// @requirements(SEN-351, SEN-573)
TEST(NativeObjectProxy, DrainInputsSeesValuesSetUnderTheWriterLock)
{
  const auto owner = std::make_shared<LockingOwner>("TestOwner");
  LockingOwnerProxy proxy(owner.get());
  proxy.drainInputs();

  owner->setNextValue(1U);
  owner->commit(TimeStamp {100});
  proxy.drainInputs();
  EXPECT_EQ(proxy.value, 1U);

  owner->setNextValue(2U);
  owner->commit(TimeStamp {200});
  proxy.drainInputs();
  EXPECT_EQ(proxy.value, 2U);
}

/// @test
/// Shows a change of any of the classes an object is made of, alone or together with others, also after more commits
/// than the owner keeps account of.
/// @requirements(SEN-573, SEN-574)
TEST(NativeObjectProxy, DrainInputsFollowsEveryClassOfTheOwner)
{
  struct Owner final: example_class::ExampleGrandchildBase<>
  {
    explicit Owner(std::string name): ExampleGrandchildBase<>(std::move(name)) {}
    using ExampleGrandchildBase<>::commit;
  };

  const auto owner = std::make_shared<Owner>("owner");
  sen::impl::getWorkQueue(owner.get())->enable();
  const auto proxy = std::make_shared<example_class::ExampleGrandchildLocalProxy>(owner.get(), "local");

  int64_t time = 0;
  int32_t value = 0;
  const auto commitChangeOf = [&](unsigned classes)
  {
    ++value;
    if ((classes & 1U) != 0U)
    {
      owner->setNextProp1(std::to_string(value));
    }
    if ((classes & 2U) != 0U)
    {
      owner->setNextChildProp(value);
    }
    if ((classes & 4U) != 0U)
    {
      owner->setNextGrandchildProp(value);
    }
    owner->commit(TimeStamp {++time});
  };
  const auto expectSame = [&](const std::string& when)
  {
    proxy->drainInputs();
    EXPECT_EQ(proxy->getProp1(), owner->getProp1()) << when;
    EXPECT_EQ(proxy->getChildProp(), owner->getChildProp()) << when;
    EXPECT_EQ(proxy->getGrandchildProp(), owner->getGrandchildProp()) << when;
  };

  expectSame("before any commit");

  // every set of classes, on its own
  for (unsigned classes = 0U; classes < 8U; ++classes)
  {
    commitChangeOf(classes);
    expectSame("after a change of " + std::to_string(classes));
  }

  // one commit changes one class, and the commits after it another one
  for (unsigned commits = 1U; commits < 12U; ++commits)
  {
    for (const auto& [first, others]: {std::pair {1U, 4U}, std::pair {2U, 1U}, std::pair {4U, 2U}})
    {
      commitChangeOf(first);
      for (unsigned i = 1U; i < commits; ++i)
      {
        commitChangeOf(others);
      }
      expectSame("after " + std::to_string(commits) + " commits, first " + std::to_string(first));
    }
  }

  // a reader that comes late starts with every value
  const auto late = std::make_shared<example_class::ExampleGrandchildLocalProxy>(owner.get(), "late");
  late->drainInputs();
  EXPECT_EQ(late->getProp1(), owner->getProp1());
  EXPECT_EQ(late->getChildProp(), owner->getChildProp());
  EXPECT_EQ(late->getGrandchildProp(), owner->getGrandchildProp());
}

/// @test
/// The first drain of a proxy reads the values that the owner got at its creation, whatever changed since.
/// @requirements(SEN-573)
TEST(NativeObjectProxy, FirstDrainReadsTheValuesOfTheOwnersCreation)
{
  struct Owner final: example_class::ExampleGrandchildBase<>
  {
    Owner(std::string name, const sen::VarMap& args): ExampleGrandchildBase<>(std::move(name), args) {}
    using ExampleGrandchildBase<>::commit;
  };

  for (int32_t commits = 0; commits < 6; ++commits)
  {
    const auto owner = std::make_shared<Owner>(
      "owner", sen::VarMap {{"prop1", std::string("first")}, {"childProp", 7}, {"grandchildProp", 8}});
    sen::impl::getWorkQueue(owner.get())->enable();

    for (int32_t i = 1; i <= commits; ++i)
    {
      owner->setNextGrandchildProp(100 + i);
      owner->commit(TimeStamp {i});
    }

    const auto proxy = std::make_shared<example_class::ExampleGrandchildLocalProxy>(owner.get(), "local");
    proxy->drainInputs();
    EXPECT_EQ(proxy->getProp1(), "first") << commits;
    EXPECT_EQ(proxy->getChildProp(), 7) << commits;
    EXPECT_EQ(proxy->getGrandchildProp(), commits == 0 ? 8 : 100 + commits) << commits;
  }
}

/// @test
/// Delivers an owner property change to an untyped per-property subscription on the proxy once
/// drainInputs runs.
/// @requirements(SEN-573, SEN-574)
TEST(NativeObjectProxy, UntypedPropertySubscriptionFiresOnDrain)
{
  const ProxyTestFixture fixture;
  const auto* metaClass = example_class::ExampleClassInterface::meta().type();
  const auto* propertyInfo = metaClass->searchPropertyByName("prop1");

  bool untypedTriggered = false;
  EventCallback<VarList> callback(fixture.getQueue(), [&](const auto&, const auto&) { untypedTriggered = true; });
  auto guard = fixture.proxy->onPropertyChangedUntyped(propertyInfo, std::move(callback));

  fixture.owner->setNextProp1("untyped_trigger_val");
  fixture.owner->commit(TimeStamp {300});

  fixture.proxy->drainInputs();

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_TRUE(untypedTriggered);
}

/// @test
/// A callback by name that waits in the queue still runs when its proxy's last holder lets go meanwhile, and finds the
/// proxy there. The proxy goes with it.
/// @requirements(SEN-573, SEN-574)
TEST(NativeObjectProxy, WaitingUntypedCallbackHoldsItsProxy)
{
  ProxyTestFixture fixture;
  const std::weak_ptr<TestProxy> observer = fixture.proxy;
  const auto* property = example_class::ExampleClassInterface::meta().type()->searchPropertyByName("prop1");

  int calls = 0;
  int callsWithoutTheProxy = 0;
  fixture.proxy
    ->onPropertyChangedUntyped(property,
                               EventCallback<VarList>(fixture.getQueue(),
                                                      [&](const auto&, const auto&)
                                                      {
                                                        ++calls;
                                                        callsWithoutTheProxy += observer.expired() ? 1 : 0;
                                                      }))
    .keep();
  fixture.owner->setNextProp1("last value");
  fixture.owner->commit(TimeStamp {300});
  fixture.proxy->drainInputs();
  fixture.proxy.reset();

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_EQ(calls, 1);
  EXPECT_EQ(callsWithoutTheProxy, 0);
  EXPECT_TRUE(observer.expired());
}

/// @test
/// Invokes the subscribers of whichever object the call was made on, proxy or owner.
/// @requirements(SEN-573)
TEST(NativeObjectProxy, InvokeAllPropertyCallbacks)
{
  const ProxyTestFixture fixture;

  bool proxyTriggered = false;
  PropertyCallback proxyCallback(fixture.getQueue(), [&](const auto&) { proxyTriggered = true; });
  auto proxyGuard = fixture.proxy->onProp1Changed(std::move(proxyCallback));

  bool ownerTriggered = false;
  PropertyCallback ownerCallback(fixture.getQueue(), [&](const auto&) { ownerTriggered = true; });
  auto ownerGuard = fixture.owner->onProp1Changed(std::move(ownerCallback));

  fixture.proxy->invokeAllPropertyCallbacks();

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_TRUE(proxyTriggered);
  EXPECT_FALSE(ownerTriggered);

  proxyTriggered = false;
  fixture.owner->invokeAllPropertyCallbacks();

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_TRUE(ownerTriggered);
  EXPECT_FALSE(proxyTriggered);
}

/// @test
/// Routes an untyped method invocation to the owner and delivers an owner-emitted event to an
/// untyped event subscription made on the proxy.
/// @requirements(SEN-351, SEN-573, SEN-574)
TEST(NativeObjectProxy, InvokeAndEventDelegationRoutesToOwner)
{
  const ProxyTestFixture fixture;
  const auto* metaClass = example_class::ExampleClassInterface::meta().type();
  const auto* targetMethod = metaClass->searchMethodByName("setNextProp1");
  const auto* targetEvent = metaClass->searchEventByName("prop1Changed");

  bool methodCompleted = false;
  sen::MethodCallback<sen::Var> methodCallback(fixture.getQueue(),
                                               [&](const auto&, const auto&) { methodCompleted = true; });
  fixture.proxy->invokeUntyped(targetMethod, {sen::Var(std::string("delegated_val"))}, std::move(methodCallback));

  while (fixture.getQueue()->executeAll())
  {
  }

  fixture.owner->commit(TimeStamp {400});

  EXPECT_EQ(fixture.owner->getProp1(), "delegated_val");
  EXPECT_TRUE(methodCompleted);

  bool eventTriggered = false;
  EventCallback<VarList> eventCallback(fixture.getQueue(), [&](const auto&, const auto&) { eventTriggered = true; });
  auto eventGuard = fixture.proxy->onEventUntyped(targetEvent, std::move(eventCallback));

  fixture.owner->senImplEventEmitted(targetEvent->getId(), [] { return VarList {}; }, sen::EventInfo {TimeStamp {400}});

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_TRUE(eventTriggered);
}

/// @test
/// Accepts a default-constructed, invalid callback in onPropertyChangedUntyped as a no-op and
/// keeps answering untyped property reads.
/// @requirements(SEN-574, SEN-1048)
TEST(NativeObjectProxy, IgnoresInvalidatedCallbacks)
{
  const ProxyTestFixture fixture;
  const auto* metaClass = example_class::ExampleClassInterface::meta().type();
  const auto* propertyInfo = metaClass->searchPropertyByName("prop1");

  EventCallback<VarList> emptyCallback;
  auto guard = fixture.proxy->onPropertyChangedUntyped(propertyInfo, std::move(emptyCallback));

  EXPECT_EQ(fixture.proxy->getPropertyUntyped(propertyInfo).get<std::string>(), "");
}

/// @test
/// Stops delivering property changes to an untyped subscription once its connection guard is
/// destroyed.
/// @requirements(SEN-573, SEN-574)
TEST(NativeObjectProxy, RemovesUntypedConnections)
{
  const ProxyTestFixture fixture;
  const auto* metaClass = example_class::ExampleClassInterface::meta().type();
  const auto* propertyInfo = metaClass->searchPropertyByName("prop1");

  bool untypedTriggered = false;
  {
    EventCallback<VarList> callback(fixture.getQueue(), [&](const auto&, const auto&) { untypedTriggered = true; });
    auto guard = fixture.proxy->onPropertyChangedUntyped(propertyInfo, std::move(callback));
  }

  fixture.owner->setNextProp1("disconnect_val");
  fixture.owner->commit(TimeStamp {500});

  fixture.proxy->drainInputs();

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_FALSE(untypedTriggered);
}

/// @test
/// Removing the first of two untyped connections to a property leaves the second one working.
/// @requirements(SEN-573, SEN-574)
TEST(NativeObjectProxy, RemovesOneOfTwoUntypedConnections)
{
  const ProxyTestFixture fixture;
  const auto* metaClass = example_class::ExampleClassInterface::meta().type();
  const auto* propertyInfo = metaClass->searchPropertyByName("prop1");

  bool firstTriggered = false;
  bool secondTriggered = false;
  EventCallback<VarList> second(fixture.getQueue(), [&](const auto&, const auto&) { secondTriggered = true; });
  std::optional<ConnectionGuard> secondGuard;
  {
    EventCallback<VarList> first(fixture.getQueue(), [&](const auto&, const auto&) { firstTriggered = true; });
    auto firstGuard = fixture.proxy->onPropertyChangedUntyped(propertyInfo, std::move(first));
    secondGuard.emplace(fixture.proxy->onPropertyChangedUntyped(propertyInfo, std::move(second)));
  }

  fixture.owner->setNextProp1("second_only_val");
  fixture.owner->commit(TimeStamp {550});

  fixture.proxy->drainInputs();

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_FALSE(firstTriggered);
  EXPECT_TRUE(secondTriggered);
}

/// @test
/// Removing a connection id the proxy does not know is harmless, an owner subscription made
/// afterwards still fires.
/// @requirements(SEN-351, SEN-573)
TEST(NativeObjectProxy, RemoveTypedConnectionFallback)
{
  const ProxyTestFixture fixture;

  fixture.proxy->senImplRemoveTypedConnection(sen::ConnId {9999U});

  bool ownerTriggered = false;
  PropertyCallback callback(fixture.getQueue(), [&](const auto&) { ownerTriggered = true; });
  auto guard = fixture.owner->onProp1Changed(std::move(callback));

  fixture.owner->setNextProp1("trigger_test");
  fixture.owner->commit(TimeStamp {600});

  fixture.owner->asObject().invokeAllPropertyCallbacks();

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_TRUE(ownerTriggered);
}

/// @test
/// Removing a property-change connection while a work item is still queued must not crash
/// and must not deliver the callback on drain.
TEST(NativeObjectProxy, RemoveDuringEmitNoCrashAndCallbackInvalidated)
{
  const ProxyTestFixture fixture;
  const auto* metaClass = example_class::ExampleClassInterface::meta().type();
  const auto* propertyInfo = metaClass->searchPropertyByName("prop1");

  bool callbackTriggered = false;
  {
    auto guard = fixture.proxy->onPropertyChangedUntyped(
      propertyInfo,
      EventCallback<VarList>(fixture.getQueue(), [&](const auto&, const auto&) { callbackTriggered = true; }));

    // Positive control. Without it the assertion below also passes for a connection that
    // was never wired up, or a property lookup that returned the wrong member.
    fixture.owner->setNextProp1("control_emit");
    fixture.owner->commit(TimeStamp {100});
    fixture.proxy->drainInputs();
    while (fixture.getQueue()->executeAll())
    {
    }
    ASSERT_TRUE(callbackTriggered);
    callbackTriggered = false;

    fixture.owner->setNextProp1("first_emit");
    fixture.owner->commit(TimeStamp {200});
    fixture.proxy->drainInputs();
  }  // guard destructs -> remove runs while the work item is still queued

  while (fixture.getQueue()->executeAll())
  {
  }

  EXPECT_FALSE(callbackTriggered);
}
