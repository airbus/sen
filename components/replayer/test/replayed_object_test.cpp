// === replayed_object_test.cpp ========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "replayed_object.h"
#include "replayed_object_proxy.h"
#include "replayer_test_helpers.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/sequence_traits.h"
#include "sen/core/meta/time_types.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/native_object.h"
#include "sen/core/obj/object_filter.h"
#include "sen/core/obj/object_provider.h"
#include "sen/db/creation.h"
#include "sen/db/event.h"
#include "sen/db/input.h"
#include "sen/db/keyframe.h"
#include "sen/db/output.h"
#include "sen/db/property_change.h"
#include "sen/db/snapshot.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "stl/replay_test_class.stl.h"
#include "stl/sen/db/basic_types.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace replayer::test
{

class TestReplayedObject final: public sen::components::replayer::ReplayedObject
{
public:
  SEN_NOCOPY_NOMOVE(TestReplayedObject)
  using ReplayedObject::ReplayedObject;
  ~TestReplayedObject() override = default;

  using ReplayedObject::commit;
  using ReplayedObject::senImplComputeMaxReliableSerializedPropertySizeImpl;
  using ReplayedObject::senImplGetFieldValueGetter;
  using ReplayedObject::senImplRemoveTypedConnection;
  using ReplayedObject::senImplStreamCall;
  using ReplayedObject::senImplVariantCall;
  using ReplayedObject::senImplWriteAllPropertiesToStream;
  using ReplayedObject::senImplWriteChangedPropertiesToStream;
  using ReplayedObject::senImplWriteDynamicPropertiesToStream;
  using ReplayedObject::senImplWriteStaticPropertiesToStream;
};

class TestReplayedObjectProxy final: public sen::components::replayer::ReplayedObjectProxy
{
public:
  SEN_NOCOPY_NOMOVE(TestReplayedObjectProxy)
  TestReplayedObjectProxy(sen::components::replayer::ReplayedObject* owner, std::string_view localPrefix)
    : ReplayedObjectProxy(owner, localPrefix)
  {
    eventQueue_.enable();

    for (const auto& prop: owner->getAllProps())
    {
      guards.push_back(onPropertyChangedUntyped(
        prop.get(),
        sen::EventCallback<sen::VarList>(&eventQueue_,
                                         [this, id = prop->getId()](const sen::EventInfo&, const sen::VarList&)
                                         { emittedEvents.push_back(id); })));
    }
  }

  ~TestReplayedObjectProxy() override = default;

  using ReplayedObjectProxy::drainInputsImpl;
  using ReplayedObjectProxy::senImplGetPropertyImpl;
  using ReplayedObjectProxy::senImplRemoveTypedConnection;
  using ReplayedObjectProxy::senImplWriteAllPropertiesToStream;
  using ReplayedObjectProxy::senImplWriteDynamicPropertiesToStream;
  using ReplayedObjectProxy::senImplWriteStaticPropertiesToStream;

  void executeCallbacks()
  {
    while (eventQueue_.executeAll())
    {
    }
  }
  // intercept events for validation
  std::vector<sen::MemberHash> emittedEvents;  // NOLINT(misc-non-private-member-variables-in-classes)
  std::vector<sen::ConnectionGuard> guards;    // NOLINT(misc-non-private-member-variables-in-classes)

private:
  sen::impl::WorkQueue eventQueue_ {256U, false};
};

[[nodiscard]] const sen::Property* findPropertyByName(const TestReplayedObject& obj, std::string_view propertyName)
{
  const auto* property = obj.getClass().type()->searchPropertyByName(std::string(propertyName));
  if (!property)
  {
    throw std::runtime_error("findPropertyByName: property not found");
  }
  return property;
}

[[nodiscard]] const sen::Event* findEventByName(const TestReplayedObject& obj, std::string_view eventName)
{
  const auto* event = obj.getClass().type()->searchEventByName(std::string(eventName));
  if (!event)
  {
    throw std::runtime_error("findEventByName: event not found");
  }
  return event;
}

void executeQueue(sen::impl::WorkQueue& queue)
{
  while (queue.executeAll())
  {
  }
}

void executeObjectQueue(sen::NativeObject* object)
{
  auto* queue = sen::impl::getWorkQueue(object);
  if (!queue)
  {
    throw std::runtime_error("executeObjectQueue: object queue is null");
  }
  queue->enable();
  executeQueue(*queue);
}

[[nodiscard]] std::shared_ptr<TestReplayedObject> makeObject(const sen::db::Snapshot& snapshot,
                                                             sen::TimeStamp timeStamp)
{
  return std::make_shared<TestReplayedObject>(snapshot, timeStamp);
}

template <typename T>
void injectFlushCommit(TestReplayedObject& object, sen::TimeStamp timeStamp, const T& entry)
{
  object.inject(timeStamp, entry);
  object.flushPendingChanges(timeStamp);
  object.commit(timeStamp);
}

void flushCommit(TestReplayedObject& object, sen::TimeStamp timeStamp)
{
  object.flushPendingChanges(timeStamp);
  object.commit(timeStamp);
}

/// The confirmed changes that the object writes for other processes after its last commit.
[[nodiscard]] std::vector<uint8_t> confirmedChangesOf(TestReplayedObject& object)
{
  std::vector<uint8_t> result;
  sen::ResizableBufferWriter writer(result);
  sen::OutputStream out(writer);
  object.senImplWriteChangedPropertiesToStream(out, {}, {});
  return result;
}

class TestObjectFilter final: public sen::ObjectFilter
{
public:
  using ObjectFilter::evaluate;
  using ObjectFilter::ObjectFilter;
};

class PresenceListener final: public sen::ObjectProviderListener
{
public:
  void onObjectsAdded(const sen::ObjectAdditionList& /*additions*/) override { present = true; }
  void onObjectsRemoved(const sen::ObjectRemovalList& /*removals*/) override { present = false; }

  bool present = false;  // NOLINT(misc-non-private-member-variables-in-classes)
};

/// A query over one object, which stays open and is evaluated as after each commit.
class OpenQuery
{
public:
  SEN_NOCOPY_NOMOVE(OpenQuery)

  OpenQuery(const std::shared_ptr<TestReplayedObject>& object, const std::string& condition)
  {
    filter_.addSubscriber(
      sen::Interest::make("SELECT * FROM local.test WHERE " + condition, sen::CustomTypeRegistry()), &listener_, false);
    objects_.newObjects[object->getId()] = object;
    objects_.currentObjects[object->getId()] = object;
  }

  ~OpenQuery() = default;

  [[nodiscard]] bool findsTheObject()
  {
    filter_.evaluate(objects_);
    objects_.newObjects.clear();
    return listener_.present;
  }

private:
  TestObjectFilter filter_ {sen::ObjectOwnerId {1U}};
  PresenceListener listener_;
  TestObjectFilter::ObjectSet objects_;
};

struct ReplayedObjectSetup
{
  TempDir tempDir;                                  // NOLINT(misc-non-private-member-variables-in-classes)
  std::shared_ptr<DummyReplayObjImpl> object;       // NOLINT(misc-non-private-member-variables-in-classes)
  sen::kernel::TestComponent component;             // NOLINT(misc-non-private-member-variables-in-classes)
  std::unique_ptr<sen::kernel::TestKernel> kernel;  // NOLINT(misc-non-private-member-variables-in-classes)
  std::unique_ptr<sen::db::Input> input;            // NOLINT(misc-non-private-member-variables-in-classes)
  std::filesystem::path archivePath;                // NOLINT(misc-non-private-member-variables-in-classes)

  template <typename Writer>
  void writePropertyChange(sen::db::Output& output,
                           sen::TimeStamp timeStamp,
                           std::string_view propertyName,
                           Writer&& writer)
  {
    const auto* property = object->getClass().type()->searchPropertyByName(std::string(propertyName));
    if (!property)
    {
      throw std::runtime_error("writePropertyChange: property not found");
    }

    ::sen::kernel::Buffer buffer;
    sen::ResizableBufferWriter bufferWriter(buffer);
    sen::OutputStream out(bufferWriter);
    writer(out);
    output.propertyChange(timeStamp, object->getId(), property->getId(), std::move(buffer));
  }

  template <typename Writer>
  void writeEvent(sen::db::Output& output, sen::TimeStamp timeStamp, std::string_view eventName, Writer&& writer)
  {
    const auto* event = object->getClass().type()->searchEventByName(std::string(eventName));
    if (!event)
    {
      throw std::runtime_error("writeEvent: event not found");
    }

    ::sen::kernel::Buffer buffer;
    sen::ResizableBufferWriter bufferWriter(buffer);
    sen::OutputStream out(bufferWriter);
    writer(out);
    output.event(timeStamp, object->getId(), event->getId(), std::move(buffer));
  }

  ReplayedObjectSetup()
  {
    // register an object
    object = std::make_shared<DummyReplayObjImpl>("dummyObj", sen::VarMap {});
    component.onInit(
      [this](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        auto source = api.getSource("local.test");
        source->add(object);
        return sen::kernel::done();
      });
    component.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });
    kernel = std::make_unique<sen::kernel::TestKernel>(&component);
    kernel->step();

    // write archive to disk
    archivePath = makeArchivePath("replayed_obj_test", tempDir);
    auto settings = makeArchiveSettings("replayed_obj_test", tempDir);

    {
      sen::db::Output output(std::move(settings), []() {});

      auto info = makeObjectInfo(object);
      output.creation(kernel->getTime(), info, true);

      kernel->step();
      const auto entryTime = kernel->getTime();

      writePropertyChange(output,
                          entryTime,
                          "testProp",
                          [](sen::OutputStream& out) { sen::SerializationTraits<float64_t>::write(out, 12.3); });
      writePropertyChange(
        output, entryTime, "uniProp", [](sen::OutputStream& out) { sen::SerializationTraits<int32_t>::write(out, 1); });
      writePropertyChange(output,
                          entryTime,
                          "multiProp",
                          [](sen::OutputStream& out) { sen::SerializationTraits<int32_t>::write(out, 2); });
      writePropertyChange(output,
                          entryTime,
                          "enumProp",
                          [](sen::OutputStream& out) { sen::SerializationTraits<uint32_t>::write(out, 1U); });
      writePropertyChange(output,
                          entryTime,
                          "distProp",
                          [](sen::OutputStream& out) { sen::SerializationTraits<float32_t>::write(out, 2.5F); });
      writePropertyChange(output,
                          entryTime,
                          "seqProp",
                          [](sen::OutputStream& out)
                          {
                            std::vector<int32_t> values {1, 2, 3};
                            sen::SequenceTraitsBase<std::vector<int32_t>>::write(out, values);
                          });
      writePropertyChange(output, entryTime, "emptyStructProp", [](sen::OutputStream& out) { out.writeUInt8(0U); });
      writePropertyChange(output,
                          entryTime,
                          "durProp",
                          [](sen::OutputStream& out)
                          {
                            const sen::Duration value(std::chrono::milliseconds(1500));
                            sen::SerializationTraits<sen::Duration>::write(out, value);
                          });
      writePropertyChange(output,
                          entryTime,
                          "structProp",
                          [](sen::OutputStream& out)
                          {
                            const replayer_test::TestStruct value {7, {8}};
                            sen::SerializationTraits<replayer_test::TestStruct>::write(out, value);
                          });
      writePropertyChange(output,
                          entryTime,
                          "variantProp",
                          [](sen::OutputStream& out)
                          {
                            const replayer_test::TestVariant value {std::string("changed")};
                            sen::SerializationTraits<replayer_test::TestVariant>::write(out, value);
                          });
      writePropertyChange(output,
                          entryTime,
                          "maybeProp",
                          [](sen::OutputStream& out)
                          {
                            const replayer_test::MaybeI32 value {9};
                            sen::SerializationTraits<replayer_test::MaybeI32>::write(out, value);
                          });

      writeEvent(output,
                 entryTime,
                 "testEvent",
                 [](sen::OutputStream& out)
                 {
                   sen::SerializationTraits<int32_t>::write(out, 99);
                   sen::SerializationTraits<std::string>::write(out, "hello");
                 });

      kernel->step();
      output.keyframe(kernel->getTime(), {info});
    }

    // open the archive for reading
    input = std::make_unique<sen::db::Input>(archivePath.string(), kernel->getTypes());
  }

  [[nodiscard]] sen::db::Snapshot findCreationSnapshot() const
  {
    auto cursor = input->begin();
    while (!cursor.atEnd())
    {
      ++cursor;
      if (cursor.atEnd())
      {
        break;
      }

      const auto& entry = cursor.get();
      if (std::holds_alternative<sen::db::Creation>(entry.payload))
      {
        return std::get<sen::db::Creation>(entry.payload).getSnapshot();
      }
    }
    throw std::runtime_error("no Creation entry found in the archive");
  }

  [[nodiscard]] sen::db::PropertyChange findPropertyChange() const { return findPropertyChangeNamed("testProp"); }

  [[nodiscard]] sen::db::PropertyChange findPropertyChangeNamed(const std::string& name) const
  {
    auto cursor = input->begin();
    while (!cursor.atEnd())
    {
      if (std::holds_alternative<sen::db::PropertyChange>(cursor.get().payload))
      {
        const auto& pc = std::get<sen::db::PropertyChange>(cursor.get().payload);
        if (pc.getProperty()->getName() == name)
        {
          return pc;
        }
      }
      ++cursor;
    }
    throw std::runtime_error("no PropertyChange entry found in the archive");
  }

  [[nodiscard]] sen::db::Event findEvent() const
  {
    auto cursor = input->begin();
    while (!cursor.atEnd())
    {
      if (std::holds_alternative<sen::db::Event>(cursor.get().payload))
      {
        return std::get<sen::db::Event>(cursor.get().payload);
      }
      ++cursor;
    }
    throw std::runtime_error("no Event entry found in the archive");
  }

  [[nodiscard]] sen::db::Snapshot findKeyframeSnapshot() const
  {
    auto cursor = input->begin();
    while (!cursor.atEnd())
    {
      ++cursor;
      if (cursor.atEnd())
      {
        break;
      }

      if (const auto& entry = cursor.get(); std::holds_alternative<sen::db::Keyframe>(entry.payload))
      {
        if (const auto& kf = std::get<sen::db::Keyframe>(entry.payload); !kf.getSnapshots().empty())
        {
          return kf.getSnapshots()[0];
        }
      }
    }
    throw std::runtime_error("no Keyframe with snapshots found in the archive");
  }
};

