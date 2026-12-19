// === types_test.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/glue.h"
#include "sen/c/sen.h"

// test support
#include "test_support.h"

// implementation
#include "bounded_writer.h"
#include "counts.h"
#include "handles.h"
#include "objects.h"

// generated
#include "stl/sen/kernel/type_specs.stl.h"
#include "stl/sen_c_model.stl.h"

// sen
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/object.h"
#include "sen/kernel/type_specs_utils.h"

// google test
#include <gtest/gtest.h>

// std
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <variant>
#include <vector>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

/// Sen's own bytes for a type, which every description here is checked against: the same spec through
/// the same generated writer, over a buffer that grows.
[[nodiscard]] std::vector<uint8_t> sensOwnDescription(const sen::CustomType& type)
{
  std::vector<uint8_t> bytes;
  sen::ResizableBufferWriter<> writer(bytes);
  sen::OutputStream out(writer);
  sen::SerializationTraits<sen::kernel::CustomTypeSpec>::write(out, sen::kernel::makeCustomTypeSpec(&type));
  return bytes;
}

[[nodiscard]] sen::kernel::CustomTypeSpec decode(const std::vector<uint8_t>& bytes)
{
  sen::InputStream in(sen::Span<const uint8_t>(bytes.data(), bytes.size()));
  sen::kernel::CustomTypeSpec spec;
  sen::SerializationTraits<sen::kernel::CustomTypeSpec>::read(in, spec);
  return spec;
}

/// One block as the contract lays it out: the id, the value's byte count, the value.
[[nodiscard]] std::vector<uint8_t> block(uint32_t id, const std::vector<uint8_t>& value)
{
  std::vector<uint8_t> bytes = littleEndian(id);
  const std::vector<uint8_t> size = littleEndian(static_cast<uint32_t>(value.size()));
  bytes.insert(bytes.end(), size.begin(), size.end());
  bytes.insert(bytes.end(), value.begin(), value.end());
  return bytes;
}

//--------------------------------------------------------------------------------------------------------------
// The model's glue, with an entry for each of the classes these tests describe
//--------------------------------------------------------------------------------------------------------------

void makeChildForTypes(const std::string& name, const sen::VarMap& args, sen::InstanceStorageType& out)
{
  out = std::make_shared<sen_c_model::ChildBase<>>(name, args);
}

[[nodiscard]] Glue modelGlueForTypes(const char* packageName)
{
  Glue glue;
  glue.name = packageName;
  glue.classes.push_back(classEntryFor(*sen_c_model::PlainBase::meta(), "sen_c_model.Plain"));
  glue.classes.push_back(classEntryFor(*sen_c_model::OtherBase::meta(), "sen_c_model.Other"));
  glue.classes.push_back(classEntryFor(*sen_c_model::ChildBase<>::meta(), "sen_c_model.Child"));
  glue.classes.push_back(classEntryFor(*sen_c_model::TalkerBase::meta(), "sen_c_model.Talker"));
  glue.types.emplace_back(sen_c_model::PlainBase::meta(), &makePlain);
  glue.types.emplace_back(sen_c_model::OtherBase::meta(), nullptr);
  glue.types.emplace_back(sen_c_model::ChildBase<>::meta(), &makeChildForTypes);
  glue.types.emplace_back(sen_c_model::TalkerBase::meta(), nullptr);
  return glue;
}

//--------------------------------------------------------------------------------------------------------------
// What the runner saw: every entry here is runner-only, so the hooks do the reading and the test checks it
//--------------------------------------------------------------------------------------------------------------

struct Probe
{
  sen_component handle = nullptr;

  // what a describe answered from the load hook, before the component runs
  std::atomic<sen_status> beforeRunStatus {SEN_OK};

  // descriptions read on the runner
  std::atomic<sen_status> childStatus {SEN_OK};
  std::vector<uint8_t> childBytes;
  std::atomic<sen_status> talkerStatus {SEN_OK};
  std::vector<uint8_t> talkerBytes;
  std::atomic<sen_status> colourStatus {SEN_OK};
  std::vector<uint8_t> colourBytes;
  std::atomic<sen_status> plainStatus {SEN_OK};
  std::vector<uint8_t> plainBytes;
  std::atomic<sen_status> unknownStatus {SEN_OK};
  std::atomic<size_t> unknownNeeded {99U};
  std::atomic<sen_status> noRoomStatus {SEN_OK};
  std::atomic<size_t> noRoomNeeded {0U};
  std::atomic<sen_status> straddleStatus {SEN_OK};
  std::atomic<size_t> straddleNeeded {0U};
  std::atomic<sen_status> exactStatus {SEN_OK};
  std::atomic<sen_status> classNoRoomStatus {SEN_OK};
  std::atomic<size_t> classNoRoomNeeded {0U};

