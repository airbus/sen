// === owned_lifetime_test.cpp =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The end of what an owned object holds: a deferred answer given, failed or let go, a registration that outlives the
// binding's handle, the object's removal and release, and a completion that runs at its owner's stop.

// test support
#include "owned_fixture.h"
#include "publishing_support.h"

// the C library
#include "sen/c/sen.h"

// sen
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/kernel/component_api.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <tuple>

namespace sen::bindings::publishing
{
namespace
{

/// What a completion that runs at the stop did with the owned handle it was given.
struct AtTheStop
{
  sen_object owned = nullptr;
  sen_call call = nullptr;
  sen_component component = nullptr;
  const sen_impl_table* table = nullptr;
  int32_t outcome = SEN_CALL_UNKNOWN;
  sen_status staged = SEN_E_INTERNAL;
  sen_status released = SEN_E_INTERNAL;
  sen_status made = SEN_E_INTERNAL;
};

extern "C"
{

static void releaseAtTheStop(void* user,
                             sen_call call,
                             int32_t outcome,
                             const uint8_t* result,
                             size_t len,
                             const char* message)
{
  std::ignore = call;
  std::ignore = result;
  std::ignore = len;
  std::ignore = message;
  auto* atTheStop = static_cast<AtTheStop*>(user);
  atTheStop->outcome = outcome;
  uint8_t out[16] = {};
  size_t needed = 0U;
  atTheStop->staged = sen_owned_staged(atTheStop->owned, propertyId(drone(), "cruiseSpeed"), out, sizeof(out), &needed);
  atTheStop->released = sen_owned_release(atTheStop->owned);
  const auto bytes = droneConstructor("late");
  sen_object late = nullptr;
  atTheStop->made = sen_host_owned_take_new(
    hostOf(atTheStop->component), drone().getId().get(), "late", bytes.data(), bytes.size(), atTheStop->table, &late);
}

}  // extern "C"

/// @test
/// Verifies a deferred body keeps its answer and the binding gives or fails it later, on the owner's runner and once:
/// a typed C++ caller is answered then, bytes that are not the value fail the call as an ordinary body's do, and a
/// body's own failure answers at once.
TEST_F(Publishing, aDeferredAnswerReachesItsCallerWhenTheBindingGivesIt)
{
  ASSERT_NO_FATAL_FAILURE(start());
  shipBinding_.plotKeepsItsAnswer = true;
  sen_object owned = publishedShip();
  ASSERT_NE(owned, nullptr) << message_;

  ASSERT_TRUE(plotFromConsumer("north"));
  ASSERT_TRUE(plotFromConsumer("south"));
  ASSERT_TRUE(plotFromConsumer("east"));
  ASSERT_TRUE(eventually([this] { return shipBinding_.plotted.load() == 3; }))
    << shipBinding_.plotted.load() << " of the three plots reached the body";
  EXPECT_EQ(readCounts().held_answers, baseline_.held_answers + 3U);
  for (int drain = 0; drain < 5; ++drain)
  {
    std::ignore = callerQueue_.executeAll();
  }
  EXPECT_EQ(answers_.size(), 0U) << "nobody is answered before the binding gives";

  const auto kept = keptAnswers();
  ASSERT_EQ(kept.size(), 3U);
  const auto route = encode(std::string("route north"));
  EXPECT_EQ(sen_deferred_complete(owned, kept[0].second, route.data(), route.size()), SEN_E_WRONG_THREAD)
    << "on the owner's runner only";
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      EXPECT_EQ(sen_deferred_complete(owned, kept[0].second, route.data(), route.size()), SEN_OK) << sen_last_error();
      EXPECT_EQ(sen_deferred_complete(owned, kept[0].second, route.data(), route.size()), SEN_E_STATE) << "once";
      EXPECT_EQ(sen_deferred_fail(owned, kept[0].second, "late"), SEN_E_STATE) << "and not failed after";
      EXPECT_EQ(sen_deferred_fail(owned, kept[1].second, "no chart for the south"), SEN_OK) << sen_last_error();
      const auto aByteOver = encode(std::string("route east"), uint8_t {0U});
      EXPECT_EQ(sen_deferred_complete(owned, kept[2].second, aByteOver.data(), aByteOver.size()), SEN_E_TYPE_MISMATCH);
    }));
  ASSERT_TRUE(answered(3U)) << answers_.size() << " of the three plots answered";
  EXPECT_EQ(answers_.of("north"), "route north");
  EXPECT_EQ(answers_.of("south"), "failed: no chart for the south");
  EXPECT_EQ(answers_.of("east"), "failed: bytes are left over after the last value") << "as an ordinary body's value";
  EXPECT_EQ(readCounts().held_answers, baseline_.held_answers);

  shipBinding_.plotFailsAtOnce = true;
  ASSERT_TRUE(plotFromConsumer("west"));
  ASSERT_TRUE(answered(4U)) << "the plot that fails at once was never answered";
  EXPECT_EQ(answers_.of("west"), "failed: no chart in this test") << "a body's own failure answers at once";
  EXPECT_EQ(readCounts().held_answers, baseline_.held_answers);
  EXPECT_FALSE(shipBinding_.offRunner.load());
}