/// @test
/// Builds a replayed object from a creation snapshot carrying the recorded name, class, and
/// property values, with the construction time stamped as both the commit time and the
/// per-property time.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, ConstructionFromSnapshotSetsName)
{
  ReplayedObjectSetup setup;
  auto snapshot = setup.findCreationSnapshot();
  const auto t0 = makeTime(3);
  auto obj = makeObject(snapshot, t0);

  EXPECT_EQ(obj->getName(), "dummyObj");
  ASSERT_NE(obj->getClass().type(), nullptr);
  EXPECT_EQ(obj->getClass().type()->getQualifiedName(), snapshot.getType().type()->getQualifiedName());
  EXPECT_EQ(obj->getLastCommitTime(), t0);
  EXPECT_FALSE(obj->getAllProps().empty());

  const auto* prop = findPropertyByName(*obj, "testProp");
  EXPECT_FALSE(obj->getPropertyUntyped(prop).isEmpty());
  EXPECT_EQ(obj->getPropertyLastTime(prop), t0);
}

/// @test
/// Keeps an injected property change invisible until flushPendingChanges and commit apply it,
/// after which the recorded 12.3 is readable and the commit and per-property times advance
/// with each applied entry.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, FlushAndCommitAppliesPropertyChange)
{
  ReplayedObjectSetup setup;
  auto creationSnapshot = setup.findCreationSnapshot();
  auto keyframeSnapshot = setup.findKeyframeSnapshot();
  const auto t0 = makeTime(1);
  auto obj = makeObject(creationSnapshot, t0);
  const auto* prop = findPropertyByName(*obj, "testProp");
  auto originalValue = obj->getPropertyUntyped(prop).getCopyAs<float64_t>();

  auto propChange = setup.findPropertyChange();
  const auto t1 = makeTime(5);
  obj->inject(t1, propChange);
  EXPECT_EQ(obj->getPropertyUntyped(prop).getCopyAs<float64_t>(), originalValue);

  flushCommit(*obj, t1);
  EXPECT_DOUBLE_EQ(obj->getPropertyUntyped(prop).getCopyAs<float64_t>(), 12.3);
  EXPECT_EQ(obj->getPropertyLastTime(prop), t1);

  const auto t2 = makeTime(9);
  injectFlushCommit(*obj, t2, keyframeSnapshot);
  EXPECT_EQ(obj->getLastCommitTime(), t2);

  const auto t3 = makeTime(12);
  injectFlushCommit(*obj, t3, propChange);
  EXPECT_EQ(obj->getLastCommitTime(), t3);
  EXPECT_EQ(obj->getPropertyLastTime(prop), t3);
  EXPECT_DOUBLE_EQ(obj->getPropertyUntyped(prop).getCopyAs<float64_t>(), 12.3);
}

