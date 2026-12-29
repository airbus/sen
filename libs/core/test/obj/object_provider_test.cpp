// === object_provider_test.cpp ========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/obj/detail/proxy_object.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_provider.h"

// google test
#include <gtest/gtest.h>

// std
#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <tuple>
#include <vector>

using sen::ObjectAdditionList;
using sen::ObjectId;
using sen::ObjectProvider;
using sen::ObjectProviderListener;
using sen::ObjectRemovalList;

namespace
{

/// The smallest concrete provider: the two notify hooks are pure virtual and nothing here needs them.
class TestProvider final: public ObjectProvider
{
public:
  using ObjectProvider::forEachListener;

protected:
  void notifyAddedOnExistingObjects(ObjectProviderListener* listener) override { std::ignore = listener; }
  void notifyRemovedOnExistingObjects(ObjectProviderListener* listener) override { std::ignore = listener; }
};

class TestListener final: public ObjectProviderListener
{
public:
  void onObjectsAdded(const ObjectAdditionList& additions) override { std::ignore = additions; }
  void onObjectsRemoved(const ObjectRemovalList& removals) override { std::ignore = removals; }

  [[nodiscard]] sen::kernel::impl::RemoteParticipant* isRemoteParticipant() noexcept override { return nullptr; }
  [[nodiscard]] sen::kernel::impl::LocalParticipant* isLocalParticipant() noexcept override { return nullptr; }
};

using Ids = std::vector<ObjectId>;

/// Knows which objects are present, and changes them before it tells its listeners.
class PresentObjectsProvider final: public ObjectProvider
{
public:
  void addObject(ObjectId id)
  {
    present_.push_back(id);
    notifyObjectsAdded({makeAddition(id)});
  }

  void removeObject(ObjectId id)
  {
    present_.erase(std::remove(present_.begin(), present_.end(), id), present_.end());
    notifyObjectsRemoved({sen::makeRemoval(makeAddition(id))});
  }

protected:
  void notifyAddedOnExistingObjects(ObjectProviderListener* listener) override
  {
    if (present_.empty())
    {
      return;
    }

    ObjectAdditionList additions;
    for (const auto id: present_)
    {
      additions.push_back(makeAddition(id));
    }
    callOnObjectsAdded(listener, additions);
  }

  void notifyRemovedOnExistingObjects(ObjectProviderListener* listener) override { std::ignore = listener; }

private:
  [[nodiscard]] static sen::ObjectAddition makeAddition(ObjectId id)
  {
    return sen::ObjectInstanceDiscovery {nullptr, id, sen::InterestId {1U}, sen::ObjectOwnerId {1U}};
  }

private:
  Ids present_;
};

/// Keeps what it hears, and does something more on each change.
class RecordingListener final: public ObjectProviderListener
{
public:
  void onObjectsAdded(const ObjectAdditionList& additions) override
  {
    for (const auto& addition: additions)
    {
      added.push_back(sen::getObjectId(addition));
    }
    onAdded(added);
  }

  void onObjectsRemoved(const ObjectRemovalList& removals) override
  {
    for (const auto& removal: removals)
    {
      removed.push_back(removal.objectid);
    }
    onRemoved();
  }

  Ids added;                                                    // NOLINT(misc-non-private-member-variables-in-classes)
  Ids removed;                                                  // NOLINT(misc-non-private-member-variables-in-classes)
  std::function<void(const Ids&)> onAdded = [](const Ids&) {};  // NOLINT(misc-non-private-member-variables-in-classes)
  std::function<void()> onRemoved = []() {};                    // NOLINT(misc-non-private-member-variables-in-classes)
};

/// Listeners are walked in the order of their addresses, so the walk has the last one still to come when the middle one
/// hears of a change, and has passed the first one.
using ThreeListeners = std::array<RecordingListener, 3U>;

constexpr ObjectId firstObject {1U};
constexpr ObjectId secondObject {2U};

}  // namespace

/// @test
/// Visits both registered listeners when forEachListener walks the registry.
TEST(ObjectProviderTest, ForEachListenerVisitsEveryRegisteredListener)
{
  TestProvider provider;
  TestListener first;
  TestListener second;

  provider.addListener(&first, false);
  provider.addListener(&second, false);

  std::vector<ObjectProviderListener*> visited;
  provider.forEachListener([&visited](ObjectProviderListener* listener) { visited.push_back(listener); });

  EXPECT_EQ(visited.size(), 2U);
  EXPECT_NE(std::find(visited.begin(), visited.end(), &first), visited.end());
  EXPECT_NE(std::find(visited.begin(), visited.end(), &second), visited.end());
}

