// === owned_hooks_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// What an owned object's hooks may do while Sen adds, updates, removes or refuses it, and how Sen's refusal of an add
// reaches the binding.

// test support
#include "owned_fixture.h"
#include "publishing_support.h"

// the C library
#include "sen/c/sen.h"

// google test
#include <gtest/gtest.h>

// std
#include <array>
#include <atomic>
#include <map>
#include <string>
#include <vector>

namespace sen::bindings::publishing
{
namespace
{

/// @test
/// Verifies nothing that stages, calls, requests, registers, subscribes, builds or publishes starts from inside an
/// accepts hook, and the value the hook decides is staged.
TEST_F(Publishing, nothingStartsFromInsideAnAcceptsHook)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object owned = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object other = makeDrone("d-2");
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({owned}), SEN_OK) << message_;
  const uint32_t speed = propertyId(drone(), "cruiseSpeed");
  const uint32_t describe = methodId(drone(), "describe");

  // The hook tries once each thing that stages, calls, subscribes or publishes; staging the property it is
  // deciding would also re-enter Sen's setter and the hook itself.
  std::vector<sen_status> inside;
  bool tried = false;
  const HooksCleared cleared(*this);
  binding_.whenAccepting = [&](sen_object self)
  {
    if (tried)
    {
      return;
    }
    tried = true;
    const auto value = encode(100.0);
    const auto args = encode(std::string("x "), false);
    const auto ctor = droneConstructor("late");
    sen_call call = nullptr;
    sen_registration registration = nullptr;
    sen_subscription subscription = nullptr;
    sen_object late = nullptr;
    inside.push_back(sen_owned_stage(self, speed, value.data(), value.size()));
    inside.push_back(
      sen_object_call(self, describe, args.data(), args.size(), nullptr, nullptr, nullptr, nullptr, &call));
    inside.push_back(
      sen_object_request(self, speed, value.data(), value.size(), nullptr, nullptr, nullptr, nullptr, &call));
    inside.push_back(sen_object_on_changed(self, speed, &countDelivery, &deliveries_, nullptr, &registration));
    inside.push_back(sen_host_subscription_take_new(hostOf(component_),
                                                    owner_.source,
                                                    (std::string("SELECT airfield.Drone FROM ") + bus).c_str(),
                                                    "airfield.Drone",
                                                    nullptr,
                                                    0U,
                                                    &subscription));
    inside.push_back(sen_host_owned_take_new(
      hostOf(component_), drone().getId().get(), "late", ctor.data(), ctor.size(), &droneTable_.table, &late));
    inside.push_back(sen_source_add(owner_.source, &other, 1U));
  };
  EXPECT_EQ(stageOnOwner(owned, speed, encode(250.0)), SEN_OK) << message_;
  EXPECT_EQ(inside, std::vector<sen_status>(7U, SEN_E_STATE));
  EXPECT_EQ(stagedSpeed(owned), 250.0);
}

/// @test
/// Verifies an object is not released from inside its own accepts hook, which would free it under Sen's setter.
TEST_F(Publishing, anObjectIsNotReleasedFromInsideAnAcceptsHook)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object owned = makeDrone("d-1");  // not published, so its release would free it under Sen's setter
  ASSERT_EQ(status_, SEN_OK) << message_;
  const uint32_t speed = propertyId(drone(), "cruiseSpeed");

  sen_status inside = SEN_E_INTERNAL;
  bool tried = false;
  const HooksCleared cleared(*this);
  binding_.whenAccepting = [&](sen_object self)
  {
    if (!tried)
    {
      tried = true;
      inside = sen_owned_release(self);
    }
  };
  EXPECT_EQ(stageOnOwner(owned, speed, encode(250.0)), SEN_OK) << message_;
  EXPECT_EQ(inside, SEN_E_STATE);
  EXPECT_EQ(binding_.freed.load(), 0) << "the object is still the binding's";
  EXPECT_EQ(stagedSpeed(owned), 250.0);
}