/// @test
/// Verifies an answer still held when its component stops fails as Sen's object-removed error, which a typed caller
/// that drains after the stop is told; nothing is held after the join, and the handle answers nothing more.
TEST_F(Publishing, anAnswerHeldWhenItsComponentStopsFailsItsCallerAsStopped)
{
  ASSERT_NO_FATAL_FAILURE(start());
  shipBinding_.plotKeepsItsAnswer = true;
  sen_object owned = publishedShip();
  ASSERT_NE(owned, nullptr) << message_;
  ASSERT_TRUE(plotFromConsumer("north"));
  ASSERT_TRUE(eventually([this] { return shipBinding_.plotted.load() == 1; })) << "the plot never reached the body";
  const auto kept = keptAnswers();
  ASSERT_EQ(kept.size(), 1U);
  ASSERT_EQ(readCounts().held_answers, baseline_.held_answers + 1U);

  stop();
  EXPECT_EQ(counts_.held_answers, baseline_.held_answers) << "the release let it go";
  ASSERT_TRUE(answered(1U)) << "the caller was never told";
  EXPECT_EQ(answers_.of("north"), "failed: object was removed");
  EXPECT_EQ(sen_deferred_complete(owned, kept[0].second, nullptr, 0U), SEN_E_DETACHED);
  EXPECT_EQ(shipBinding_.freed.load(), 1);
}

/// @test
/// Verifies an answer still held when its object leaves its source fails as Sen's object-removed error, and the
/// removed object's handle gives nothing after.
TEST_F(Publishing, anAnswerHeldWhenItsObjectIsRemovedFailsItsCallerAsRemoved)
{
  ASSERT_NO_FATAL_FAILURE(start());
  shipBinding_.plotKeepsItsAnswer = true;
  sen_object owned = publishedShip();
  ASSERT_NE(owned, nullptr) << message_;
  ASSERT_TRUE(plotFromConsumer("north"));
  ASSERT_TRUE(eventually([this] { return shipBinding_.plotted.load() == 1; })) << "the plot never reached the body";
  const auto kept = keptAnswers();
  ASSERT_EQ(kept.size(), 1U);

  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      ASSERT_EQ(sen_source_remove(owner_.source, &owned, 1U), SEN_OK) << sen_last_error();
      EXPECT_EQ(sen_deferred_complete(owned, kept[0].second, nullptr, 0U), SEN_E_DETACHED);
    }));
  EXPECT_EQ(readCounts().held_answers, baseline_.held_answers);
  ASSERT_TRUE(answered(1U)) << "the caller was never told";
  EXPECT_EQ(answers_.of("north"), "failed: object was removed");
  ASSERT_TRUE(onOwner([&](sen_component) { EXPECT_EQ(sen_owned_release(owned), SEN_OK) << sen_last_error(); }));
}