/// @test
/// Invokes the forEachListener functor zero times when no listener is registered.
TEST(ObjectProviderTest, ForEachListenerVisitsNothingWithoutListeners)
{
  TestProvider provider;

  size_t calls = 0;
  provider.forEachListener(
    [&calls](ObjectProviderListener* listener)
    {
      std::ignore = listener;
      ++calls;
    });

  EXPECT_EQ(calls, 0U);
}

/// @test
/// Skips a listener removed from inside the walk callback, only the listener that did the
/// removing is visited. A walk over a copy of the registry would still call the removed one,
/// which is a use-after-free for a subclass that removed it in order to destroy it.
TEST(ObjectProviderTest, ForEachListenerDoesNotVisitAListenerRemovedDuringTheWalk)
{
  TestProvider provider;
  TestListener first;
  TestListener second;

  provider.addListener(&first, false);
  provider.addListener(&second, false);

  size_t calls = 0;
  ObjectProviderListener* reachedListener = nullptr;
  provider.forEachListener(
    [&](ObjectProviderListener* reached)
    {
      ++calls;
      reachedListener = reached;
      // Whichever came first, remove the other. Iteration order follows the pointers, so naming a
      // fixed one would make this test depend on the addresses the allocator happened to hand out.
      provider.removeListener(reached == &first ? &second : &first, false);
    });

  // One call, not two: the other listener was gone before the walk reached it.
  EXPECT_EQ(calls, 1U);
  ASSERT_NE(reachedListener, nullptr);
  EXPECT_TRUE(provider.hasListener(reachedListener));
}

/// @test
/// A listener that is added, with the present objects, while another one hears of a new object hears of that object
/// once, and of later ones as usual.
TEST(ObjectProviderTest, AListenerAddedDuringAnAdditionHearsOfItOnce)
{
  PresentObjectsProvider provider;
  ThreeListeners listeners;
  auto& first = listeners[0];
  auto& middle = listeners[1];
  auto& last = listeners[2];

  middle.onAdded = [&](const Ids& added)
  {
    if (added.size() == 1U)
    {
      provider.addListener(&first, true);
      provider.addListener(&last, true);
    }
  };
  provider.addListener(&middle, true);

  provider.addObject(firstObject);
  EXPECT_EQ(first.added, Ids {firstObject});
  EXPECT_EQ(middle.added, Ids {firstObject});
  EXPECT_EQ(last.added, Ids {firstObject});

  provider.addObject(secondObject);
  EXPECT_EQ(first.added, (Ids {firstObject, secondObject}));
  EXPECT_EQ(middle.added, (Ids {firstObject, secondObject}));
  EXPECT_EQ(last.added, (Ids {firstObject, secondObject}));
}

/// @test
/// A listener that is added, with the present objects, while another one hears that an object has gone hears of the
/// objects that are left, and nothing of the one that has gone.
TEST(ObjectProviderTest, AListenerAddedDuringARemovalHearsNothingOfIt)
{
  PresentObjectsProvider provider;
  ThreeListeners listeners;
  auto& first = listeners[0];
  auto& middle = listeners[1];
  auto& last = listeners[2];

  provider.addObject(firstObject);
  provider.addObject(secondObject);
  provider.addListener(&middle, true);
  middle.onRemoved = [&]()
  {
    provider.addListener(&first, true);
    provider.addListener(&last, true);
  };

  provider.removeObject(firstObject);
  EXPECT_EQ(middle.removed, Ids {firstObject});
  EXPECT_EQ(first.added, Ids {secondObject});
  EXPECT_TRUE(first.removed.empty());
  EXPECT_EQ(last.added, Ids {secondObject});
  EXPECT_TRUE(last.removed.empty());
}

/// @test
/// A change that a listener makes while it hears of another one reaches the listeners added before it, and those added
/// during it hear of both changes once.
TEST(ObjectProviderTest, AListenerAddedDuringAChangeWithinAChangeHearsOfBothOnce)
{
  PresentObjectsProvider provider;
  ThreeListeners listeners;
  auto& first = listeners[0];
  auto& middle = listeners[1];
  auto& last = listeners[2];

  middle.onAdded = [&](const Ids& added)
  {
    if (added.size() == 1U)
    {
      provider.addListener(&first, true);
      provider.addObject(secondObject);
    }
    else
    {
      provider.addListener(&last, true);
    }
  };
  provider.addListener(&middle, true);

  provider.addObject(firstObject);
  EXPECT_EQ(first.added, (Ids {firstObject, secondObject}));
  EXPECT_EQ(middle.added, (Ids {firstObject, secondObject}));
  EXPECT_EQ(last.added, (Ids {firstObject, secondObject}));
}
