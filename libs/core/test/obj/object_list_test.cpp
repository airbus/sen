// === object_list_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/timestamp.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_list.h"
#include "sen/core/obj/object_provider.h"

// generated code
#include "stl/example_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

class DummyObjectProvider final: public sen::ObjectProvider
{
public:
  using ObjectProvider::notifyObjectsAdded;
  using ObjectProvider::notifyObjectsRemoved;

protected:
  void notifyAddedOnExistingObjects(sen::ObjectProviderListener* /*listener*/) override {}
  void notifyRemovedOnExistingObjects(sen::ObjectProviderListener* /*listener*/) override {}
};

struct DummyOwner final: example_class::ExampleClassBase
{
  explicit DummyOwner(std::string name): ExampleClassBase(std::move(name)) {}
};

class WrongTypeObject final: public sen::Object
{
public:
  explicit WrongTypeObject(const sen::ObjectId id): id_(id) {}
  [[nodiscard]] const std::string& getName() const noexcept override { return name_; }
  [[nodiscard]] sen::ObjectId getId() const noexcept override { return id_; }
  [[nodiscard]] sen::ConstTypeHandle<sen::ClassType> getClass() const noexcept override
  {
    return example_class::ExampleClassInterface::meta();
  }
  [[nodiscard]] const std::string& getLocalName() const noexcept override { return name_; }
  [[nodiscard]] sen::TimeStamp getLastCommitTime() const noexcept override { return sen::TimeStamp {0}; }
  [[nodiscard]] sen::Var getPropertyUntyped(const sen::Property* /*prop*/) const override { return {}; }
  void invokeUntyped(const sen::Method* /*method*/,
                     const sen::VarList& /*args*/,
                     sen::MethodCallback<sen::Var>&& /*onDone*/) override
  {
  }
  [[nodiscard]] sen::ConnectionGuard onPropertyChangedUntyped(const sen::Property* /*prop*/,
                                                              sen::EventCallback<sen::VarList>&& /*callback*/) override
  {
    return {};
  }
  [[nodiscard]] sen::ConnectionGuard onEventUntyped(const sen::Event* /*ev*/,
                                                    sen::EventCallback<sen::VarList>&& /*callback*/) override
  {
    return {};
  }
  void invokeAllPropertyCallbacks() override {}

protected:
  void senImplRemoveTypedConnection(sen::ConnId /*id*/) override {}
  void senImplRemoveUntypedConnection(sen::ConnId /*id*/, sen::MemberHash /*memberHash*/) override {}
  void senImplEventEmitted(sen::MemberHash /*id*/,
                           std::function<sen::VarList()>&& /*argsGetter*/,
                           const sen::EventInfo& /*info*/) override
  {
  }
  void senImplWriteAllPropertiesToStream(sen::OutputStream& /*out*/) const override {}
  void senImplWriteStaticPropertiesToStream(sen::OutputStream& /*out*/) const override {}
  void senImplWriteDynamicPropertiesToStream(sen::OutputStream& /*out*/) const override {}

private:
  sen::ObjectId id_;
  std::string name_ = "WrongTypeObject";
};

constexpr sen::InterestId firstQuery {1};
constexpr sen::InterestId secondQuery {2};

sen::ObjectAddition makeAddition(const std::shared_ptr<sen::Object>& obj, sen::InterestId query = firstQuery)
{
  sen::ObjectInstanceDiscovery disc;
  disc.instance = obj;
  disc.id = obj->getId();
  disc.interestId = query;
  disc.ownerId = sen::ObjectOwnerId {1};
  return disc;
}

sen::ObjectRemoval makeRemoval(const std::shared_ptr<sen::Object>& obj, sen::InterestId query = firstQuery)
{
  return {query, obj->getId(), sen::ObjectOwnerId {1}};
}

/// What a list told: the name of each object, with a plus when it was added and a minus when it was removed.
using DeliveryLog = std::vector<std::string>;