/// @test
/// Applies a keyframe whose property value differs from the current one at the same serialized
/// size, as a seek does once a property change has been replayed.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, KeyframeAppliesSameSizedPropertyValue)
{
  ReplayedObjectSetup setup;
  auto creationSnapshot = setup.findCreationSnapshot();
  auto keyframeSnapshot = setup.findKeyframeSnapshot();
  const auto t0 = makeTime(1);
  auto obj = makeObject(creationSnapshot, t0);
  const auto* prop = findPropertyByName(*obj, "testProp");

  // the keyframe carries the recorded value; the property change below moves away from it
  const auto recordedValue = obj->getPropertyUntyped(prop).getCopyAs<float64_t>();
  ASSERT_NE(recordedValue, 12.3);

  const auto t1 = makeTime(5);
  injectFlushCommit(*obj, t1, setup.findPropertyChange());
  ASSERT_DOUBLE_EQ(obj->getPropertyUntyped(prop).getCopyAs<float64_t>(), 12.3);

  const auto t2 = makeTime(9);
  injectFlushCommit(*obj, t2, keyframeSnapshot);
  EXPECT_DOUBLE_EQ(obj->getPropertyUntyped(prop).getCopyAs<float64_t>(), recordedValue);
  EXPECT_EQ(obj->getPropertyLastTime(prop), t2);
}