  // a call on an object whose call throws inside Sen, and what the C library held before and after it
  std::shared_ptr<sen::Object> thrower;
  std::unique_ptr<sen::c::impl::ObjectRecord> throwerRecord;
  std::atomic<sen_status> throwStatus {SEN_OK};
  std::string throwMessage;
  std::atomic<bool> throwHandedOut {true};
  std::atomic<uint32_t> throwFrees {0U};
  std::atomic<uint32_t> throwCompletions {0U};
  std::array<uint64_t, 3> heldBeforeThrow {};
  std::array<uint64_t, 3> heldAfterThrow {};

  // a registration on the same object, which throws inside Sen too
  std::atomic<sen_status> registerStatus {SEN_OK};
  std::string registerMessage;
  std::atomic<bool> registerHandedOut {true};
  std::atomic<uint32_t> registerFrees {0U};
  std::array<uint64_t, 3> heldBeforeRegister {};
  std::array<uint64_t, 3> heldAfterRegister {};

  // the objects and what was read through them
  std::shared_ptr<sen_c_model::PlainBase> plain;
  std::shared_ptr<sen_c_model::ChildBase<>> child;
  std::unique_ptr<sen::c::impl::ObjectRecord> plainRecord;
  std::unique_ptr<sen::c::impl::ObjectRecord> childRecord;
  std::atomic<sen_status> plainClassStatus {SEN_OK};
  std::vector<uint8_t> plainClassBytes;
  std::atomic<sen_status> countStatus {SEN_OK};
  std::vector<uint8_t> countBlock;
  std::atomic<sen_status> labelStatus {SEN_OK};
  std::vector<uint8_t> labelBlock;
  std::atomic<sen_status> extraOnPlainStatus {SEN_OK};
  std::atomic<sen_status> countOnChildStatus {SEN_OK};
  std::vector<uint8_t> countOnChildBlock;
  std::atomic<sen_status> shortBlockStatus {SEN_OK};
  std::atomic<size_t> shortBlockNeeded {0U};

  std::promise<void> done;
  std::atomic<bool> doneSet {false};
};

[[nodiscard]] sen_status describeInto(sen_component component, const char* name, std::vector<uint8_t>& bytes)
{
  bytes.assign(roomEnough, 0U);
  size_t needed = 0U;
  const sen_status status = sen_host_type_describe(hostOf(component), name, bytes.data(), bytes.size(), &needed);
  bytes.resize(status == SEN_OK ? needed : 0U);
  return status;
}

[[nodiscard]] sen_status describeClassInto(sen_object obj, std::vector<uint8_t>& bytes)
{
  bytes.assign(roomEnough, 0U);
  size_t needed = 0U;
  const sen_status status = sen_object_class_describe(obj, bytes.data(), bytes.size(), &needed);
  bytes.resize(status == SEN_OK ? needed : 0U);
  return status;
}

[[nodiscard]] sen_status readInto(sen_object obj, uint32_t propertyId, std::vector<uint8_t>& bytes)
{
  bytes.assign(roomEnough, 0U);
  size_t needed = 0U;
  const sen_status status = sen_object_get(obj, propertyId, bytes.data(), bytes.size(), &needed);
  bytes.resize(status == SEN_OK ? needed : 0U);
  return status;
}