void record(sen::ObjectList<DummyOwner>& list, DeliveryLog& log)
{
  const auto noteWith = [&log](const std::string& sign)
  {
    return [&log, sign](const auto& iterators)
    {
      for (const auto* object: iterators)
      {
        log.push_back(sign + object->getName());
      }
    };
  };
  std::ignore = list.onAdded(noteWith("+"));
  std::ignore = list.onRemoved(noteWith("-"));
}

std::vector<std::string> namesOf(const sen::ObjectList<DummyOwner>& list)
{
  std::vector<std::string> names;
  for (const auto* object: list.getObjects())
  {
    names.push_back(object->getName());
  }
  return names;
}

}  // namespace

/// @test
/// Tracks an added object and invokes the onAdded callback with non-empty typed and untyped
/// iterator ranges.
/// @requirements(SEN-362)
TEST(ObjectList, TracksAndInvokesOnAdded)
{
  DummyObjectProvider provider;
  sen::ObjectList<DummyOwner> list(provider, 10U);

  bool addedTriggered = false;
  std::ignore = list.onAdded(
    [&](const auto& iterators)
    {
      addedTriggered = true;
      EXPECT_NE(iterators.begin(), iterators.end());
      EXPECT_NE(iterators.untypedBegin, iterators.untypedEnd);
    });

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsAdded({makeAddition(obj1)});

  EXPECT_TRUE(addedTriggered);
  EXPECT_EQ(list.getObjects().size(), 1U);
  EXPECT_EQ(list.getUntypedObjects().size(), 1U);
}

/// @test
/// Tracks an added object and invokes the onAdded callback when instantiated for the generic
/// Object type.
/// @requirements(SEN-362)
TEST(ObjectList, TracksAndInvokesOnAdded_GenericObject)
{
  DummyObjectProvider provider;
  sen::ObjectList<sen::Object> list(provider, 10U);

  bool addedTriggered = false;
  std::ignore = list.onAdded(
    [&](const auto& iterators)
    {
      addedTriggered = true;
      EXPECT_NE(iterators.begin(), iterators.end());
      EXPECT_NE(iterators.untypedBegin, iterators.untypedEnd);
    });

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsAdded({makeAddition(obj1)});

  EXPECT_TRUE(addedTriggered);
  EXPECT_EQ(list.getObjects().size(), 1U);
  EXPECT_EQ(list.getUntypedObjects().size(), 1U);
}

/// @test
/// Invokes a newly installed onAdded callback immediately for objects the list already tracks.
/// @requirements(SEN-362)
TEST(ObjectList, InstallsCallbackAndTriggersForExisting)
{
  DummyObjectProvider provider;
  sen::ObjectList<DummyOwner> list(provider, 10U);

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsAdded({makeAddition(obj1)});

  bool triggered = false;
  std::ignore = list.onAdded(
    [&](const auto& iterators)
    {
      triggered = true;
      EXPECT_NE(iterators.begin(), iterators.end());
    });

  EXPECT_TRUE(triggered);
}

/// @test
/// Invokes a newly installed onAdded callback immediately for existing objects when instantiated
/// for the generic Object type.
/// @requirements(SEN-362)
TEST(ObjectList, InstallsCallbackAndTriggersForExisting_GenericObject)
{
  DummyObjectProvider provider;
  sen::ObjectList<sen::Object> list(provider, 10U);

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsAdded({makeAddition(obj1)});

  bool triggered = false;
  std::ignore = list.onAdded(
    [&](const auto& iterators)
    {
      triggered = true;
      EXPECT_NE(iterators.begin(), iterators.end());
    });

  EXPECT_TRUE(triggered);
}

/// @test
/// Invokes the onRemoved callback for a removed object and drops it from the typed and untyped
/// object sets.
/// @requirements(SEN-362)
TEST(ObjectList, TracksAndInvokesOnRemoved)
{
  DummyObjectProvider provider;
  sen::ObjectList<DummyOwner> list(provider, 10U);

  bool removedTriggered = false;
  std::ignore = list.onRemoved(
    [&](const auto& iterators)
    {
      removedTriggered = true;
      EXPECT_NE(iterators.begin(), iterators.end());
    });

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsAdded({makeAddition(obj1)});

  EXPECT_EQ(list.getObjects().size(), 1U);

  provider.notifyObjectsRemoved({makeRemoval(obj1)});

  EXPECT_TRUE(removedTriggered);
  EXPECT_TRUE(list.getObjects().empty());
  EXPECT_TRUE(list.getUntypedObjects().empty());
}