/// @test
/// Throws a logic error when removing a typed connection on a replayed object, and raises
/// from the next-value property getter and setter as well.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, RemoveTypedConnectionThrowsLogicError)
{
  ReplayedObjectSetup setup;
  auto snapshot = setup.findCreationSnapshot();
  auto obj = makeObject(snapshot, makeTime(1));
  const auto* prop = findPropertyByName(*obj, "testProp");

  EXPECT_THROW(obj->senImplRemoveTypedConnection(sen::ConnId {1}), std::logic_error);
  EXPECT_ANY_THROW(std::ignore = obj->getNextPropertyUntyped(prop));
  EXPECT_ANY_THROW(obj->setNextPropertyUntyped(prop, sen::Var(1.0)));
}

/// @test
/// Serializes a replayed object's state, the all-properties and dynamic streams come out
/// non-empty while the static stream stays empty, injected property changes apply and reach
/// at least one changed-properties destination, and an injected event drains through the work
/// queue.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, SerializesStateAndProcessesInjectedChanges)
{
  ReplayedObjectSetup setup;
  auto snapshot = setup.findCreationSnapshot();
  const auto t0 = makeTime(1);
  auto obj = makeObject(snapshot, t0);

  {
    ::sen::kernel::Buffer allBuffer;
    sen::ResizableBufferWriter writer(allBuffer);
    sen::OutputStream out(writer);
    obj->senImplWriteAllPropertiesToStream(out);
    EXPECT_FALSE(allBuffer.empty());
  }
  {
    ::sen::kernel::Buffer staticBuffer;
    sen::ResizableBufferWriter writer(staticBuffer);
    sen::OutputStream out(writer);
    obj->senImplWriteStaticPropertiesToStream(out);
    EXPECT_TRUE(staticBuffer.empty());
  }
  {
    ::sen::kernel::Buffer dynamicBuffer;
    sen::ResizableBufferWriter writer(dynamicBuffer);
    sen::OutputStream out(writer);
    obj->senImplWriteDynamicPropertiesToStream(out);
    EXPECT_FALSE(dynamicBuffer.empty());
  }

  auto propChange = setup.findPropertyChangeNamed("testProp");
  const auto t1 = makeTime(4);
  injectFlushCommit(*obj, t1, propChange);
  auto* prop = findPropertyByName(*obj, "testProp");
  EXPECT_DOUBLE_EQ(obj->getPropertyUntyped(prop).getCopyAs<float64_t>(), 12.3);

  // Fresh object to isolate serialization state.
  auto serializationObj = makeObject(snapshot, t0);

  auto uniChange = setup.findPropertyChangeNamed("uniProp");
  auto multiChange = setup.findPropertyChangeNamed("multiProp");
  serializationObj->inject(t1, propChange);
  serializationObj->inject(t1, uniChange);
  serializationObj->inject(t1, multiChange);
  serializationObj->flushPendingChanges(t1);

  auto maxSize = serializationObj->senImplComputeMaxReliableSerializedPropertySizeImpl();
  EXPECT_GE(maxSize, 0U);

  auto pool = sen::FixedMemoryBlockPool<1024>::make();
  auto uniBlock = pool->getBlockPtr();
  auto multiBlock = pool->getBlockPtr();
  uint32_t uniCalls = 0;
  uint32_t multiCalls = 0;
  auto uniProvider = [&](std::size_t size)
  {
    ++uniCalls;
    uniBlock->resize(size);
    return sen::ResizableBufferWriter<sen::FixedMemoryBlock>(*uniBlock);
  };
  auto multiProvider = [&](std::size_t size)
  {
    ++multiCalls;
    multiBlock->resize(size);
    return sen::ResizableBufferWriter<sen::FixedMemoryBlock>(*multiBlock);
  };

  std::vector<uint8_t> confirmedBuf;
  sen::ResizableBufferWriter confirmedWriter(confirmedBuf);
  sen::OutputStream confirmedOut(confirmedWriter);
  serializationObj->senImplWriteChangedPropertiesToStream(confirmedOut, uniProvider, multiProvider);

  const auto serializedDestinations = uniCalls + multiCalls + static_cast<uint32_t>(!confirmedBuf.empty());
  EXPECT_GE(serializedDestinations, 1U);

  auto* objQueue = sen::impl::getWorkQueue(obj.get());
  ASSERT_NE(objQueue, nullptr);
  objQueue->enable();

  auto evt = setup.findEvent();
  const auto t2 = makeTime(7);
  obj->inject(t2, evt);
  obj->flushPendingChanges(t2);
  executeQueue(*objQueue);
  objQueue->clear();
  objQueue->disable();
}