/// An object of the model's Talker class whose call and registration throw: the one way to reach the call entry's
/// INTERNAL case, since Sen's own objects never throw out of invokeUntyped. The shape is libs/core's own test double.
class ThrowingTalker final: public sen::Object
{
public:
  [[nodiscard]] const std::string& getName() const noexcept override { return name_; }
  [[nodiscard]] sen::ObjectId getId() const noexcept override { return sen::ObjectId {4242U}; }
  [[nodiscard]] sen::ConstTypeHandle<sen::ClassType> getClass() const noexcept override
  {
    return sen_c_model::TalkerBase::meta();
  }
  [[nodiscard]] const std::string& getLocalName() const noexcept override { return name_; }
  [[nodiscard]] sen::TimeStamp getLastCommitTime() const noexcept override { return sen::TimeStamp {0}; }
  [[nodiscard]] sen::Var getPropertyUntyped(const sen::Property* /*prop*/) const override { return {}; }
  void invokeUntyped(const sen::Method* /*method*/,
                     const sen::VarList& /*args*/,
                     sen::MethodCallback<sen::Var>&& /*onDone*/) override
  {
    throw std::runtime_error("the object's call threw on purpose");
  }
  [[nodiscard]] sen::ConnectionGuard onPropertyChangedUntyped(const sen::Property* /*prop*/,
                                                              sen::EventCallback<sen::VarList>&& /*callback*/) override
  {
    return {};
  }
  [[nodiscard]] sen::ConnectionGuard onEventUntyped(const sen::Event* /*ev*/,
                                                    sen::EventCallback<sen::VarList>&& /*callback*/) override
  {
    throw std::runtime_error("the object's registration threw on purpose");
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
  std::string name_ = "thrower";
};

/// The counts the INTERNAL case has to give back: held users, pending calls, detached handles.
[[nodiscard]] std::array<uint64_t, 3> heldNow()
{
  const sen::c::impl::Counts& held = sen::c::impl::counts();
  return {held.heldUsers.load(), held.pendingCalls.load(), held.detachedHandles.load()};
}

/// The same for a registration: held users, registrations, detached handles.
[[nodiscard]] std::array<uint64_t, 3> heldByRegistrationsNow()
{
  const sen::c::impl::Counts& held = sen::c::impl::counts();
  return {held.heldUsers.load(), held.registrations.load(), held.detachedHandles.load()};
}

extern "C"
{

static void onThrowerDone(void* user,
                          sen_call /* call */,
                          int32_t /* outcome */,
                          const uint8_t* /* result */,
                          size_t /* resultLen */,
                          const char* /* message */)
{
  static_cast<Probe*>(user)->throwCompletions.fetch_add(1U);
}

static void freeThrowerUser(void* user) { static_cast<Probe*>(user)->throwFrees.fetch_add(1U); }

static void onThrowerEvent(void* /* user */,
                           sen_object /* obj */,
                           const uint8_t* /* args */,
                           size_t /* argsLen */,
                           sen_timestamp_ns /* commitTime */)
{
}

static void freeRegisterUser(void* user) { static_cast<Probe*>(user)->registerFrees.fetch_add(1U); }

}  // extern "C"

void probeOnRunner(Probe& probe, sen_component component)
{
  probe.childStatus.store(describeInto(component, "sen_c_model.Child", probe.childBytes));
  probe.talkerStatus.store(describeInto(component, "sen_c_model.Talker", probe.talkerBytes));
  probe.colourStatus.store(describeInto(component, "sen_c_model.Colour", probe.colourBytes));
  probe.plainStatus.store(describeInto(component, "sen_c_model.Plain", probe.plainBytes));

  uint8_t room[roomEnough] = {};
  size_t needed = 99U;
  probe.unknownStatus.store(
    sen_host_type_describe(hostOf(component), "sen_c_model.Nobody", room, sizeof(room), &needed));
  probe.unknownNeeded.store(needed);

  // No room at all, a cap that cuts the description short, and a cap that fits it exactly.
  needed = 0U;
  probe.noRoomStatus.store(sen_host_type_describe(hostOf(component), "sen_c_model.Child", room, 0U, &needed));
  probe.noRoomNeeded.store(needed);
  needed = 0U;
  const size_t whole = probe.childBytes.size();
  probe.straddleStatus.store(
    sen_host_type_describe(hostOf(component), "sen_c_model.Child", room, whole > 3U ? whole - 3U : 0U, &needed));
  probe.straddleNeeded.store(needed);
  probe.exactStatus.store(sen_host_type_describe(hostOf(component), "sen_c_model.Child", room, whole, &needed));

  // Two objects of the model, never published: enough to read a property by name through a handle.
  sen::VarMap args;
  args.emplace("count", sen::toVariant<uint32_t>(7U));
  args.emplace("label", sen::toVariant<std::string>(std::string("seven")));
  probe.plain = std::make_shared<sen_c_model::PlainBase>("one", args);
  probe.child = std::make_shared<sen_c_model::ChildBase<>>("two");
  auto& owner = *sen::c::impl::toComponentRecord(component);
  probe.plainRecord = std::make_unique<sen::c::impl::ObjectRecord>(probe.plain, owner);
  probe.childRecord = std::make_unique<sen::c::impl::ObjectRecord>(probe.child, owner);

  probe.plainClassStatus.store(describeClassInto(probe.plainRecord->handle(), probe.plainClassBytes));
  needed = 0U;
  probe.classNoRoomStatus.store(sen_object_class_describe(probe.plainRecord->handle(), room, 0U, &needed));
  probe.classNoRoomNeeded.store(needed);

  // A call that throws inside Sen: the entry's INTERNAL case, with everything it took given back.
  probe.thrower = std::make_shared<ThrowingTalker>();
  probe.throwerRecord = std::make_unique<sen::c::impl::ObjectRecord>(probe.thrower, owner);
  probe.heldBeforeThrow = heldNow();
  const std::vector<uint8_t> one = {1U, 0U, 0U, 0U};
  auto call = reinterpret_cast<sen_call>(&probe);  // NOLINT: a sentinel the refusal must overwrite
  probe.throwStatus.store(sen_object_call(probe.throwerRecord->handle(),
                                          memberId(SEN_MEMBER_METHOD, "ping"),
                                          one.data(),
                                          one.size(),
                                          nullptr,
                                          &onThrowerDone,
                                          &probe,
                                          &freeThrowerUser,
                                          &call));
  probe.throwMessage = sen_last_error();
  probe.throwHandedOut.store(call != nullptr);
  probe.heldAfterThrow = heldNow();

  // A registration on the same object, which throws inside Sen as well.
  probe.heldBeforeRegister = heldByRegistrationsNow();
  auto registration = reinterpret_cast<sen_registration>(&probe);  // NOLINT: a sentinel the refusal must overwrite
  probe.registerStatus.store(sen_object_on_event(probe.throwerRecord->handle(),
                                                 memberId(SEN_MEMBER_EVENT, "pinged"),
                                                 &onThrowerEvent,
                                                 &probe,
                                                 &freeRegisterUser,
                                                 &registration));
  probe.registerMessage = sen_last_error();
  probe.registerHandedOut.store(registration != nullptr);
  probe.heldAfterRegister = heldByRegistrationsNow();

  const uint32_t countId = memberId(SEN_MEMBER_PROPERTY, "count");
  const uint32_t labelId = memberId(SEN_MEMBER_PROPERTY, "label");
  const uint32_t extraId = memberId(SEN_MEMBER_PROPERTY, "extra");
  probe.countStatus.store(readInto(probe.plainRecord->handle(), countId, probe.countBlock));
  probe.labelStatus.store(readInto(probe.plainRecord->handle(), labelId, probe.labelBlock));
  needed = 0U;
  probe.extraOnPlainStatus.store(sen_object_get(probe.plainRecord->handle(), extraId, room, sizeof(room), &needed));
  probe.countOnChildStatus.store(readInto(probe.childRecord->handle(), countId, probe.countOnChildBlock));

  // A cap of six cuts the block inside its size slot.
  needed = 0U;
  probe.shortBlockStatus.store(sen_object_get(probe.plainRecord->handle(), countId, room, 6U, &needed));
  probe.shortBlockNeeded.store(needed);
}

extern "C"
{

sen_status onProbeLoad(void* user, sen_component component)
{
  auto* probe = static_cast<Probe*>(user);
  probe->handle = component;
  uint8_t room[16] = {};
  size_t needed = 0U;
  probe->beforeRunStatus.store(
    sen_host_type_describe(hostOf(component), "sen_c_model.Plain", room, sizeof(room), &needed));
  return SEN_OK;
}

sen_status onProbeCycle(void* user, sen_component component)
{
  auto* probe = static_cast<Probe*>(user);
  if (!probe->doneSet.exchange(true))
  {
    probeOnRunner(*probe, component);
    probe->done.set_value();
  }
  return SEN_OK;
}

}  // extern "C"

class SenCTypes: public ::testing::Test
{
protected:
  void TearDown() override
  {
    stopKernel();
    if (config_ != nullptr)
    {
      std::ignore = sen_config_release(config_);
      config_ = nullptr;
    }
    for (sen_component component: components_)
    {
      std::ignore = sen_component_release(component);
    }
    components_.clear();
  }