/// @test
/// An object that comes back before its removal is told is listed once all along, and nobody is told that it left or
/// came until its second removal.
/// @requirements(SEN-362)
TEST(ObjectList, KeepsAnObjectAddedAgainBeforeItsRemoval)
{
  DummyObjectProvider provider;
  sen::ObjectList<DummyOwner> list(provider, 10U);

  int additions = 0;
  int removals = 0;
  std::ignore = list.onAdded([&](const auto& /*iterators*/) { ++additions; });
  std::ignore = list.onRemoved([&](const auto& /*iterators*/) { ++removals; });

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsAdded({makeAddition(obj1)});
  provider.notifyObjectsAdded({makeAddition(obj1)});
  provider.notifyObjectsRemoved({makeRemoval(obj1)});

  EXPECT_EQ(additions, 1);
  EXPECT_EQ(removals, 0);
  EXPECT_EQ(list.getObjects().size(), 1U);
  EXPECT_EQ(list.getUntypedObjects().size(), 1U);

  provider.notifyObjectsRemoved({makeRemoval(obj1)});

  EXPECT_EQ(removals, 1);
  EXPECT_TRUE(list.getObjects().empty());
  EXPECT_TRUE(list.getUntypedObjects().empty());
}

/// @test
/// A list of two queries that show the same object holds it once. It is told as added by the first query and as removed
/// by the last one, whichever of them lets it go first.
/// @requirements(SEN-362)
TEST(ObjectList, HoldsAnObjectOfTwoQueriesOnce)
{
  for (const bool firstLeavesFirst: {true, false})
  {
    SCOPED_TRACE(firstLeavesFirst);
    DummyObjectProvider first;
    DummyObjectProvider second;
    sen::ObjectList<DummyOwner> list(first, 10U);
    second.addListener(&list, true);
    DeliveryLog told;
    record(list, told);

    const auto obj1 = std::make_shared<DummyOwner>("Obj1");
    first.notifyObjectsAdded({makeAddition(obj1, firstQuery)});
    second.notifyObjectsAdded({makeAddition(obj1, secondQuery)});
    EXPECT_EQ(told, (DeliveryLog {"+Obj1"}));
    EXPECT_EQ(namesOf(list), (std::vector<std::string> {"Obj1"}));
    EXPECT_EQ(list.getUntypedObjects().size(), 1U);

    (firstLeavesFirst ? first : second)
      .notifyObjectsRemoved({makeRemoval(obj1, firstLeavesFirst ? firstQuery : secondQuery)});
    EXPECT_EQ(told, (DeliveryLog {"+Obj1"}));
    EXPECT_EQ(namesOf(list), (std::vector<std::string> {"Obj1"}));

    (firstLeavesFirst ? second : first)
      .notifyObjectsRemoved({makeRemoval(obj1, firstLeavesFirst ? secondQuery : firstQuery)});
    EXPECT_EQ(told, (DeliveryLog {"+Obj1", "-Obj1"}));
    EXPECT_TRUE(list.getObjects().empty());
    EXPECT_TRUE(list.getUntypedObjects().empty());

    // nothing is left of it, so it is new when it comes back
    first.notifyObjectsAdded({makeAddition(obj1, firstQuery)});
    first.notifyObjectsRemoved({makeRemoval(obj1, firstQuery)});
    EXPECT_EQ(told, (DeliveryLog {"+Obj1", "-Obj1", "+Obj1", "-Obj1"}));
    EXPECT_TRUE(list.getObjects().empty());
  }
}