/// @test
/// Verifies a registration on an owned object outlives the binding's handle: the binding releases a published and an
/// unpublished object, and a held one is refused its plain release; the published one's registration still hears a
/// change, and after the stop the registrations and the held handle are released and nothing of the objects is left.
TEST_F(Publishing, aRegistrationOnAnOwnedObjectOutlivesTheBindingsHandle)
{
  ASSERT_NO_FATAL_FAILURE(start());
  const uint32_t speed = propertyId(drone(), "cruiseSpeed");
  sen_object published = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object unpublished = makeDrone("d-2");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object held = makeDrone("d-3");  // held by the binding to the stop, detached after it
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({published, held}), SEN_OK) << message_;

  // The published object's changes count in deliveries_, the two others' in otherDeliveries_.
  sen_registration onPublished = nullptr;
  sen_registration onUnpublished = nullptr;
  sen_registration onHeld = nullptr;
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      EXPECT_EQ(sen_object_on_changed(published, speed, &countDelivery, &deliveries_, nullptr, &onPublished), SEN_OK)
        << sen_last_error();
      EXPECT_EQ(sen_object_on_changed(unpublished, speed, &countDelivery, &otherDeliveries_, nullptr, &onUnpublished),
                SEN_OK)
        << sen_last_error();
      EXPECT_EQ(sen_object_on_changed(held, speed, &countDelivery, &otherDeliveries_, nullptr, &onHeld), SEN_OK)
        << sen_last_error();
      EXPECT_EQ(sen_object_release(held), SEN_E_STATE) << "the registration's reference is not the binding's";
      EXPECT_EQ(sen_owned_release(unpublished), SEN_OK) << sen_last_error();
      EXPECT_EQ(sen_owned_release(published), SEN_OK) << sen_last_error();
    }));
  EXPECT_EQ(binding_.freed.load(), 1) << "the unpublished object's binding side ended with its handle";

  // A request changes the published object after the binding let go of it; the registration still hears it.
  ASSERT_TRUE(eventually([this] { return consumer_.seesDrone("d-1"); })) << "the consumer never saw the drone";
  ASSERT_TRUE(onConsumer(
    [](sen::kernel::RunApi& api, CppConsumer& consumer)
    {
      auto* object = consumer.droneNamed("d-1");
      ASSERT_NE(object, nullptr);
      object->asObject().invokeUntyped(
        &drone().searchPropertyByName("cruiseSpeed")->getSetterMethod(),
        {sen::Var {300.0}},
        sen::MethodCallback<sen::Var>(api.getWorkQueue(), [](const auto&, const auto&) {}));
    }));
  EXPECT_TRUE(eventually([this] { return deliveries_.load() > 0; })) << "the registration did not outlive the handle";

  stop();
  EXPECT_EQ(counts_.owned_objects, 0U);
  EXPECT_EQ(counts_.registrations, 0U);
  EXPECT_EQ(counts_.held_users, 0U);
  EXPECT_EQ(binding_.freed.load(), 3);
  EXPECT_EQ(sen_registration_release(onPublished), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_registration_release(onUnpublished), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_registration_release(onHeld), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_owned_release(held), SEN_OK) << sen_last_error();
  EXPECT_EQ(readCounts().detached_handles, baseline_.detached_handles) << "nothing of the three objects is left";
}

/// @test
/// Verifies what the binding left published is removed at the stop, its binding side ended on the runner, and its
/// handle left detached until the binding releases it.
TEST_F(Publishing, whatTheBindingLeftPublishedIsRemovedAtTheStopAndItsHandleIsDetached)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object owned = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({owned}), SEN_OK) << message_;

  stop();
  EXPECT_EQ(binding_.unregistered.load(), 1) << "the release removed the object";
  EXPECT_EQ(binding_.freed.load(), 1) << "and ended its binding side";
  EXPECT_EQ(counts_.owned_objects, 0U);
  EXPECT_EQ(counts_.held_users, 0U);
  EXPECT_EQ(counts_.detached_handles, baseline_.detached_handles + 1U) << "the handle the binding still holds";
  EXPECT_FALSE(binding_.offRunner.load()) << "unregistered and user_free ran on the runner";

  EXPECT_EQ(sen_owned_release(owned), SEN_OK) << sen_last_error();
  EXPECT_EQ(readCounts().detached_handles, baseline_.detached_handles);
}

