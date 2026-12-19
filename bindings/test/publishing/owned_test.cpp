// === owned_test.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// An object a C library component owns, built, staged and published through the generated glue, as a plain C++
// component reads, requests and calls it; and what the C library refuses before Sen sees it.

// test support
#include "owned_fixture.h"
#include "publishing_support.h"

// generated code
#include "netn/netn-base.xml.h"
#include "netn/netn-physical.xml.h"
#include "rpr/rpr-base_v2.0.xml.h"
#include "stl/airfield.stl.h"
#include "stl/hosting.stl.h"
#include "stl/sen/kernel/kernel_objects.stl.h"

// the C library
#include "sen/c/sen.h"

// sen
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/kernel/component_api.h"

// google test
#include <gtest/gtest.h>

// std
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace sen::bindings::publishing
{
namespace
{

/// @test
/// Verifies the glue's link refuses another model's contract token, and answers Sen's own hash of a class it carries.
TEST_F(Publishing, theLinkRefusesAnAssemblyOfAnotherModelAndReportsSensClassHash)
{
  EXPECT_EQ(sen_airfield_link(sen_airfield_contract_token() + 1U), SEN_E_CONTRACT_MISMATCH);
  EXPECT_NE(sen_airfield_contract_token(), sen_airfield_fom_contract_token());

  uint32_t hash = 0U;
  ASSERT_EQ(sen_airfield_class_hash(drone().getId().get(), &hash), SEN_OK) << sen_last_error();
  EXPECT_EQ(hash, drone().getHash().get());
  EXPECT_EQ(sen_airfield_class_hash(0xDEADBEEFU, &hash), SEN_E_NOT_FOUND);
}

/// @test
/// Verifies a Drone the binding builds, stages and publishes is read by a C++ consumer as any Drone, with every hook
/// on the owner's runner.
TEST_F(Publishing, aDroneBuiltByTheBindingIsReadByACppConsumerAsAnyDrone)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object owned = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;

  EXPECT_EQ(stageOnOwner(owned, propertyId(drone(), "cruiseSpeed"), encode(250.0)), SEN_OK) << message_;
  EXPECT_EQ(stageOnOwner(owned, propertyId(drone(), "state"), encode(airfield::FlightState::airborne)), SEN_OK)
    << message_;
  EXPECT_EQ(stagedSpeed(owned), 250.0) << "the owner reads back what it staged before any commit";

  ASSERT_EQ(publish({owned}), SEN_OK) << message_;
  EXPECT_EQ(binding_.registered.load(), 1) << "registered runs inline at the add";

  ASSERT_TRUE(eventually([this] { return consumerSeesADrone(); })) << "the consumer never saw the drone";
  EXPECT_EQ(readDrone<std::string>([](auto& d) { return d.getModel(); }), "visible");
  EXPECT_EQ(readDrone<double>([](auto& d) { return d.getCruiseSpeed().get(); }), 250.0);
  EXPECT_EQ(readDrone<airfield::FlightState>([](auto& d) { return d.getState(); }), airfield::FlightState::airborne);
  EXPECT_TRUE(eventually([this] { return binding_.updates.load() > 2; }))
    << "update ran " << binding_.updates.load() << " times, where it runs each cycle";
  EXPECT_FALSE(binding_.offRunner.load()) << "every hook ran on the owner's runner";
}

/// @test
/// Verifies the owner's own stage of a checked property goes through the range first and then the binding's hook,
/// and that a refused value, a constructor's static, an unknown member and bytes of another size stage nothing.
TEST_F(Publishing, theOwnersOwnStageIsCheckedByItsOwnHookAndByTheRange)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object owned = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  const uint32_t speed = propertyId(drone(), "cruiseSpeed");
  ASSERT_EQ(stageOnOwner(owned, speed, encode(250.0)), SEN_OK) << message_;

  const int checksBefore = binding_.checks.load();
  EXPECT_EQ(stageOnOwner(owned, speed, encode(600.0)), SEN_E_REFUSED);
  EXPECT_NE(message_.find("invalid value for property cruiseSpeed"), std::string::npos) << message_;
  EXPECT_EQ(binding_.checks.load(), checksBefore + 1) << "the binding's hook saw its own owner's stage";

  EXPECT_EQ(stageOnOwner(owned, speed, encode(800.0)), SEN_E_REFUSED);
  EXPECT_NE(message_.find("is out of the range"), std::string::npos) << message_;
  EXPECT_EQ(binding_.checks.load(), checksBefore + 1) << "the range refuses before the hook is asked";

  EXPECT_EQ(stagedSpeed(owned), 250.0) << "a refused value is not staged";

  EXPECT_EQ(stageOnOwner(owned, propertyId(drone(), "model"), encode(std::string("other"))), SEN_E_UNSUPPORTED);
  EXPECT_EQ(stageOnOwner(owned, 0xDEADBEEFU, encode(1.0)), SEN_E_NO_SUCH_MEMBER);
  EXPECT_EQ(stageOnOwner(owned, speed, std::vector<uint8_t> {1U, 2U, 3U}), SEN_E_TYPE_MISMATCH) << "too short";
  EXPECT_EQ(stageOnOwner(owned, speed, std::vector<uint8_t>(9U, 0U)), SEN_E_TYPE_MISMATCH) << "a byte left over";
  EXPECT_FALSE(binding_.offRunner.load());
}