/// @test
/// A replayed change goes to other processes in the cycle of its commit and in no later one.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, AChangeIsWrittenInTheCycleOfItsCommitAlone)
{
  ReplayedObjectSetup setup;
  auto obj = makeObject(setup.findCreationSnapshot(), makeTime(1));

  injectFlushCommit(*obj, makeTime(5), setup.findPropertyChange());
  EXPECT_FALSE(confirmedChangesOf(*obj).empty());

  obj->commit(makeTime(6));
  EXPECT_TRUE(confirmedChangesOf(*obj).empty());
}

/// @test
/// A change that a snapshot undoes before the commit leaves nothing to send, also where the property
/// was committed in the cycle before.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, AnUndoneChangeLeavesNothingToSend)
{
  ReplayedObjectSetup setup;
  auto obj = makeObject(setup.findCreationSnapshot(), makeTime(1));
  const auto getter = obj->senImplGetFieldValueGetter(setup.findPropertyChange().getProperty()->getId(), {});

  injectFlushCommit(*obj, makeTime(5), setup.findPropertyChange());
  injectFlushCommit(*obj, makeTime(9), setup.findKeyframeSnapshot());
  ASSERT_TRUE(getter.flags->changedInLastCycle());

  obj->inject(makeTime(12), setup.findPropertyChange());
  obj->flushPendingChanges(makeTime(12));
  injectFlushCommit(*obj, makeTime(13), setup.findKeyframeSnapshot());

  EXPECT_FALSE(getter.flags->changedInLastCycle());
  EXPECT_TRUE(confirmedChangesOf(*obj).empty());
}