/// @test
/// Verifies an object never published goes with its release, and a published one's removal ends its binding side and
/// leaves a handle that answers DETACHED to everything but its release.
TEST_F(Publishing, removingEndsTheBindingSideAndReleasingFreesWhatWasNeverPublished)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object kept = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object dropped = makeDrone("d-2");
  ASSERT_EQ(status_, SEN_OK) << message_;

  ASSERT_TRUE(onOwner([&](sen_component) { EXPECT_EQ(sen_owned_release(dropped), SEN_OK) << sen_last_error(); }));
  EXPECT_EQ(binding_.freed.load(), 1) << "an object never published goes with its handle";

  ASSERT_EQ(publish({kept}), SEN_OK) << message_;
  ASSERT_TRUE(onOwner([&](sen_component)
                      { EXPECT_EQ(sen_source_release(owner_.source), SEN_E_STATE) << "a source still publishing"; }));
  sen_host host = nullptr;
  EXPECT_EQ(sen_owned_host(kept, &host), SEN_OK) << sen_last_error();
  ASSERT_TRUE(onOwner([&](sen_component)
                      { EXPECT_EQ(sen_source_remove(owner_.source, &kept, 1U), SEN_OK) << sen_last_error(); }));
  EXPECT_EQ(binding_.unregistered.load(), 1);
  EXPECT_EQ(binding_.freed.load(), 2);
  EXPECT_EQ(sen_owned_host(kept, &host), SEN_E_DETACHED);
  EXPECT_EQ(stageOnOwner(kept, propertyId(drone(), "cruiseSpeed"), encode(1.0)), SEN_E_DETACHED);
  EXPECT_EQ(publish({kept}), SEN_E_DETACHED) << "a removed object is not published again";
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      const auto args = encode(std::string("x "), false);
      sen_call call = nullptr;
      uint8_t out[16] = {};
      size_t needed = 0U;
      EXPECT_EQ(sen_source_remove(owner_.source, &kept, 1U), SEN_E_DETACHED);
      EXPECT_EQ(
        sen_object_call(
          kept, methodId(drone(), "describe"), args.data(), args.size(), nullptr, nullptr, nullptr, nullptr, &call),
        SEN_E_DETACHED);
      EXPECT_EQ(sen_object_get(kept, propertyId(drone(), "cruiseSpeed"), out, sizeof(out), &needed), SEN_E_DETACHED);
    }));
  ASSERT_TRUE(onOwner([&](sen_component) { EXPECT_EQ(sen_owned_release(kept), SEN_OK) << sen_last_error(); }));

  stop();
  EXPECT_EQ(counts_.owned_objects, 0U);
  EXPECT_EQ(counts_.held_users, 0U);
  EXPECT_EQ(counts_.detached_handles, baseline_.detached_handles);
}

/// @test
/// Verifies a completion that runs inside the stop's release finds its owned object as it was and releases it as
/// ever, while nothing new can be built once the release has begun.
TEST_F(Publishing, aCompletionAtTheStopFindsItsOwnedObjectsAsTheyWereAndStartsNothing)
{
  ASSERT_NO_FATAL_FAILURE(start());
  AtTheStop atTheStop;
  atTheStop.owned = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  atTheStop.component = component_;
  atTheStop.table = &droneTable_.table;

  // A call to a C++ ship that never answers is pending when the owner stops, so its completion runs inside the
  // release, which completes pending calls before it touches anything else.
  std::shared_ptr<CppShip> cppShip;
  ASSERT_TRUE(onConsumer(
    [&](sen::kernel::RunApi& api, CppConsumer&)
    {
      cppShip = std::make_shared<CppShip>("c-ship", keptPromises_);
      EXPECT_TRUE(api.getSource(bus)->add(cppShip));
    }));
  sen_subscription ships = nullptr;
  ASSERT_TRUE(onOwner(
    [&](sen_component component)
    {
      EXPECT_EQ(sen_host_subscription_take_new(hostOf(component),
                                               owner_.source,
                                               (std::string("SELECT hosting.Ship FROM ") + bus).c_str(),
                                               "hosting.Ship",
                                               nullptr,
                                               0U,
                                               &ships),
                SEN_OK)
        << sen_last_error();
    }));
  sen_object target = nullptr;
  ASSERT_TRUE(eventually(
    [&]
    {
      std::ignore = onOwner([&](sen_component)
                            { std::ignore = sen_subscription_object_borrow(ships, cppShip->getId().get(), &target); });
      return target != nullptr;
    }))
    << "the owner never saw the C++ ship";

  // Not an ASSERT: the completion writes into atTheStop, so the stop must come before the body leaves.
  EXPECT_TRUE(onOwner(
    [&](sen_component)
    {
      const auto args = encode(std::string("home"));
      EXPECT_EQ(sen_object_call(target,
                                methodId(ship(), "plot"),
                                args.data(),
                                args.size(),
                                nullptr,
                                &releaseAtTheStop,
                                &atTheStop,
                                nullptr,
                                &atTheStop.call),
                SEN_OK)
        << sen_last_error();
    }));

  stop();
  EXPECT_EQ(atTheStop.outcome, SEN_CALL_CALLER_STOPPED);
  EXPECT_EQ(atTheStop.staged, SEN_OK) << "the owned object is still what it was";
  EXPECT_EQ(atTheStop.released, SEN_OK) << "and its release is an ordinary one";
  EXPECT_EQ(atTheStop.made, SEN_E_STATE) << "nothing new starts once the release has begun";
  EXPECT_EQ(binding_.freed.load(), 1);
  EXPECT_EQ(sen_call_release(atTheStop.call), SEN_OK) << sen_last_error();
  EXPECT_EQ(readCounts().detached_handles, baseline_.detached_handles) << "nothing of the object or the call is left";
}

}  // namespace
}  // namespace sen::bindings::publishing