/// @test
/// A query that shows objects of another one and new ones tells of the new ones alone. The others keep their place in
/// the list, also when that query lets go of all of its objects.
/// @requirements(SEN-362)
TEST(ObjectList, TellsOfTheNewObjectsOfASecondQueryAlone)
{
  DummyObjectProvider first;
  DummyObjectProvider second;
  sen::ObjectList<DummyOwner> list(first, 10U);
  second.addListener(&list, true);
  DeliveryLog told;
  record(list, told);

  const auto alpha = std::make_shared<DummyOwner>("alpha");
  const auto bravo = std::make_shared<DummyOwner>("bravo");
  const auto charlie = std::make_shared<DummyOwner>("charlie");
  first.notifyObjectsAdded({makeAddition(bravo, firstQuery)});
  second.notifyObjectsAdded(
    {makeAddition(alpha, secondQuery), makeAddition(bravo, secondQuery), makeAddition(charlie, secondQuery)});
  EXPECT_EQ(told, (DeliveryLog {"+bravo", "+alpha", "+charlie"}));
  EXPECT_EQ(namesOf(list), (std::vector<std::string> {"bravo", "alpha", "charlie"}));

  second.notifyObjectsRemoved(
    {makeRemoval(alpha, secondQuery), makeRemoval(bravo, secondQuery), makeRemoval(charlie, secondQuery)});
  EXPECT_EQ(told, (DeliveryLog {"+bravo", "+alpha", "+charlie", "-alpha", "-charlie"}));
  EXPECT_EQ(namesOf(list), (std::vector<std::string> {"bravo"}));
}

/// @test
/// An instance that takes the place of another one with the same id is told once, as is the end of the one it replaces,
/// also when two queries show both of them in turn. The list ends with the new instance.
/// @requirements(SEN-362)
TEST(ObjectList, TakesTheNewInstanceOfAnObjectOfTwoQueries)
{
  DummyObjectProvider first;
  DummyObjectProvider second;
  sen::ObjectList<sen::Object> list(first, 10U);
  second.addListener(&list, true);

  std::vector<sen::Object*> added;
  std::vector<sen::Object*> removed;
  std::ignore =
    list.onAdded([&](const auto& iterators) { added.insert(added.end(), iterators.begin(), iterators.end()); });
  std::ignore =
    list.onRemoved([&](const auto& iterators) { removed.insert(removed.end(), iterators.begin(), iterators.end()); });

  const auto before = std::make_shared<WrongTypeObject>(sen::ObjectId {1U});
  const auto after = std::make_shared<WrongTypeObject>(sen::ObjectId {1U});
  first.notifyObjectsAdded({makeAddition(before, firstQuery)});
  second.notifyObjectsAdded({makeAddition(before, secondQuery)});

  first.notifyObjectsAdded({makeAddition(after, firstQuery)});
  first.notifyObjectsRemoved({makeRemoval(before, firstQuery)});
  EXPECT_EQ(added, (std::vector<sen::Object*> {before.get(), after.get()}));
  EXPECT_TRUE(removed.empty());

  second.notifyObjectsAdded({makeAddition(after, secondQuery)});
  second.notifyObjectsRemoved({makeRemoval(before, secondQuery)});
  EXPECT_EQ(added, (std::vector<sen::Object*> {before.get(), after.get()}));
  EXPECT_EQ(removed, (std::vector<sen::Object*> {before.get()}));
  ASSERT_EQ(list.getObjects().size(), 1U);
  EXPECT_EQ(list.getObjects().front(), after.get());

  first.notifyObjectsRemoved({makeRemoval(after, firstQuery)});
  EXPECT_EQ(list.getObjects().size(), 1U);
  second.notifyObjectsRemoved({makeRemoval(after, secondQuery)});
  EXPECT_EQ(removed, (std::vector<sen::Object*> {before.get(), after.get()}));
  EXPECT_TRUE(list.getObjects().empty());
}