/// @test
/// Invokes a property getter through both the stream and variant call paths, each callback
/// fires and the variant result is non-empty, while an unknown method id makes either path
/// throw.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, StreamCallToGetterSucceeds)
{
  ReplayedObjectSetup setup;
  auto snapshot = setup.findCreationSnapshot();
  auto obj = makeObject(snapshot, makeTime(1));
  const auto* prop = findPropertyByName(*obj, "testProp");
  const auto methodId = prop->getGetterMethod().getId();

  std::vector<uint8_t> emptyBuf;
  sen::InputStream in(emptyBuf);

  bool streamCallbackInvoked = false;
  obj->senImplStreamCall(methodId,
                         in,
                         [&streamCallbackInvoked](sen::StreamCall&& streamWriter)
                         {
                           ::sen::kernel::Buffer resultBuf;
                           sen::ResizableBufferWriter writer(resultBuf);
                           sen::OutputStream out(writer);
                           streamWriter(out);
                           streamCallbackInvoked = true;
                         });
  EXPECT_TRUE(streamCallbackInvoked);

  bool variantCallbackInvoked = false;
  sen::Var result;
  obj->senImplVariantCall(methodId,
                          sen::VarList {},
                          [&variantCallbackInvoked, &result](sen::VariantCall&& variantWriter)
                          {
                            variantWriter(result);
                            variantCallbackInvoked = true;
                          });
  EXPECT_TRUE(variantCallbackInvoked);
  EXPECT_FALSE(result.isEmpty());

  sen::MemberHash wrongStreamId(1234);
  sen::MemberHash wrongVariantId(4321);
  EXPECT_ANY_THROW(obj->senImplStreamCall(wrongStreamId, in, [](sen::StreamCall&&) {}));
  EXPECT_ANY_THROW(obj->senImplVariantCall(wrongVariantId, sen::VarList {}, [](sen::VariantCall&&) {}));
}

/// @test
/// Resolves a field value getter for every supported scalar, string, and time property and
/// for nested struct and variant paths, accepts enum and distribution properties resolving
/// or throwing, while sequence properties and out-of-range struct or variant paths all throw.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, FieldGetterHandlesSupportedAndInvalidPaths)
{
  ReplayedObjectSetup setup;
  auto snapshot = setup.findKeyframeSnapshot();
  auto obj = makeObject(snapshot, makeTime(1));

  auto expectFieldGetterWorks =
    [&](const std::string& name, std::vector<uint16_t> path = {}, bool runtimeErrorIsExpected = false)
  {
    const auto* property = obj->getClass().type()->searchPropertyByName(name);
    ASSERT_NE(property, nullptr);
    try
    {
      auto result = obj->senImplGetFieldValueGetter(property->getId(), sen::Span<uint16_t>(path.data(), path.size()));
      EXPECT_TRUE(result.getterFunc != nullptr);
    }
    catch (const std::runtime_error& err)
    {
      if (runtimeErrorIsExpected)
      {
        SUCCEED();
      }
      else
      {
        ADD_FAILURE() << "Unexpected runtime_error in expectFieldGetterWorks(" << name << "): " << err.what();
      }
    }
  };

  expectFieldGetterWorks("bProp");
  expectFieldGetterWorks("u8Prop");
  expectFieldGetterWorks("i16Prop");
  expectFieldGetterWorks("u16Prop");
  expectFieldGetterWorks("i32Prop");
  expectFieldGetterWorks("u32Prop");
  expectFieldGetterWorks("i64Prop");
  expectFieldGetterWorks("u64Prop");
  expectFieldGetterWorks("f32Prop");
  expectFieldGetterWorks("testProp");
  expectFieldGetterWorks("strProp");
  expectFieldGetterWorks("durProp");
  expectFieldGetterWorks("timeProp");
  expectFieldGetterWorks("enumProp", {}, true);
  expectFieldGetterWorks("distProp", {}, true);
  expectFieldGetterWorks("structProp", {0});
  expectFieldGetterWorks("structProp", {1, 0});

  const auto* variantProp = findPropertyByName(*obj, "variantProp");
  auto canReadVariantField = [&](uint16_t index)
  {
    std::vector<uint16_t> path {index};
    try
    {
      auto result =
        obj->senImplGetFieldValueGetter(variantProp->getId(), sen::Span<uint16_t>(path.data(), path.size()));
      return result.getterFunc != nullptr;
    }
    catch (...)
    {
      return false;
    }
  };
  EXPECT_TRUE(canReadVariantField(0) || canReadVariantField(1));

  EXPECT_ANY_THROW(static_cast<void>(
    obj->senImplGetFieldValueGetter(findPropertyByName(*obj, "seqProp")->getId(), sen::Span<uint16_t>())));

  std::vector<uint16_t> badStructPath {99U};
  EXPECT_ANY_THROW(static_cast<void>(obj->senImplGetFieldValueGetter(
    findPropertyByName(*obj, "structProp")->getId(), sen::Span<uint16_t>(badStructPath.data(), badStructPath.size()))));

  std::vector<uint16_t> badVariantPath {99U};
  EXPECT_ANY_THROW(static_cast<void>(
    obj->senImplGetFieldValueGetter(findPropertyByName(*obj, "variantProp")->getId(),
                                    sen::Span<uint16_t>(badVariantPath.data(), badVariantPath.size()))));

  std::vector<uint16_t> emptyStructPath {0U};
  EXPECT_ANY_THROW(static_cast<void>(
    obj->senImplGetFieldValueGetter(findPropertyByName(*obj, "emptyStructProp")->getId(),
                                    sen::Span<uint16_t>(emptyStructPath.data(), emptyStructPath.size()))));
}