/// @test
/// Verifies the current value is what the last commit published while a next value is staged, and the staged one
/// once the owner has committed; a static property reads its one value.
TEST_F(Publishing, theCurrentValueIsTheLastCommitWhileTheNextIsStaged)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object owned = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({owned}), SEN_OK) << message_;
  const uint32_t speed = propertyId(drone(), "cruiseSpeed");

  std::optional<double> current;
  std::optional<double> next;
  std::string model;
  sen_status unknown = SEN_OK;
  sen_status shortBuffer = SEN_OK;
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      const auto value = encode(250.0);
      ASSERT_EQ(sen_owned_stage(owned, speed, value.data(), value.size()), SEN_OK) << sen_last_error();
      uint8_t out[64] = {};
      size_t needed = 0U;
      ASSERT_EQ(sen_owned_current(owned, speed, out, sizeof(out), &needed), SEN_OK) << sen_last_error();
      current = decode<double>(out, needed);
      ASSERT_EQ(sen_owned_staged(owned, speed, out, sizeof(out), &needed), SEN_OK) << sen_last_error();
      next = decode<double>(out, needed);
      ASSERT_EQ(sen_owned_current(owned, propertyId(drone(), "model"), out, sizeof(out), &needed), SEN_OK);
      model = decode<std::string>(out, needed);
      unknown = sen_owned_current(owned, 0xDEADBEEFU, out, sizeof(out), &needed);
      shortBuffer = sen_owned_current(owned, speed, out, 4U, &needed);
    }));
  EXPECT_EQ(current, 0.0) << "what the add's commit published: a Speed nobody set";
  EXPECT_EQ(next, 250.0);
  EXPECT_EQ(model, "visible");
  EXPECT_EQ(unknown, SEN_E_NO_SUCH_MEMBER);
  EXPECT_EQ(shortBuffer, SEN_E_BUFFER_TOO_SMALL);

  std::optional<double> later;
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      uint8_t out[16] = {};
      size_t needed = 0U;
      if (sen_owned_current(owned, speed, out, sizeof(out), &needed) == SEN_OK)
      {
        later = decode<double>(out, needed);
      }
    }));
  EXPECT_EQ(later, 250.0) << "a later cycle, after the owner's commit";
}