/// @test
/// Verifies a registered hook cannot remove an object of the batch Sen is still adding, itself or the one after it.
TEST_F(Publishing, aRegisteredHookCannotRemoveAnObjectSenIsStillAdding)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object first = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object second = makeDrone("d-2");
  ASSERT_EQ(status_, SEN_OK) << message_;

  // Sen registers a batch in order: inside the first's registered(), both objects are in Sen's add.
  std::vector<sen_status> answers;
  const HooksCleared cleared(*this);
  binding_.whenRegistered = [&](sen_object self)
  {
    if (self == first && answers.empty())
    {
      answers.push_back(sen_source_remove(owner_.source, &first, 1U));
      answers.push_back(sen_source_remove(owner_.source, &second, 1U));
    }
  };
  ASSERT_EQ(publish({first, second}), SEN_OK) << message_;
  EXPECT_EQ(answers, (std::vector<sen_status> {SEN_E_STATE, SEN_E_STATE}));
  EXPECT_EQ(binding_.registered.load(), 2);
  EXPECT_EQ(binding_.unregistered.load(), 0) << "Sen was asked to remove neither";
}

/// @test
/// Verifies an object cannot leave its source from its own update, pre_drain or pre_commit hook, where Sen's loop
/// stands on it, while its update may remove another object.
TEST_F(Publishing, anObjectCannotLeaveItsSourceFromItsOwnUpdatePreDrainOrPreCommit)
{
  ASSERT_NO_FATAL_FAILURE(start());
  Table table = tableFor(drone(), binding_, true);
  const auto ctor = droneConstructor("visible");
  sen_object first = makeOwned(drone(), "d-1", ctor, table.table);
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object second = makeOwned(drone(), "d-2", ctor, table.table);
  ASSERT_EQ(status_, SEN_OK) << message_;

  // The first object's hooks try once each: itself, which Sen's loop stands on, and from update the second, which
  // it does not. Each hook says when it has tried, since the order they first run in depends on the add's cycle.
  std::vector<sen_status> fromPreDrain;
  std::vector<sen_status> fromPreCommit;
  std::vector<sen_status> fromUpdate;
  std::atomic<int> tried {0};
  const HooksCleared cleared(*this);
  binding_.whenPreDrained = [&](sen_object self)
  {
    if (self == first && fromPreDrain.empty())
    {
      fromPreDrain.push_back(sen_source_remove(owner_.source, &first, 1U));
      ++tried;
    }
  };
  binding_.whenPreCommitted = [&](sen_object self)
  {
    if (self == first && fromPreCommit.empty())
    {
      fromPreCommit.push_back(sen_source_remove(owner_.source, &first, 1U));
      ++tried;
    }
  };
  binding_.whenUpdated = [&](sen_object self)
  {
    if (self == first && fromUpdate.empty())
    {
      fromUpdate.push_back(sen_source_remove(owner_.source, &first, 1U));
      fromUpdate.push_back(sen_source_remove(owner_.source, &second, 1U));
      ++tried;
    }
  };
  ASSERT_EQ(publish({first, second}), SEN_OK) << message_;
  EXPECT_TRUE(eventually([&] { return tried.load() == 3; })) << tried.load() << " of the first object's hooks ran";
  stop();  // the first object leaves at the stop

  EXPECT_EQ(fromPreDrain, (std::vector<sen_status> {SEN_E_STATE}));
  EXPECT_EQ(fromPreCommit, (std::vector<sen_status> {SEN_E_STATE}));
  EXPECT_EQ(fromUpdate, (std::vector<sen_status> {SEN_E_STATE, SEN_OK}));
  EXPECT_EQ(binding_.unregistered.load(), 2) << "the second when the update removed it, the first at the stop";
}