/// @test
/// A list that is moved takes along which of its objects a second query shows as well.
/// @requirements(SEN-362)
TEST(ObjectList, TakesTheObjectsOfTwoQueriesAlongInAMove)
{
  DummyObjectProvider first;
  DummyObjectProvider second;
  sen::ObjectList<DummyOwner> list(first, 10U);
  second.addListener(&list, true);
  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  first.notifyObjectsAdded({makeAddition(obj1, firstQuery)});
  second.notifyObjectsAdded({makeAddition(obj1, secondQuery)});

  sen::ObjectList<DummyOwner> moved(std::move(list));
  first.replaceListener(&list, &moved);
  second.replaceListener(&list, &moved);
  DeliveryLog told;
  record(moved, told);
  EXPECT_EQ(told, (DeliveryLog {"+Obj1"}));

  first.notifyObjectsRemoved({makeRemoval(obj1, firstQuery)});
  EXPECT_EQ(namesOf(moved), (std::vector<std::string> {"Obj1"}));
  second.notifyObjectsRemoved({makeRemoval(obj1, secondQuery)});
  EXPECT_EQ(told, (DeliveryLog {"+Obj1", "-Obj1"}));
  EXPECT_TRUE(moved.getObjects().empty());
}

/// @test
/// Objects with the same id are removed in the order they were added.
/// @requirements(SEN-362)
TEST(ObjectList, RemovesTheOldestOfTheObjectsWithOneId)
{
  DummyObjectProvider provider;
  sen::ObjectList<sen::Object> list(provider, 10U);

  std::vector<sen::Object*> removed;
  std::ignore =
    list.onRemoved([&](const auto& iterators) { removed.insert(removed.end(), iterators.begin(), iterators.end()); });

  const auto obj1 = std::make_shared<WrongTypeObject>(sen::ObjectId {1U});
  const auto obj2 = std::make_shared<WrongTypeObject>(sen::ObjectId {1U});
  const auto obj3 = std::make_shared<WrongTypeObject>(sen::ObjectId {1U});
  provider.notifyObjectsAdded({makeAddition(obj1), makeAddition(obj2), makeAddition(obj3)});

  provider.notifyObjectsRemoved({makeRemoval(obj1)});
  EXPECT_EQ(removed, (std::vector<sen::Object*> {obj1.get()}));

  provider.notifyObjectsRemoved({makeRemoval(obj1)});
  EXPECT_EQ(removed, (std::vector<sen::Object*> {obj1.get(), obj2.get()}));

  provider.notifyObjectsRemoved({makeRemoval(obj1)});
  EXPECT_EQ(removed, (std::vector<sen::Object*> {obj1.get(), obj2.get(), obj3.get()}));
  EXPECT_TRUE(list.getObjects().empty());
}

/// @test
/// Invokes the onRemoved callback and drops the removed object when instantiated for the generic
/// Object type.
/// @requirements(SEN-362)
TEST(ObjectList, TracksAndInvokesOnRemoved_GenericObject)
{
  DummyObjectProvider provider;
  sen::ObjectList<sen::Object> list(provider, 10U);

  bool removedTriggered = false;
  std::ignore = list.onRemoved(
    [&](const auto& iterators)
    {
      removedTriggered = true;
      EXPECT_NE(iterators.begin(), iterators.end());
    });

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsAdded({makeAddition(obj1)});

  EXPECT_EQ(list.getObjects().size(), 1U);

  provider.notifyObjectsRemoved({makeRemoval(obj1)});

  EXPECT_TRUE(removedTriggered);
  EXPECT_TRUE(list.getObjects().empty());
  EXPECT_TRUE(list.getUntypedObjects().empty());
}

/// @test
/// Drops a removed object from the list even when no onRemoved callback is registered.
/// @requirements(SEN-362)
TEST(ObjectList, RemovesWithoutCallbackRegistered)
{
  DummyObjectProvider provider;
  const sen::ObjectList<DummyOwner> list(provider, 10U);

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsAdded({makeAddition(obj1)});

  EXPECT_EQ(list.getObjects().size(), 1U);

  provider.notifyObjectsRemoved({makeRemoval(obj1)});

  EXPECT_TRUE(list.getObjects().empty());
}

/// @test
/// Drops a removed object without a registered onRemoved callback when instantiated for the
/// generic Object type.
/// @requirements(SEN-362)
TEST(ObjectList, RemovesWithoutCallbackRegistered_GenericObject)
{
  DummyObjectProvider provider;
  const sen::ObjectList<sen::Object> list(provider, 10U);

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsAdded({makeAddition(obj1)});

  EXPECT_EQ(list.getObjects().size(), 1U);

  provider.notifyObjectsRemoved({makeRemoval(obj1)});

  EXPECT_TRUE(list.getObjects().empty());
}