/// @test
/// An open query finds a replayed object once a change makes its value match and lets go of it once
/// a change makes it cease to, also when an earlier snapshot brings the first value back.
/// @requirements(SEN-363, SEN-364)
TEST(ReplayedObjectTest, QueriesFollowAReplayedValue)
{
  ReplayedObjectSetup setup;
  auto obj = makeObject(setup.findCreationSnapshot(), makeTime(1));
  OpenQuery begins(obj, "testProp > 12");
  OpenQuery ceases(obj, "testProp < 12");
  EXPECT_FALSE(begins.findsTheObject());
  EXPECT_TRUE(ceases.findsTheObject());

  injectFlushCommit(*obj, makeTime(5), setup.findPropertyChange());
  EXPECT_TRUE(begins.findsTheObject());
  EXPECT_FALSE(ceases.findsTheObject());

  injectFlushCommit(*obj, makeTime(9), setup.findKeyframeSnapshot());
  EXPECT_FALSE(begins.findsTheObject());
  EXPECT_TRUE(ceases.findsTheObject());
}

/// @test
/// A query reads the fields of a replayed struct, the alternative that a variant holds and the value
/// of an optional. What the variant or the optional does not hold matches nothing.
/// @requirements(SEN-363, SEN-364)
TEST(ReplayedObjectTest, QueriesReadAStructAVariantAndAnOptional)
{
  ReplayedObjectSetup setup;
  auto obj = makeObject(setup.findCreationSnapshot(), makeTime(1));
  OpenQuery fields(obj, "structProp.f1 = 7 AND structProp.f2.val = 8");
  OpenQuery number(obj, "variantProp.i32 = 0");
  OpenQuery text(obj, R"(variantProp.string = "changed")");
  OpenQuery maybe(obj, "maybeProp = 9");
  EXPECT_FALSE(fields.findsTheObject());
  EXPECT_TRUE(number.findsTheObject());
  EXPECT_FALSE(text.findsTheObject());
  EXPECT_FALSE(maybe.findsTheObject());

  const auto changeTime = makeTime(5);
  for (const std::string name: {"structProp", "variantProp", "maybeProp"})
  {
    obj->inject(changeTime, setup.findPropertyChangeNamed(name));
  }
  flushCommit(*obj, changeTime);

  EXPECT_TRUE(fields.findsTheObject());
  EXPECT_FALSE(number.findsTheObject());
  EXPECT_TRUE(text.findsTheObject());
  EXPECT_TRUE(maybe.findsTheObject());
}

/// @test
/// A query compares a property that is an enumeration by its name and a field that is one by its number, as it does a
/// live object's.
/// @requirements(SEN-363, SEN-364)
TEST(ReplayedObjectTest, QueriesReadAnEnumerationByItsName)
{
  ReplayedObjectSetup setup;
  auto obj = makeObject(setup.findCreationSnapshot(), makeTime(1));
  OpenQuery before(obj, R"(enumProp = "e0")");
  OpenQuery after(obj, R"(enumProp IN ("e1", "other"))");
  EXPECT_TRUE(before.findsTheObject());
  EXPECT_FALSE(after.findsTheObject());

  injectFlushCommit(*obj, makeTime(5), setup.findPropertyChangeNamed("enumProp"));
  EXPECT_FALSE(before.findsTheObject());
  EXPECT_TRUE(after.findsTheObject());

  EXPECT_TRUE(OpenQuery(obj, "markedProp.mark = 0").findsTheObject());
  EXPECT_FALSE(OpenQuery(obj, "markedProp.mark = 1").findsTheObject());
}