/// @test
/// Verifies an unregistered hook cannot remove an object Sen is already removing, in Sen's remove, in the take-back of
/// a batch Sen refuses, and at the stop, where nothing new starts either; Sen runs no hook of an object it refuses.
TEST_F(Publishing, anUnregisteredHookCannotRemoveAnObjectSenIsAlreadyRemoving)
{
  ASSERT_NO_FATAL_FAILURE(start());
  takenByCpp("taken");
  sen_object removed = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object partner = makeDrone("d-2");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object leftPublished = makeDrone("d-3");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object refused = makeDrone("taken");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object spare = makeDrone("d-4");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object fresh = makeDrone("d-5");
  ASSERT_EQ(status_, SEN_OK) << message_;

  // Each object's unregistered() tries once; partner tries nothing.
  std::map<sen_object, std::vector<sen_status>> answers;
  const HooksCleared cleared(*this);
  binding_.whenUnregistered = [&](sen_object self)
  {
    auto& mine = answers[self];
    if (!mine.empty())
    {
      return;
    }
    if (self == removed)
    {
      mine.push_back(sen_source_remove(owner_.source, &removed, 1U));
      mine.push_back(sen_source_remove(owner_.source, &partner, 1U));
    }
    else if (self == fresh)
    {
      mine.push_back(sen_source_remove(owner_.source, &fresh, 1U));
    }
    else if (self == leftPublished)
    {
      mine.push_back(sen_source_remove(owner_.source, &leftPublished, 1U));
      mine.push_back(sen_source_add(owner_.source, &spare, 1U));  // published at the stop, nothing would remove it
      sen_registration registration = nullptr;
      sen_subscription subscription = nullptr;
      mine.push_back(sen_object_on_changed(
        leftPublished, propertyId(drone(), "cruiseSpeed"), &countDelivery, nullptr, nullptr, &registration));
      mine.push_back(sen_host_subscription_take_new(hostOf(component_),
                                                    owner_.source,
                                                    (std::string("SELECT airfield.Drone FROM ") + bus).c_str(),
                                                    "airfield.Drone",
                                                    nullptr,
                                                    0U,
                                                    &subscription));
    }
  };
  ASSERT_EQ(publish({removed, partner}), SEN_OK) << message_;
  ASSERT_EQ(publish({leftPublished}), SEN_OK) << message_;

  // Sen's remove; the take-back of a batch Sen refuses; the release.
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      const std::array<sen_object, 2> both {removed, partner};
      EXPECT_EQ(sen_source_remove(owner_.source, both.data(), both.size()), SEN_OK) << sen_last_error();
    }));
  EXPECT_EQ(publish({fresh, refused}), SEN_OK) << "Sen's refusal comes after the add, through the hook";
  EXPECT_TRUE(eventually([this] { return binding_.refusals.load() == 2; }))
    << binding_.refusals.load() << " of the batch's two refusals arrived";
  stop();

  EXPECT_EQ(answers[removed], (std::vector<sen_status> {SEN_E_STATE, SEN_E_STATE}));
  EXPECT_EQ(answers[fresh], (std::vector<sen_status> {SEN_E_STATE})) << "unregistered by the take-back";
  EXPECT_EQ(answers.count(refused), 0U) << "Sen runs no hook of an object it refuses";
  EXPECT_EQ(answers[leftPublished], std::vector<sen_status>(4U, SEN_E_STATE)) << "nothing new starts at the stop";
  EXPECT_EQ(binding_.unregistered.load(), 4) << "Sen ran each object's hook once";
  EXPECT_EQ(counts_.owned_objects, 0U);
}