/// @test
/// Verifies a C++ consumer's request is decided by the binding's hook on the owner's runner: refused over the hook's
/// limit with Sen's text, and accepted under it, which the consumer and the owner then read.
TEST_F(Publishing, aRequestFromACppConsumerIsDecidedByTheBindingsHookOnTheOwnersRunner)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object owned = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({owned}), SEN_OK) << message_;
  ASSERT_TRUE(eventually([this] { return consumerSeesADrone(); })) << "the consumer never saw the drone";

  const auto request = [this](const std::string& key, double value)
  {
    return onConsumer(
      [this, key, value](sen::kernel::RunApi& api, CppConsumer& consumer)
      {
        auto* object = consumer.firstDrone();
        ASSERT_NE(object, nullptr);
        object->asObject().invokeUntyped(&drone().searchPropertyByName("cruiseSpeed")->getSetterMethod(),
                                         {sen::Var {value}},
                                         sen::MethodCallback<sen::Var>(api.getWorkQueue(), keepOutcome(key)));
      });
  };

  ASSERT_TRUE(request("over the limit", 600.0));
  ASSERT_TRUE(eventually([this] { return answers_.size() == 1U; })) << "the request over the limit was never answered";
  EXPECT_NE(answers_.of("over the limit").find("invalid value for property cruiseSpeed"), std::string::npos)
    << answers_.of("over the limit");

  ASSERT_TRUE(request("under the limit", 300.0));
  ASSERT_TRUE(eventually([this] { return answers_.size() == 2U; })) << "the request under the limit was never answered";
  EXPECT_EQ(answers_.of("under the limit"), "ok");
  EXPECT_TRUE(
    eventually([this] { return readDrone<double>([](auto& d) { return d.getCruiseSpeed().get(); }) == 300.0; }))
    << "the consumer never read the accepted speed";
  EXPECT_EQ(stagedSpeed(owned), 300.0) << "the owner reads the value the request staged";
  EXPECT_FALSE(binding_.offRunner.load()) << "the hook ran on the owner's runner";
}

/// @test
/// Verifies a C++ consumer's call runs the binding's body and gets its answer, and a body's failure reaches the caller
/// with the body's text.
TEST_F(Publishing, aCallFromACppConsumerRunsTheBindingsBodyAndCarriesItsFailure)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object owned = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({owned}), SEN_OK) << message_;
  ASSERT_TRUE(eventually([this] { return consumerSeesADrone(); })) << "the consumer never saw the drone";

  ASSERT_TRUE(onConsumer(
    [this](sen::kernel::RunApi& api, CppConsumer& consumer)
    {
      auto* object = consumer.firstDrone();
      ASSERT_NE(object, nullptr);
      object->describe(
        "left ",
        true,
        sen::MethodCallback<std::string>(
          api.getWorkQueue(),
          [this](const sen::MethodCallInfo&, const sen::MethodResult<std::string>& result)
          { answers_.set("describe", result.isOk() ? result.getValue() : "failed: " + errorText(result)); }));
      object->takeOff(sen::TimeStamp {}, sen::MethodCallback<bool>(api.getWorkQueue(), keepOutcome("takeOff")));
    }));

  ASSERT_TRUE(eventually([this] { return answers_.size() == 2U; })) << answers_.size() << " of the two calls answered";
  EXPECT_EQ(answers_.of("describe"), "left fixed (binding)");
  EXPECT_NE(answers_.of("takeOff").find("no runway in this test"), std::string::npos) << answers_.of("takeOff");
}