/// @test
/// Ignores a removal for an object it never tracked, the onRemoved callback stays silent.
/// @requirements(SEN-362)
TEST(ObjectList, IgnoresUnknownRemovals)
{
  DummyObjectProvider provider;
  sen::ObjectList<DummyOwner> list(provider, 10U);

  bool removedTriggered = false;
  std::ignore = list.onRemoved([&](const auto&) { removedTriggered = true; });

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsRemoved({makeRemoval(obj1)});

  EXPECT_FALSE(removedTriggered);
  EXPECT_TRUE(list.getObjects().empty());
}

/// @test
/// Ignores a removal for an untracked object when instantiated for the generic Object type.
/// @requirements(SEN-362)
TEST(ObjectList, IgnoresUnknownRemovals_GenericObject)
{
  DummyObjectProvider provider;
  sen::ObjectList<sen::Object> list(provider, 10U);

  bool removedTriggered = false;
  std::ignore = list.onRemoved([&](const auto&) { removedTriggered = true; });

  const auto obj1 = std::make_shared<DummyOwner>("Obj1");
  provider.notifyObjectsRemoved({makeRemoval(obj1)});

  EXPECT_FALSE(removedTriggered);
  EXPECT_TRUE(list.getObjects().empty());
}

/// @test
/// Keeps the onAdded callback silent for an empty addition batch and for a discovery whose
/// instance pointer is null.
/// @requirements(SEN-362)
TEST(ObjectList, IgnoresEmptyOrNullAdditions)
{
  DummyObjectProvider provider;
  sen::ObjectList<DummyOwner> list(provider, 10U);

  bool addedTriggered = false;
  std::ignore = list.onAdded([&](const auto&) { addedTriggered = true; });

  provider.notifyObjectsAdded({});
  EXPECT_FALSE(addedTriggered);

  sen::ObjectInstanceDiscovery emptyDisc;
  emptyDisc.instance = nullptr;
  provider.notifyObjectsAdded({emptyDisc});
  EXPECT_FALSE(addedTriggered);
}

/// @test
/// Keeps the onAdded callback silent for empty and null additions when instantiated for the
/// generic Object type.
/// @requirements(SEN-362)
TEST(ObjectList, IgnoresEmptyOrNullAdditions_GenericObject)
{
  DummyObjectProvider provider;
  sen::ObjectList<sen::Object> list(provider, 10U);

  bool addedTriggered = false;
  std::ignore = list.onAdded([&](const auto&) { addedTriggered = true; });

  provider.notifyObjectsAdded({});
  EXPECT_FALSE(addedTriggered);

  sen::ObjectInstanceDiscovery emptyDisc;
  emptyDisc.instance = nullptr;
  provider.notifyObjectsAdded({emptyDisc});
  EXPECT_FALSE(addedTriggered);
}

/// @test
/// Accepts an object of an unrelated concrete type when instantiated for the generic Object type,
/// no downcast is attempted.
/// @requirements(SEN-362)
TEST(ObjectList, HandlesGenericObjectBypassingCast)
{
  DummyObjectProvider provider;
  const sen::ObjectList<sen::Object> list(provider, 10U);

  const auto obj1 = std::make_shared<WrongTypeObject>(sen::ObjectId {100U});
  provider.notifyObjectsAdded({makeAddition(obj1)});

  EXPECT_EQ(list.getObjects().size(), 1U);
}

/// @test
/// Throws when an added object cannot be cast to the list's typed element type.
/// @requirements(SEN-362)
TEST(ObjectList, ThrowsOnInvalidDynamicCast)
{
  DummyObjectProvider provider;
  sen::ObjectList<DummyOwner> list(provider, 10U);

  const auto obj1 = std::make_shared<WrongTypeObject>(sen::ObjectId {99U});

  EXPECT_ANY_THROW({ provider.notifyObjectsAdded({makeAddition(obj1)}); });
}