/// @test
/// Verifies an unregistered hook can publish another object during a remove: only the objects of Sen's running call
/// are refused, and the C++ consumer sees the arriving object take the leaving one's place.
TEST_F(Publishing, anUnregisteredHookCanPublishAnotherObjectDuringARemove)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object leaving = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object arriving = makeDrone("d-2");
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({leaving}), SEN_OK) << message_;
  ASSERT_TRUE(eventually([this] { return consumer_.seesDrone("d-1"); })) << "the consumer never saw the leaving object";

  sen_status inside = SEN_E_INTERNAL;
  const HooksCleared cleared(*this);
  binding_.whenUnregistered = [&](sen_object self)
  {
    if (self == leaving)
    {
      inside = sen_source_add(owner_.source, &arriving, 1U);
    }
  };
  ASSERT_TRUE(onOwner([&](sen_component)
                      { EXPECT_EQ(sen_source_remove(owner_.source, &leaving, 1U), SEN_OK) << sen_last_error(); }));
  EXPECT_EQ(inside, SEN_OK);
  EXPECT_EQ(binding_.registered.load(), 2);
  EXPECT_TRUE(eventually([this] { return consumer_.seesDrone("d-2") && !consumer_.seesDrone("d-1"); }))
    << "the consumer does not see the arriving object in the leaving one's place";

  stop();
  EXPECT_EQ(binding_.unregistered.load(), 2) << "the leaving one at its remove, the arriving one at the stop";
  EXPECT_EQ(counts_.owned_objects, 0U);
}

/// @test
/// Verifies Sen's refusal of an add arrives through the binding's hook at the next cycle, not inside the add, with
/// Sen's reason; inside the hook nothing is published or removed, and Sen runs no other hook of the refused object.
TEST_F(Publishing, sensRefusalOfAnAddArrivesThroughTheHookAtTheNextCycle)
{
  ASSERT_NO_FATAL_FAILURE(start());
  takenByCpp("taken");
  sen_object refused = makeDrone("taken");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object spare = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object published = makeDrone("d-2");
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({published}), SEN_OK) << message_;
  const int registeredBefore = binding_.registered.load();

  // Inside the hook, nothing is published or removed, either of which would otherwise succeed: a re-publish
  // belongs to the next cycle.
  std::vector<sen_status> inside;
  const HooksCleared cleared(*this);
  binding_.whenRefused = [&](sen_object)
  {
    inside.push_back(sen_source_add(owner_.source, &spare, 1U));
    inside.push_back(sen_source_remove(owner_.source, &published, 1U));
  };
  int refusalsRightAfter = -1;
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      EXPECT_EQ(sen_source_add(owner_.source, &refused, 1U), SEN_OK) << sen_last_error();
      refusalsRightAfter = binding_.refusals.load();
    }));
  EXPECT_EQ(refusalsRightAfter, 0) << "not inside the add";
  ASSERT_TRUE(eventually([this] { return binding_.refusals.load() == 1; })) << "the refusal never arrived";
  EXPECT_EQ(binding_.registered.load(), registeredBefore) << "Sen runs no hook of an object it refuses";
  EXPECT_EQ(binding_.unregistered.load(), 0);
  stop();

  EXPECT_EQ(binding_.refusalReason.load(), SEN_REFUSAL_DUPLICATE_NAME);
  EXPECT_EQ(inside, std::vector<sen_status>(2U, SEN_E_STATE));
  EXPECT_FALSE(binding_.offRunner.load()) << "on the owner's runner";
}

/// @test
/// Verifies a refusal queued in the cycle where the owner fails is never given: the staller holds the stop, so the
/// owner keeps cycling, and its published object's updates count the cycles where the refusal would have come.
TEST_F(Publishing, aRefusalQueuedWhenTheOwnerFailsIsNotGivenAtItsLaterCycles)
{
  ASSERT_NO_FATAL_FAILURE(start(true));
  takenByCpp("taken");
  sen_object refused = makeDrone("taken");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object counter = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({counter}), SEN_OK) << message_;

  // In one hook: Sen refuses the add, which queues the refusal for the next cycle, and the owner fails.
  int updatesAtTheFailure = 0;
  ASSERT_TRUE(onOwner(
    [&](sen_component component)
    {
      EXPECT_EQ(sen_source_add(owner_.source, &refused, 1U), SEN_OK) << sen_last_error();
      EXPECT_EQ(sen_component_report_failure(component, "the owner failed on purpose"), SEN_OK) << sen_last_error();
      updatesAtTheFailure = binding_.updates.load();
    }));
  ASSERT_TRUE(eventually([&] { return binding_.updates.load() > updatesAtTheFailure + 4; }))
    << "the owner's object updated " << binding_.updates.load() - updatesAtTheFailure << " times after the failure";
  stop();
  EXPECT_EQ(binding_.refusals.load(), 0) << "a failed owner gave a refusal at a later cycle";
}