/// @test
/// Verifies a call queued on an owned object before its owner removes it, and run after, is told the object was
/// removed, in Sen's own words for it: the consumer calls once the owner is inside its hook, which then removes.
TEST_F(Publishing, aCallThatReachesAnObjectCutLooseByItsRemovalSaysItWasRemoved)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object owned = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({owned}), SEN_OK) << message_;
  ASSERT_TRUE(eventually([this] { return consumerSeesADrone(); })) << "the consumer never saw the drone";

  std::promise<void> held;
  std::future<void> heldFuture = held.get_future();
  std::promise<void> called;
  std::future<void> calledFuture = called.get_future();
  bool ordered = false;
  bool found = false;
  std::thread consumerSide(
    [&]
    {
      std::ignore = onConsumer(
        [&](sen::kernel::RunApi& api, CppConsumer& consumer)
        {
          // Not before the owner is inside its hook: the call then waits in the owner's queue past the removal.
          ordered = heldFuture.wait_for(patience) == std::future_status::ready;
          if (auto* object = consumer.firstDrone(); ordered && object != nullptr)
          {
            found = true;
            object->takeOff(sen::TimeStamp {}, sen::MethodCallback<bool>(api.getWorkQueue(), keepOutcome("takeOff")));
          }
          called.set_value();
        });
    });

  sen_status removed = SEN_E_INTERNAL;
  const bool ran = onOwner(
    [&](sen_component)
    {
      held.set_value();
      if (calledFuture.wait_for(patience) == std::future_status::ready)
      {
        removed = sen_source_remove(owner_.source, &owned, 1U);
      }
    });
  consumerSide.join();
  ASSERT_TRUE(ran);
  ASSERT_TRUE(ordered) << "the owner never reached its hook";
  ASSERT_TRUE(found) << "the consumer never saw the drone";
  ASSERT_EQ(removed, SEN_OK) << sen_last_error();

  ASSERT_TRUE(eventually([this] { return answers_.size() == 1U; })) << "the call was never answered";
  EXPECT_EQ(answers_.of("takeOff"), "object was removed");
}

/// @test
/// Verifies a NETN aircraft built through the FOM's glue carries a variant and an optional the binding staged to a C++
/// consumer.
TEST_F(Publishing, aNetnAircraftFromTheFomGlueCarriesItsOptionalsAndVariants)
{
  ASSERT_NO_FATAL_FAILURE(start());
  Table table = tableFor(netnAircraft(), netnBinding_);
  table.table.accepts = nullptr;
  sen_object owned = makeOwned(netnAircraft(), "n-1", netnConstructor("FALCON"), table.table);
  ASSERT_EQ(status_, SEN_OK) << message_;

  rpr::SpatialFPStruct moving;
  moving.worldLocation.x = 12.0;
  moving.velocityVector.xVelocity = 3.0F;
  EXPECT_EQ(
    stageOnOwner(
      owned, propertyId(netnAircraft(), "spatial"), encode(rpr::SpatialVariantStruct {std::in_place_index<1>, moving})),
    SEN_OK)
    << message_;
  EXPECT_EQ(
    stageOnOwner(
      owned, propertyId(netnAircraft(), "sourceUnit"), encode(netn::MaybeUuidArrayOfHLAbyte16 {uuidWith(3U, 9U)})),
    SEN_OK)
    << message_;
  ASSERT_EQ(publish({owned}), SEN_OK) << message_;

  std::optional<std::string> callsign;
  std::optional<double> x;
  std::optional<uint8_t> unitByte;
  ASSERT_TRUE(eventually(
    [&]
    {
      std::ignore = onConsumer(
        [&](sen::kernel::RunApi&, CppConsumer& consumer)
        {
          if (auto* object = consumer.firstAircraft(); object != nullptr)
          {
            callsign = object->getCallsign();
            const auto& spatial = object->getSpatial();
            if (spatial.index() == 1U)
            {
              x = std::get<1>(spatial).worldLocation.x;
            }
            if (object->getSourceUnit())
            {
              unitByte = (*object->getSourceUnit())[3];
            }
          }
        });
      return callsign.has_value() && x.has_value() && unitByte.has_value();
    }))
    << "the consumer read the callsign " << callsign.has_value() << ", the spatial " << x.has_value()
    << " and the source unit " << unitByte.has_value();
  EXPECT_EQ(callsign, "FALCON");
  EXPECT_EQ(x, 12.0);
  EXPECT_EQ(unitByte, 9U);
}