  void stopKernel()
  {
    if (kernel_ != nullptr)
    {
      std::ignore = sen_kernel_request_stop(kernel_, 0);
      std::ignore = sen_kernel_join(kernel_, nullptr);
      if (sen_kernel_release(kernel_) != SEN_OK)
      {
        ADD_FAILURE() << "the kernel could not be released and is leaked: " << sen_last_error();
      }
      kernel_ = nullptr;
    }
  }

  /// Links the model, hosts one probing component, starts the kernel and waits for the probe's cycle.
  /// The kernel is left running so a test can also call from this thread, which is not the runner.
  void runProbe(Probe& probe, const char* packageName)
  {
    glue_ = modelGlueForTypes(packageName);
    const sen::c::GluePackage package = glue_.describe();
    ASSERT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();

    ASSERT_EQ(sen_config_take_from_yaml_string("kernel:\n  appName: sen_c_tests\n", &config_), SEN_OK)
      << sen_last_error();

    sen_component_desc desc {};
    desc.size = static_cast<uint32_t>(sizeof(sen_component_desc));
    desc.name = "probe";
    desc.group = 1U;
    desc.cycle_ns = 5 * oneMillisecond;

    sen_component_hooks hooks {};
    hooks.size = static_cast<uint32_t>(sizeof(sen_component_hooks));
    hooks.user = &probe;
    hooks.load = &onProbeLoad;
    hooks.cycle = &onProbeCycle;

    sen_component component = nullptr;
    ASSERT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_OK) << sen_last_error();
    components_.push_back(component);