/// @test
/// A query that names a struct or a variant without a field of it does not find a replayed object.
/// @requirements(SEN-363, SEN-364)
TEST(ReplayedObjectTest, QueriesRefuseAWholeStructAndAWholeVariant)
{
  ReplayedObjectSetup setup;
  auto obj = makeObject(setup.findCreationSnapshot(), makeTime(1));

  EXPECT_FALSE(OpenQuery(obj, "structProp = 0").findsTheObject());
  EXPECT_FALSE(OpenQuery(obj, "variantProp = 0").findsTheObject());
}

/// @test
/// A query compares a duration of a replayed object in seconds, as it does a live object's.
/// @requirements(SEN-363, SEN-364)
TEST(ReplayedObjectTest, QueriesCompareADurationInSeconds)
{
  ReplayedObjectSetup setup;
  auto obj = makeObject(setup.findCreationSnapshot(), makeTime(1));
  injectFlushCommit(*obj, makeTime(5), setup.findPropertyChangeNamed("durProp"));

  EXPECT_TRUE(OpenQuery(obj, "durProp > 1 AND durProp < 2").findsTheObject());
  EXPECT_FALSE(OpenQuery(obj, "durProp > 2").findsTheObject());
}

/// @test
/// Mirrors the owner's committed property values through the proxy, a drain after a committed
/// change fires exactly one change callback for that property and a repeated drain fires
/// none, while the proxy's native write and connection operations throw logic errors.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, ProxyDrainInputsDetectsChanges)
{
  ReplayedObjectSetup setup;
  auto snapshot = setup.findCreationSnapshot();
  const auto t0 = makeTime(1);
  auto obj = makeObject(snapshot, t0);
  TestReplayedObjectProxy proxy(obj.get(), "local");

  const auto* prop = findPropertyByName(*obj, "testProp");
  auto val = proxy.senImplGetPropertyImpl(prop->getId());
  EXPECT_FALSE(val.isEmpty());
  EXPECT_EQ(val.getCopyAs<float64_t>(), obj->getPropertyUntyped(prop).getCopyAs<float64_t>());

  proxy.drainInputsImpl(t0);
  proxy.executeCallbacks();
  EXPECT_TRUE(proxy.emittedEvents.empty());

  auto propChange = setup.findPropertyChangeNamed("testProp");
  const auto t1 = makeTime(5);
  injectFlushCommit(*obj, t1, propChange);

  proxy.drainInputsImpl(t1);
  proxy.executeCallbacks();
  ASSERT_EQ(proxy.emittedEvents.size(), 1);
  EXPECT_EQ(proxy.emittedEvents.front(), prop->getId());

  proxy.emittedEvents.clear();
  proxy.drainInputsImpl(t1);
  proxy.executeCallbacks();
  EXPECT_TRUE(proxy.emittedEvents.empty());

  std::vector<uint8_t> buf;
  sen::ResizableBufferWriter writer(buf);
  sen::OutputStream out(writer);
  EXPECT_THROW(proxy.senImplWriteAllPropertiesToStream(out), std::logic_error);
  EXPECT_THROW(proxy.senImplWriteStaticPropertiesToStream(out), std::logic_error);
  EXPECT_THROW(proxy.senImplWriteDynamicPropertiesToStream(out), std::logic_error);
  EXPECT_THROW(proxy.senImplRemoveTypedConnection(sen::ConnId {1}), std::logic_error);
}

/// @test
/// A drain after a committed replayed change fires one callback, and a drain with no new commit fires none.
/// @requirements(SEN-364)
TEST(ReplayedObjectTest, ProxyDrainInputsSeesReplayedChange)
{
  ReplayedObjectSetup setup;
  auto snapshot = setup.findCreationSnapshot();
  const auto t0 = makeTime(1);
  auto obj = makeObject(snapshot, t0);
  TestReplayedObjectProxy proxy(obj.get(), "local");
  const auto* prop = findPropertyByName(*obj, "testProp");

  proxy.drainInputs();
  proxy.executeCallbacks();
  EXPECT_TRUE(proxy.emittedEvents.empty());

  auto propChange = setup.findPropertyChangeNamed("testProp");
  const auto t1 = makeTime(5);
  injectFlushCommit(*obj, t1, propChange);

  proxy.drainInputs();
  proxy.executeCallbacks();
  ASSERT_EQ(proxy.emittedEvents.size(), 1);
  EXPECT_EQ(proxy.emittedEvents.front(), prop->getId());

  proxy.emittedEvents.clear();
  proxy.drainInputs();
  proxy.executeCallbacks();
  EXPECT_TRUE(proxy.emittedEvents.empty());
}

}  // namespace replayer::test
