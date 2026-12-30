// === remote_object_filter_test.cpp ===================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "bus/remote_participant.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_provider.h"

// generated code
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

using sen::kernel::impl::RemoteObjectFilter;

namespace
{

using Ids = std::vector<sen::ObjectId>;

/// Keeps the ids of the objects it hears of.
class Listener final: public sen::ObjectProviderListener
{
public:
  [[nodiscard]] const Ids& getAdded() const noexcept { return added_; }

protected:
  void onObjectsAdded(const sen::ObjectAdditionList& additions) override
  {
    for (const auto& addition: additions)
    {
      added_.push_back(getObjectId(addition));
    }
  }

  void onObjectsRemoved(const sen::ObjectRemovalList& /*removals*/) override {}

private:
  Ids added_;
};

[[nodiscard]] std::shared_ptr<sen::Interest> makeInterest(std::string_view query)
{
  sen::CustomTypeRegistry types;
  types.add(test::MyClassInterface::meta());
  return sen::Interest::make(query, types);
}

/// An object that another process announces for a query.
[[nodiscard]] sen::ObjectAdditionList announce(uint32_t objectId, const sen::Interest& interest)
{
  return {sen::RemoteObjectDiscovery {sen::ObjectId(objectId),
                                      "object",
                                      test::MyClassInterface::meta(),
                                      nullptr,
                                      interest.getId(),
                                      sen::ObjectOwnerId(1U)}};
}

}  // namespace

/// @test
/// Hands the objects that another process announces for a query to every listener of that query and to no other, until
/// the listener is removed.
/// @requirements(SEN-363)
TEST(RemoteObjectFilter, ObjectsReachTheListenersOfTheirQuery)
{
  std::recursive_mutex usageMutex;
  RemoteObjectFilter filter(nullptr, usageMutex);
  const auto first = makeInterest("SELECT * FROM net.test WHERE prop > 1");
  const auto firstAgain = makeInterest("SELECT * FROM net.test WHERE prop > 1");
  const auto second = makeInterest("SELECT * FROM net.test WHERE prop > 2");

  Listener firstListener;
  Listener firstAgainListener;
  Listener secondListener;
  filter.addSubscriber(first, &firstListener, true);
  filter.addSubscriber(second, &secondListener, true);
  filter.remoteObjectsAdded(first->getId(), announce(1U, *first));
  filter.addSubscriber(firstAgain, &firstAgainListener, true);
  filter.remoteObjectsAdded(second->getId(), announce(2U, *second));

  EXPECT_EQ(firstListener.getAdded(), Ids {sen::ObjectId(1U)});
  EXPECT_EQ(firstAgainListener.getAdded(), Ids {sen::ObjectId(1U)});
  EXPECT_EQ(secondListener.getAdded(), Ids {sen::ObjectId(2U)});

  filter.removeSubscriber(first, &firstListener, false);
  filter.remoteObjectsAdded(first->getId(), announce(3U, *first));
  EXPECT_EQ(firstListener.getAdded(), Ids {sen::ObjectId(1U)});
  EXPECT_EQ(firstAgainListener.getAdded(), (Ids {sen::ObjectId(1U), sen::ObjectId(3U)}));

  filter.removeSubscriber(firstAgain, &firstAgainListener, false);
  EXPECT_TRUE(filter.hasActiveListeners());
  filter.removeSubscriber(second, &secondListener, false);
  EXPECT_FALSE(filter.hasActiveListeners());
}

/// @test
/// Removes the listeners of two queries that have different texts and the same id.
/// @requirements(SEN-363)
TEST(RemoteObjectFilter, ListenersOfTwoQueriesWithTheSameIdAreRemoved)
{
  std::recursive_mutex usageMutex;
  RemoteObjectFilter filter(nullptr, usageMutex);

  // Two texts with the same hash. A compiler may take them for one if they are written out as literals.
  const auto makeQuery = [](const std::string& value)
  { return "SELECT * FROM session.bus WHERE prop1 = \"" + value + "\""; };
  const auto first = makeInterest(makeQuery("aspjwwk"));
  const auto second = makeInterest(makeQuery("rnrsgud"));
  ASSERT_NE(first->getQueryString(), second->getQueryString());
  ASSERT_EQ(first->getId(), second->getId());

  Listener firstListener;
  Listener secondListener;
  filter.addSubscriber(first, &firstListener, true);
  filter.addSubscriber(second, &secondListener, true);

  filter.removeSubscriber(first, &firstListener, false);
  EXPECT_TRUE(filter.hasActiveListeners());
  filter.removeSubscriber(second, &secondListener, false);
  EXPECT_FALSE(filter.hasActiveListeners());
}