/// @test
/// Verifies every kind of member a hosted class forwards reaches the binding: a read-only static staged before the add
/// and in registered and refused after; a parent's method, a void one and a deferred one called by a C++ consumer; a
/// sink kept past its body, which nothing may write; and a return value with a byte left over, which fails the call.
TEST_F(Publishing, everyKindOfMemberAHostedClassForwardsReachesTheBinding)
{
  ASSERT_NO_FATAL_FAILURE(start());
  Table table = tableFor(ship(), shipBinding_);
  table.table.accepts = nullptr;
  const uint32_t flag = propertyId(ship(), "flag");

  std::ignore = makeOwned(*hosting::SquadronInterface::meta(), "q", {}, table.table);
  EXPECT_EQ(status_, SEN_E_UNSUPPORTED) << "an abstract class has no maker";
  sen_object owned = makeOwned(ship(), "s-1", encode(std::string("steel")), table.table);
  ASSERT_EQ(status_, SEN_OK) << message_;

  EXPECT_EQ(stageOnOwner(owned, flag, encode(std::string("ES"))), SEN_OK) << "a read-only static, before the add";
  sen_status stagedInside = SEN_E_INTERNAL;
  const HooksCleared cleared(*this);
  shipBinding_.whenRegistered = [&](sen_object self)
  {
    const auto value = encode(std::string("PT"));
    stagedInside = sen_owned_stage(self, flag, value.data(), value.size());
  };
  ASSERT_EQ(publish({owned}), SEN_OK) << message_;
  EXPECT_EQ(stagedInside, SEN_OK) << "and inside the add, from registered(), as a C++ owner may";
  EXPECT_EQ(stageOnOwner(owned, flag, encode(std::string("FR"))), SEN_E_STATE) << "and never after";
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      uint8_t out[16] = {};
      size_t needed = 0U;
      ASSERT_EQ(sen_owned_staged(owned, flag, out, sizeof(out), &needed), SEN_OK) << sen_last_error();
      EXPECT_EQ(decode<std::string>(out, needed), "PT");
    }));

  ASSERT_TRUE(eventually([this] { return consumer_.seesShip("s-1"); })) << "the consumer never saw the ship";
  ASSERT_TRUE(onConsumer(
    [this](sen::kernel::RunApi& api, CppConsumer& consumer)
    {
      auto* object = consumer.firstShip();
      ASSERT_NE(object, nullptr);
      object->dock(3U, sen::MethodCallback<bool>(api.getWorkQueue(), keepOutcome("dock")));
      object->steer(1.5, sen::MethodCallback<void>(api.getWorkQueue(), keepOutcome("steer")));
      object->plot("home", sen::MethodCallback<std::string>(api.getWorkQueue(), keepOutcome("plot")));
    }));
  ASSERT_TRUE(eventually([this] { return answers_.size() == 3U; }))
    << answers_.size() << " of the three calls answered";
  EXPECT_EQ(answers_.of("dock"), "ok") << "a parent's method";
  EXPECT_EQ(answers_.of("steer"), "ok") << "a method that returns nothing";
  EXPECT_EQ(answers_.of("plot"), "ok") << "a deferred method, answered inside its body";
  EXPECT_EQ(shipBinding_.steered.load(), 1);
  EXPECT_EQ(shipBinding_.plotted.load(), 1);
  EXPECT_FALSE(shipBinding_.offRunner.load());

  // The sink steer's body kept, written after the body returned: on the runner, and from this thread.
  sen_sink kept = shipBinding_.keptSink;
  ASSERT_NE(kept, nullptr);
  ASSERT_TRUE(onOwner([&](sen_component) { EXPECT_EQ(sen_sink_write(kept, nullptr, 0U), SEN_E_STATE); }));
  EXPECT_EQ(sen_sink_write(kept, nullptr, 0U), SEN_E_STATE);

  // And inside a later call of steer, whose frame can sit where the first one's did: the kept handle still differs.
  ASSERT_TRUE(onConsumer(
    [](sen::kernel::RunApi& api, CppConsumer& consumer)
    {
      auto* object = consumer.firstShip();
      ASSERT_NE(object, nullptr);
      object->steer(2.5, sen::MethodCallback<void>(api.getWorkQueue(), [](const auto&, const auto&) {}));
    }));
  ASSERT_TRUE(eventually([this] { return shipBinding_.steered.load() == 2; })) << "the second steer never ran";
  EXPECT_EQ(shipBinding_.keptWrite.load(), SEN_E_STATE);

  // A return value that is not exactly its type fails the call: here one byte is left over after the bool.
  shipBinding_.dockLeavesAByte = true;
  ASSERT_TRUE(onConsumer(
    [this](sen::kernel::RunApi& api, CppConsumer& consumer)
    {
      auto* object = consumer.firstShip();
      ASSERT_NE(object, nullptr);
      object->dock(3U, sen::MethodCallback<bool>(api.getWorkQueue(), keepOutcome("dock again")));
    }));
  ASSERT_TRUE(eventually([this] { return answers_.size() == 4U; })) << "the second dock was never answered";
  EXPECT_NE(answers_.of("dock again").find("left over"), std::string::npos) << answers_.of("dock again");
}