/// @test
/// Verifies a refusal queued for an object released before the next cycle is dropped with the object.
TEST_F(Publishing, aRefusalQueuedForAnObjectReleasedBeforeItArrivesIsDropped)
{
  ASSERT_NO_FATAL_FAILURE(start());
  takenByCpp("taken");
  sen_object refused = makeDrone("taken");
  ASSERT_EQ(status_, SEN_OK) << message_;

  // Refused by Sen, so its refusal waits for the next cycle; released before that cycle, so it goes at once.
  sen_status released = SEN_E_INTERNAL;
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      EXPECT_EQ(sen_source_add(owner_.source, &refused, 1U), SEN_OK) << sen_last_error();
      released = sen_owned_release(refused);
    }));
  EXPECT_EQ(released, SEN_OK) << "an object not published goes with its handle";
  EXPECT_EQ(binding_.freed.load(), 1) << "its user_free ran at the release";

  // A task on the owner runs in its cycle hook, after that cycle has given its refusals.
  ASSERT_TRUE(onOwner([](sen_component) {}));
  EXPECT_EQ(binding_.refusals.load(), 0) << "the refusal queued for it was dropped at the release";
}

/// @test
/// Verifies an object released inside an add or a remove goes when it is no longer published: with the take-back of a
/// batch Sen refuses, untold of the refusal, or with the remove.
TEST_F(Publishing, anObjectReleasedInsideAnAddOrARemoveGoesWhenItIsNoLongerPublished)
{
  ASSERT_NO_FATAL_FAILURE(start());
  takenByCpp("taken");
  sen_object first = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object refused = makeDrone("taken");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object removed = makeDrone("d-2");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object fresh = makeDrone("d-3");
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({first, removed}), SEN_OK) << message_;
  ASSERT_EQ(readCounts().owned_objects, baseline_.owned_objects + 4U);

  sen_status insideAdd = SEN_E_INTERNAL;
  sen_status insideRemove = SEN_E_INTERNAL;
  std::atomic<sen_object> told {nullptr};
  const HooksCleared cleared(*this);
  binding_.whenRegistered = [&](sen_object self)
  {
    if (self == fresh)
    {
      insideAdd = sen_owned_release(fresh);
    }
  };
  binding_.whenRefused = [&](sen_object self) { told = self; };
  binding_.whenUnregistered = [&](sen_object self)
  {
    if (self == removed)
    {
      insideRemove = sen_owned_release(removed);
    }
  };

  EXPECT_EQ(publish({fresh, refused}), SEN_OK) << "Sen's refusal comes after the add, through the hook";
  EXPECT_EQ(insideAdd, SEN_OK);
  const int updates = binding_.updates.load();
  ASSERT_TRUE(eventually([&] { return binding_.updates.load() > updates + 4; }))
    << "the owner's objects updated " << binding_.updates.load() - updates << " times after the add";
  EXPECT_EQ(binding_.refusals.load(), 1) << "a released object is not told of its refusal";
  EXPECT_EQ(told.load(), refused);
  EXPECT_EQ(binding_.unregistered.load(), 1) << "the refusal took the batch back";
  EXPECT_EQ(binding_.freed.load(), 1) << "and the released object went with it, not at the stop";
  EXPECT_EQ(readCounts().owned_objects, baseline_.owned_objects + 3U);

  ASSERT_TRUE(onOwner([&](sen_component)
                      { EXPECT_EQ(sen_source_remove(owner_.source, &removed, 1U), SEN_OK) << sen_last_error(); }));
  EXPECT_EQ(insideRemove, SEN_OK);
  EXPECT_EQ(binding_.freed.load(), 2);
  EXPECT_EQ(readCounts().owned_objects, baseline_.owned_objects + 2U) << "the removed one went with the remove";
}

}  // namespace
}  // namespace sen::bindings::publishing