    ASSERT_EQ(sen_kernel_take_new(config_, &kernel_), SEN_OK) << sen_last_error();
    config_ = nullptr;
    ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
    ASSERT_EQ(probe.done.get_future().wait_for(std::chrono::seconds(10) * SEN_TEST_SLOWDOWN), std::future_status::ready)
      << "the probe's cycle never ran";
  }

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  sen_config config_ = nullptr;
  sen_kernel kernel_ = nullptr;
  std::vector<sen_component> components_;
  Glue glue_;
  Probe probe_;  // the component writes it every cycle until TearDown stops the kernel
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

//--------------------------------------------------------------------------------------------------------------
// Member ids
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the id the entry computes is the id Sen's own metadata carries, for a property, a method, an
/// event and a class, so a caller with no generated code names exactly what a generated one names.
TEST(SenCMemberId, MemberIdsAreSensOwnForEveryKind)
{
  const auto& plain = *sen_c_model::PlainBase::meta();
  const auto& talker = *sen_c_model::TalkerBase::meta();

  EXPECT_EQ(memberId(SEN_MEMBER_PROPERTY, "label"), plain.searchPropertyByName("label")->getId().get());
  EXPECT_EQ(memberId(SEN_MEMBER_PROPERTY, "count"), plain.searchPropertyByName("count")->getId().get());
  EXPECT_EQ(memberId(SEN_MEMBER_METHOD, "ping"), talker.searchMethodByName("ping")->getId().get());
  EXPECT_EQ(memberId(SEN_MEMBER_EVENT, "pinged"), talker.searchEventByName("pinged")->getId().get());
  EXPECT_EQ(memberId(SEN_MEMBER_CLASS, "sen_c_model.Plain"), idOf(plain));
  EXPECT_EQ(memberId(SEN_MEMBER_CLASS, "sen_c_model.Talker"), idOf(talker));
}

/// @test
/// Verifies the kind is part of the hash: one name gives a different id for each kind, so a property and a
/// method of the same name stay apart in a call.
TEST(SenCMemberId, OneNameHasADifferentIdPerKind)
{
  const uint32_t property = memberId(SEN_MEMBER_PROPERTY, "label");
  const uint32_t method = memberId(SEN_MEMBER_METHOD, "label");
  const uint32_t event = memberId(SEN_MEMBER_EVENT, "label");
  const uint32_t klass = memberId(SEN_MEMBER_CLASS, "label");

  EXPECT_NE(property, method);
  EXPECT_NE(property, event);
  EXPECT_NE(property, klass);
  EXPECT_NE(method, event);
  EXPECT_NE(method, klass);
  EXPECT_NE(event, klass);
}

/// @test
/// Verifies the entry refuses what it cannot hash: no name, an empty name, nowhere to write, and a kind
/// that names nothing, each with a message and without touching the output.
TEST(SenCMemberId, AMemberIdRefusesWhatItCannotHash)
{
  uint32_t id = 12345U;
  EXPECT_EQ(sen_member_id(SEN_MEMBER_PROPERTY, nullptr, &id), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_member_id(SEN_MEMBER_PROPERTY, "", &id), SEN_E_INVALID_ARGUMENT);
  EXPECT_STRNE(sen_last_error(), "");
  EXPECT_EQ(sen_member_id(SEN_MEMBER_PROPERTY, "label", nullptr), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_member_id(SEN_MEMBER_UNKNOWN, "label", &id), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_member_id(static_cast<sen_member_kind>(99), "label", &id), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(id, 12345U);
}

/// @test
/// Verifies the entry is any thread and keeps no state: the same name gives the same id from another
/// thread, with no kernel and no component anywhere.
TEST(SenCMemberId, AMemberIdIsTheSameFromAnotherThread)
{
  const uint32_t here = memberId(SEN_MEMBER_PROPERTY, "count");
  uint32_t there = 0U;
  sen_status status = SEN_E_INTERNAL;
  std::thread other([&there, &status] { status = sen_member_id(SEN_MEMBER_PROPERTY, "count", &there); });
  other.join();

  EXPECT_EQ(status, SEN_OK);
  EXPECT_EQ(there, here);
}

//--------------------------------------------------------------------------------------------------------------
// The bounded writer
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a write that fits lands in the buffer and is counted, and that past the cap the writer keeps
/// counting without writing into the buffer, so the size it reports is the whole size either way.
TEST(SenCBoundedWriter, ItCountsPastTheCapAndNeverWritesPastIt)
{
  uint8_t buffer[8] = {0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAA};
  sen::c::impl::BoundedWriter writer(buffer, 4U);

  uint8_t* first = writer.advance(4U);
  first[0] = 1U;
  first[3] = 4U;
  EXPECT_EQ(writer.written(), 4U);
  EXPECT_FALSE(writer.overflowed());
  EXPECT_EQ(buffer[0], 1U);
  EXPECT_EQ(buffer[3], 4U);

  uint8_t* second = writer.advance(6U);
  second[0] = 9U;
  second[5] = 9U;
  EXPECT_EQ(writer.written(), 10U);
  EXPECT_EQ(writer.needed(), 10U);
  EXPECT_TRUE(writer.overflowed());
  EXPECT_EQ(buffer[4], 0xAAU);
  EXPECT_EQ(buffer[7], 0xAAU);
}

/// @test
/// Verifies a write that straddles the cap goes wholly past it: no half value lands in the buffer, and
/// the count is still the whole count.
TEST(SenCBoundedWriter, AWriteThatStraddlesTheCapCountsWholeAndReportsShort)
{
  uint8_t buffer[8] = {};
  sen::c::impl::BoundedWriter writer(buffer, 6U);
  std::ignore = writer.advance(4U);
  std::ignore = writer.advance(4U);

  EXPECT_EQ(writer.needed(), 8U);
  EXPECT_TRUE(writer.overflowed());
}

/// @test
/// Verifies a size is patched into a slot that lies inside the buffer, little-endian, and left alone when
/// the slot lies past the cap, where there is nothing of the caller's to write into.
TEST(SenCBoundedWriter, APatchLandsInsideTheCapAndNowhereElse)
{
  uint8_t buffer[8] = {};
  sen::c::impl::BoundedWriter writer(buffer, 6U);
  std::ignore = writer.advance(8U);

  writer.patchUInt32(0U, 0x04030201U);
  EXPECT_EQ(buffer[0], 1U);
  EXPECT_EQ(buffer[1], 2U);
  EXPECT_EQ(buffer[2], 3U);
  EXPECT_EQ(buffer[3], 4U);

  writer.patchUInt32(4U, 0xFFFFFFFFU);  // two bytes inside the cap, two past it: nothing is written
  EXPECT_EQ(buffer[4], 0U);
  EXPECT_EQ(buffer[5], 0U);
  EXPECT_EQ(buffer[6], 0U);
  EXPECT_EQ(buffer[7], 0U);
}

/// @test
/// Verifies moving the cursor back does not forget how far it went: the size a caller needs is the high
/// water mark.
TEST(SenCBoundedWriter, ReversingTheCursorKeepsTheHighWaterMark)
{
  uint8_t buffer[4] = {};
  sen::c::impl::BoundedWriter writer(buffer, 4U);
  std::ignore = writer.advance(4U);
  writer.reverse(2U);

  EXPECT_EQ(writer.written(), 2U);
  EXPECT_EQ(writer.needed(), 4U);
  EXPECT_FALSE(writer.overflowed());
}

//--------------------------------------------------------------------------------------------------------------
// Type descriptions
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a description is Sen's own spec in Sen's own encoding: byte for byte what Sen's writer
/// produces for the type, decodable by Sen's reader back into the spec, and for a derived class one that
/// names its parent and lists only what the class adds.
TEST_F(SenCTypes, ADescriptionIsSensOwnSpecInSensOwnEncoding)
{
  Probe& probe = probe_;
  runProbe(probe, "types.own.spec");

  ASSERT_EQ(probe.childStatus.load(), SEN_OK);
  EXPECT_EQ(probe.childBytes, sensOwnDescription(*sen_c_model::ChildBase<>::meta()));

  const sen::kernel::CustomTypeSpec child = decode(probe.childBytes);
  EXPECT_EQ(child, sen::kernel::makeCustomTypeSpec(&*sen_c_model::ChildBase<>::meta()));
  EXPECT_EQ(child.qualifiedName, "sen_c_model.Child");
  ASSERT_TRUE(std::holds_alternative<sen::kernel::ClassTypeSpec>(child.data));
  const auto& childClass = std::get<sen::kernel::ClassTypeSpec>(child.data);
  ASSERT_EQ(childClass.parents.size(), 1U);
  EXPECT_EQ(childClass.parents.front(), "sen_c_model.Plain");
  ASSERT_EQ(childClass.properties.size(), 1U);
  EXPECT_EQ(childClass.properties.front().name, "extra");

  ASSERT_EQ(probe.talkerStatus.load(), SEN_OK);
  const sen::kernel::CustomTypeSpec talker = decode(probe.talkerBytes);
  ASSERT_TRUE(std::holds_alternative<sen::kernel::ClassTypeSpec>(talker.data));
  const auto& talkerClass = std::get<sen::kernel::ClassTypeSpec>(talker.data);
  ASSERT_EQ(talkerClass.methods.size(), 1U);
  EXPECT_EQ(talkerClass.methods.front().name, "ping");
  ASSERT_EQ(talkerClass.events.size(), 1U);
  EXPECT_EQ(talkerClass.events.front().name, "pinged");

  ASSERT_EQ(probe.colourStatus.load(), SEN_OK);
  const sen::kernel::CustomTypeSpec colour = decode(probe.colourBytes);
  EXPECT_EQ(colour.qualifiedName, "sen_c_model.Colour");
  EXPECT_TRUE(std::holds_alternative<sen::kernel::EnumTypeSpec>(colour.data));
}

/// @test
/// Verifies a name the registry does not hold is refused as not found, with no size reported, so no reader
/// decodes an empty description as a type with nothing in it.
TEST_F(SenCTypes, AnUnknownNameIsNotFoundAndReportsNoSize)
{
  Probe& probe = probe_;
  runProbe(probe, "types.unknown");

  EXPECT_EQ(probe.unknownStatus.load(), SEN_E_NOT_FOUND);
  EXPECT_EQ(probe.unknownNeeded.load(), 0U);
}

/// @test
/// Verifies a buffer that is too short reports the whole size whether it held nothing or almost all of
/// it, and that a buffer of exactly that size is enough.
TEST_F(SenCTypes, AShortBufferReportsTheWholeSize)
{
  Probe& probe = probe_;
  runProbe(probe, "types.short");

  ASSERT_EQ(probe.childStatus.load(), SEN_OK);
  const size_t whole = probe.childBytes.size();
  ASSERT_GT(whole, 3U);

  EXPECT_EQ(probe.noRoomStatus.load(), SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(probe.noRoomNeeded.load(), whole);
  EXPECT_EQ(probe.straddleStatus.load(), SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(probe.straddleNeeded.load(), whole);
  EXPECT_EQ(probe.exactStatus.load(), SEN_OK);
}

/// @test
/// Verifies an object's class description with no room at all is refused and reports the whole size, as the
/// type-describe entry does.
TEST_F(SenCTypes, AClassDescriptionUnderAShortBufferReportsTheWholeSize)
{
  Probe& probe = probe_;
  runProbe(probe, "types.class.short");

  ASSERT_EQ(probe.plainClassStatus.load(), SEN_OK);
  EXPECT_EQ(probe.classNoRoomStatus.load(), SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(probe.classNoRoomNeeded.load(), probe.plainClassBytes.size());
}

/// @test
/// Verifies a call that throws inside Sen answers INTERNAL with the throw's text, hands out no handle, runs neither
/// the user's free nor the completion, and gives back everything the entry took: the held user, the pending call
/// and the record the caller would have held.
TEST_F(SenCTypes, AThrowingCallIsInternalAndHoldsNothing)
{
  Probe& probe = probe_;
  runProbe(probe, "types.call.throws");

  EXPECT_EQ(probe.throwStatus.load(), SEN_E_INTERNAL);
  EXPECT_NE(probe.throwMessage.find("threw on purpose"), std::string::npos) << probe.throwMessage;
  EXPECT_FALSE(probe.throwHandedOut.load());
  EXPECT_EQ(probe.throwFrees.load(), 0U) << "a failing entry frees nothing";
  EXPECT_EQ(probe.throwCompletions.load(), 0U);
  EXPECT_EQ(probe.heldAfterThrow, probe.heldBeforeThrow) << "held users, pending calls, detached handles";
}

/// @test
/// Verifies a registration that throws inside Sen answers INTERNAL, hands out no handle, never runs the user's free,
/// and gives back what it took: the held user, the registration and any detached handle.
TEST_F(SenCTypes, AThrowingRegistrationIsInternalAndFreesNothing)
{
  Probe& probe = probe_;
  runProbe(probe, "types.registration.throws");

  EXPECT_EQ(probe.registerStatus.load(), SEN_E_INTERNAL) << probe.registerMessage;
  EXPECT_FALSE(probe.registerHandedOut.load());
  EXPECT_EQ(probe.registerFrees.load(), 0U) << "a failing entry frees nothing";
  EXPECT_EQ(probe.heldAfterRegister, probe.heldBeforeRegister) << "held users, registrations, detached handles";
}

/// @test
/// Verifies the describe entries belong to the runner: refused as not running before run, as the wrong
/// thread from the test's thread while the component runs, and as detached once the kernel is joined.
TEST_F(SenCTypes, TheDescribeEntriesTakeTheRunnerOnly)
{
  Probe& probe = probe_;
  runProbe(probe, "types.runner");
  ASSERT_NE(probe.handle, nullptr);

  EXPECT_EQ(probe.beforeRunStatus.load(), SEN_E_STATE);

  uint8_t room[roomEnough] = {};
  size_t needed = 0U;
  EXPECT_EQ(sen_host_type_describe(hostOf(probe.handle), "sen_c_model.Plain", room, sizeof(room), &needed),
            SEN_E_WRONG_THREAD);

  stopKernel();
  EXPECT_EQ(sen_host_type_describe(hostOf(probe.handle), "sen_c_model.Plain", room, sizeof(room), &needed),
            SEN_E_DETACHED);
}

//--------------------------------------------------------------------------------------------------------------
// Objects: the class description and the by-name read
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies an object's class description is the description of its class: the same bytes the registry
/// gives for that class by name, and Sen's own.
TEST_F(SenCTypes, AnObjectsClassDescriptionIsThatOfItsClass)
{
  Probe& probe = probe_;
  runProbe(probe, "types.object.class");

  ASSERT_EQ(probe.plainClassStatus.load(), SEN_OK);
  ASSERT_EQ(probe.plainStatus.load(), SEN_OK);
  EXPECT_EQ(probe.plainClassBytes, probe.plainBytes);
  EXPECT_EQ(probe.plainClassBytes, sensOwnDescription(*sen_c_model::PlainBase::meta()));
}

/// @test
/// Verifies a by-name read writes one block as the contract lays it out, for a number and for a string: the
/// id, the value's byte count, the value in Sen's wire encoding.
TEST_F(SenCTypes, AByNameReadWritesOneBlock)
{
  Probe& probe = probe_;
  runProbe(probe, "types.block");

  ASSERT_EQ(probe.countStatus.load(), SEN_OK);
  EXPECT_EQ(probe.countBlock, block(memberId(SEN_MEMBER_PROPERTY, "count"), littleEndian(7U)));

  ASSERT_EQ(probe.labelStatus.load(), SEN_OK);
  std::vector<uint8_t> seven = littleEndian(5U);
  for (const char ch: std::string("seven"))
  {
    seven.push_back(static_cast<uint8_t>(ch));
  }
  EXPECT_EQ(probe.labelBlock, block(memberId(SEN_MEMBER_PROPERTY, "label"), seven));
}

/// @test
/// Verifies an id the object's class does not declare is refused before Sen is asked, and that a
/// parent's property is not such an id: read through a child, it is the child's too.
TEST_F(SenCTypes, AByNameReadOfAnUndeclaredPropertyIsRefusedBeforeSenIsAsked)
{
  Probe& probe = probe_;
  runProbe(probe, "types.refusal");

  EXPECT_EQ(probe.extraOnPlainStatus.load(), SEN_E_NO_SUCH_MEMBER);

  ASSERT_EQ(probe.countOnChildStatus.load(), SEN_OK);
  EXPECT_EQ(probe.countOnChildBlock, block(memberId(SEN_MEMBER_PROPERTY, "count"), littleEndian(0U)));
}

/// @test
/// Verifies a buffer cut inside the block's size slot is refused with the block's whole size, so a
/// caller that sizes its buffer from the report reads the whole block.
TEST_F(SenCTypes, AByNameReadUnderAShortBufferReportsTheBlocksSize)
{
  Probe& probe = probe_;
  runProbe(probe, "types.short.block");

  EXPECT_EQ(probe.shortBlockStatus.load(), SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(probe.shortBlockNeeded.load(), 12U);
}

/// @test
/// Verifies the object entries take the runner of the object's component: the wrong thread from here,
/// and detached once the kernel is joined and the component released the handles it holds.
TEST_F(SenCTypes, TheObjectEntriesTakeTheRunnerOnly)
{
  Probe& probe = probe_;
  runProbe(probe, "types.object.runner");
  ASSERT_NE(probe.plainRecord, nullptr);

  uint8_t room[roomEnough] = {};
  size_t needed = 0U;
  const uint32_t countId = memberId(SEN_MEMBER_PROPERTY, "count");
  EXPECT_EQ(sen_object_class_describe(probe.plainRecord->handle(), room, sizeof(room), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_object_get(probe.plainRecord->handle(), countId, room, sizeof(room), &needed), SEN_E_WRONG_THREAD);

  stopKernel();
  EXPECT_EQ(sen_object_class_describe(probe.plainRecord->handle(), room, sizeof(room), &needed), SEN_E_DETACHED);
  EXPECT_EQ(sen_object_get(probe.plainRecord->handle(), countId, room, sizeof(room), &needed), SEN_E_DETACHED);
}

}  // namespace