/// @test
/// Verifies a stage of a parent's property that is not writable reaches its setter past a subclass's method named
/// like that setter: the value is staged, and the method's body does not run.
TEST_F(Publishing, aStageReachesTheSetterPastASubclassMethodOfItsName)
{
  ASSERT_NO_FATAL_FAILURE(start());
  Table table = tableFor(tunedDial(), shipBinding_);
  table.table.accepts = nullptr;
  sen_object owned = makeOwned(tunedDial(), "dial-1", {}, table.table);
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({owned}), SEN_OK) << message_;

  const uint32_t reading = propertyId(tunedDial(), "reading");
  std::optional<double> staged;
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      const auto value = encode(12.5);
      ASSERT_EQ(sen_owned_stage(owned, reading, value.data(), value.size()), SEN_OK) << sen_last_error();
      uint8_t out[16] = {};
      size_t needed = 0U;
      ASSERT_EQ(sen_owned_staged(owned, reading, out, sizeof(out), &needed), SEN_OK) << sen_last_error();
      staged = decode<double>(out, needed);
    }));
  ASSERT_TRUE(onOwner([](sen_component) {}));  // a drain later, where a queued call of the method would have run
  EXPECT_EQ(staged, 12.5) << "the stage went to the parent's setter";
  EXPECT_EQ(shipBinding_.tuned.load(), 0) << "the subclass's method of the setter's name was called";
}

/// @test
/// Verifies a parent's event raised on a subclass that declares a method of the same name is the event: a
/// registration for it hears it, and the method's body does not run.
TEST_F(Publishing, aParentsEventRaisedPastASubclassMethodOfItsNameIsHeard)
{
  ASSERT_NO_FATAL_FAILURE(start());
  Table table = tableFor(loudSiren(), shipBinding_);
  table.table.accepts = nullptr;
  sen_object owned = makeOwned(loudSiren(), "siren-1", {}, table.table);
  ASSERT_EQ(status_, SEN_OK) << message_;
  ASSERT_EQ(publish({owned}), SEN_OK) << message_;

  const uint32_t fire = eventId(loudSiren(), "fire");
  sen_registration registration = nullptr;
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      ASSERT_EQ(sen_object_on_event(owned, fire, &countDelivery, &deliveries_, nullptr, &registration), SEN_OK)
        << sen_last_error();
      const auto level = encode(static_cast<uint8_t>(3U));
      ASSERT_EQ(sen_owned_raise(owned, fire, level.data(), level.size(), 0U), SEN_OK) << sen_last_error();
    }));
  EXPECT_TRUE(eventually([this] { return deliveries_.load() > 0; })) << "the parent's event was not heard";
  EXPECT_EQ(shipBinding_.fired.load(), 0) << "the subclass's method of the event's name was called";

  stop();
  EXPECT_EQ(sen_registration_release(registration), SEN_OK) << sen_last_error();
}

/// @test
/// Verifies the C library refuses, before Sen sees it, a build of an unknown class, of a class with no glue, with a
/// wrong method count, with constructor bytes of another size, with no name or off the runner; and a publish of a name
/// repeated in its batch or already published by the component on that bus, through any handle.
TEST_F(Publishing, theCLibraryRefusesWhatItCannotBuildOrPublishBeforeSenSeesIt)
{
  ASSERT_NO_FATAL_FAILURE(start());

  // A class every kernel knows, through its own api object, and no linked package carries glue for.
  const sen::ClassType& kernelApi = *sen::kernel::KernelApiInterface::meta();
  ASSERT_TRUE(eventually(
    [this, &kernelApi]
    {
      bool known = false;
      return onConsumer([&](sen::kernel::RunApi& api, CppConsumer&)
                        { known = api.getTypes().get(std::string(kernelApi.getQualifiedName())).has_value(); }) &&
             known;
    }))
    << "the kernel's api object never registered its class";

  ASSERT_TRUE(onOwner(
    [&](sen_component component)
    {
      sen_object out = nullptr;
      const auto bytes = droneConstructor("visible");
      EXPECT_EQ(sen_host_owned_take_new(
                  hostOf(component), 0xDEADBEEFU, "x", bytes.data(), bytes.size(), &droneTable_.table, &out),
                SEN_E_NOT_FOUND);
      EXPECT_EQ(
        sen_host_owned_take_new(
          hostOf(component), kernelApi.getId().get(), "x", bytes.data(), bytes.size(), &droneTable_.table, &out),
        SEN_E_UNSUPPORTED)
        << "a class the kernel knows, with no glue linked: " << sen_last_error();

      Table shortTable = droneTable_;
      shortTable.table.method_count = 1U;
      EXPECT_EQ(sen_host_owned_take_new(
                  hostOf(component), drone().getId().get(), "x", bytes.data(), bytes.size(), &shortTable.table, &out),
                SEN_E_INVALID_ARGUMENT);

      EXPECT_EQ(
        sen_host_owned_take_new(
          hostOf(component), drone().getId().get(), "x", bytes.data(), bytes.size() - 1U, &droneTable_.table, &out),
        SEN_E_TYPE_MISMATCH);
      auto longer = bytes;
      longer.push_back(0U);
      EXPECT_EQ(
        sen_host_owned_take_new(
          hostOf(component), drone().getId().get(), "x", longer.data(), longer.size(), &droneTable_.table, &out),
        SEN_E_TYPE_MISMATCH)
        << "a byte left over";

      EXPECT_EQ(sen_host_owned_take_new(
                  hostOf(component), drone().getId().get(), "", bytes.data(), bytes.size(), &droneTable_.table, &out),
                SEN_E_REFUSED);
    }));
  EXPECT_EQ(binding_.freed.load(), 0) << "a refused build takes nothing of the binding's";

  {
    sen_object out = nullptr;
    const auto bytes = droneConstructor("visible");
    EXPECT_EQ(sen_host_owned_take_new(
                hostOf(component_), drone().getId().get(), "x", bytes.data(), bytes.size(), &droneTable_.table, &out),
              SEN_E_WRONG_THREAD);
  }

  sen_object first = makeDrone("same");
  ASSERT_EQ(status_, SEN_OK) << message_;
  sen_object second = makeDrone("same");
  ASSERT_EQ(status_, SEN_OK) << message_;
  EXPECT_EQ(publish({first, second}), SEN_E_REFUSED) << "a name repeated inside the batch";
  EXPECT_EQ(binding_.registered.load(), 0) << "nothing of a refused batch reached Sen";
  ASSERT_EQ(publish({first}), SEN_OK) << message_;
  EXPECT_EQ(publish({second}), SEN_E_REFUSED) << "a name this component already publishes there";
  EXPECT_EQ(binding_.registered.load(), 1) << "refused by the C library, before Sen registered it";
  sen_source other = sameBusAgain();
  ASSERT_NE(other, nullptr);
  EXPECT_EQ(publish({second}, other), SEN_E_REFUSED) << "through another handle on the same bus";
  EXPECT_EQ(binding_.registered.load(), 1) << "refused by the C library as well, whichever handle";
  EXPECT_EQ(publish({first}), SEN_E_STATE) << "an object already published";

  EXPECT_EQ(sen_owned_stage(first, propertyId(drone(), "cruiseSpeed"), nullptr, 0U), SEN_E_WRONG_THREAD);
}

/// @test
/// Verifies a constructor's value outside its range is refused with the range's text while bytes that run short are a
/// type mismatch, and a bounded sequence staged past its bound is refused with its count.
TEST_F(Publishing, aConstructorValueOutOfItsRangeIsRefusedAndNotTakenForBytesOfAnotherType)
{
  ASSERT_NO_FATAL_FAILURE(start());
  Table table = tableFor(buoy(), binding_);
  sen_status shortStatus = SEN_E_INTERNAL;
  ASSERT_TRUE(onOwner(
    [&](sen_component component)
    {
      sen_object out = nullptr;
      const auto deep = encode(80.0);
      status_ = sen_host_owned_take_new(
        hostOf(component), buoy().getId().get(), "b", deep.data(), deep.size(), &table.table, &out);
      message_ = sen_last_error();
      const std::vector<uint8_t> cut(deep.begin(), deep.end() - 1);
      shortStatus = sen_host_owned_take_new(
        hostOf(component), buoy().getId().get(), "b", cut.data(), cut.size(), &table.table, &out);
    }));
  EXPECT_EQ(status_, SEN_E_REFUSED) << message_;
  EXPECT_NE(message_.find("is out of the range"), std::string::npos) << message_;
  EXPECT_EQ(shortStatus, SEN_E_TYPE_MISMATCH) << "bytes that run short are not a refusal";

  sen_object built = makeOwned(buoy(), "b", encode(10.0), table.table);
  EXPECT_EQ(status_, SEN_OK) << "the same class builds from a value in its range: " << message_;

  // A bounded sequence staged past its bound is refused with its count; within it, it stages.
  const uint32_t marks = propertyId(buoy(), "marks");
  const auto encodeMarks = [](uint32_t count)
  {
    std::vector<uint8_t> bytes;
    sen::ResizableBufferWriter writer(bytes);
    sen::OutputStream out(writer);
    out.writeUInt32(count);
    for (uint32_t i = 0U; i < count; ++i)
    {
      out.writeFloat64(1.5);
    }
    return bytes;
  };
  EXPECT_EQ(stageOnOwner(built, marks, encodeMarks(3U)), SEN_OK) << message_;
  EXPECT_EQ(stageOnOwner(built, marks, encodeMarks(100U)), SEN_E_REFUSED) << message_;
  EXPECT_NE(message_.find("holds at most"), std::string::npos) << message_;
}

/// @test
/// Verifies a call or a request on an owned object not yet published is refused, since no runner would drain it, and
/// a call once it is published is taken.
TEST_F(Publishing, aCallOrRequestOnAnOwnedObjectNotYetPublishedIsRefused)
{
  ASSERT_NO_FATAL_FAILURE(start());
  sen_object owned = makeDrone("d-1");
  ASSERT_EQ(status_, SEN_OK) << message_;
  const uint32_t describe = methodId(drone(), "describe");
  const uint32_t speed = propertyId(drone(), "cruiseSpeed");
  const auto args = encode(std::string("x "), false);
  const auto value = encode(250.0);

  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      sen_call call = nullptr;
      EXPECT_EQ(sen_object_call(owned, describe, args.data(), args.size(), nullptr, nullptr, nullptr, nullptr, &call),
                SEN_E_STATE);
      EXPECT_EQ(sen_object_request(owned, speed, value.data(), value.size(), nullptr, nullptr, nullptr, nullptr, &call),
                SEN_E_STATE);
    }));

  ASSERT_EQ(publish({owned}), SEN_OK) << message_;
  ASSERT_TRUE(onOwner(
    [&](sen_component)
    {
      sen_call call = nullptr;
      EXPECT_EQ(sen_object_call(owned, describe, args.data(), args.size(), nullptr, nullptr, nullptr, nullptr, &call),
                SEN_OK)
        << sen_last_error();
      EXPECT_EQ(sen_call_release(call), SEN_OK) << sen_last_error();
    }));
}

}  // namespace
}  // namespace sen::bindings::publishing
