// === event_buffer_test.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "../support/reader_writer.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/detail/event_buffer.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/object.h"

// generated code
#include "stl/example_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <string>
#include <tuple>
#include <utility>

namespace example_class
{

class ExampleClassImpl2 final: public ExampleClassBase
{
public:
  SEN_NOCOPY_NOMOVE(ExampleClassImpl2)

public:
  using ExampleClassBase::ExampleClassBase;
  ~ExampleClassImpl2() override = default;

public:
  void myFunc(const int value) { std::ignore = value; }
};

SEN_EXPORT_CLASS(ExampleClassImpl2)

}  // namespace example_class

namespace sen::impl
{

namespace
{

uint64_t counter = 0;
std::string name = "Aircraft1";  // NOLINT(cert-err58-cpp)

SerializableEvent event {{}, TimeStamp {203}, nullptr, 11, TransportMode::confirmed, 30};

void checkEventQueue(const size_t size, const bool dropOldest)
{
  EXPECT_NO_THROW(SerializableEventQueue(size, dropOldest));
}

void setCounter(const uint64_t value) { counter = value; }

void setCustomQualifiedName(const std::string& prefix) { name.insert(0, prefix + "."); }

template <typename T>
void copyIntoBufferAsBytes(test::BufferedTestReader& reader, const T data)
{
  if constexpr (std::is_same_v<T, std::string>)
  {
    test::TestWriter writer;
    OutputStream out(writer);
    out.writeString(data);

    reader.getBuffer() = writer.getBuffer();
  }
  else
  {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto dataPtr = reinterpret_cast<const uint8_t*>(&data);  // NOSONAR
    for (std::size_t i = 0U; i < sizeof(T); ++i)
    {
      reader.getBuffer().push_back(*std::next(dataPtr, static_cast<int>(i)));
    }
  }
}

/// @test
/// Constructs a serializable event queue without throwing for ordinary, zero, maximum, and
/// wrapped negative sizes, with and without drop-oldest.
/// @requirements(SEN-574)
TEST(SerializableEventQueue, make)
{
  // basic
  {
    checkEventQueue(50U, false);
    checkEventQueue(100U, true);
  }

  // numeric limits
  {
    checkEventQueue(std::numeric_limits<std::size_t>::max(), false);
    checkEventQueue(std::numeric_limits<std::size_t>::max(), true);

    checkEventQueue(std::numeric_limits<std::size_t>::min(), false);
    checkEventQueue(std::numeric_limits<std::size_t>::min(), true);
  }

  // zero
  {
    checkEventQueue(0U, false);
    checkEventQueue(0U, true);
  }

  // negative values
  {
    checkEventQueue(-20, false);
    checkEventQueue(-935, true);
  }
}

/// @test
/// Empties the queue through clear, both when already empty and after a push, on a bounded
/// and an unlimited queue.
/// @requirements(SEN-574)
TEST(SerializableEventQueue, clear)
{
  // basic
  {
    SerializableEventQueue eventQueue(10U, false);

    eventQueue.clear();
    EXPECT_EQ(eventQueue.getContents().size(), 0U);

    eventQueue.push(std::move(event));
    eventQueue.clear();
    EXPECT_EQ(eventQueue.getContents().size(), 0U);
  }

  // empty
  {
    SerializableEventQueue eventQueue(0U, true);

    eventQueue.clear();
    EXPECT_EQ(eventQueue.getContents().size(), 0U);

    eventQueue.push(std::move(event));
    eventQueue.clear();
    EXPECT_EQ(eventQueue.getContents().size(), 0U);
  }
}

/// @test
/// Caps a bounded no-drop queue at its maximum, pushing one event past size 100 leaves 100
/// queued. A negative size wraps to a huge limit, so all 31 pushed events stay.
/// @requirements(SEN-574)
TEST(SerializableEventQueue, push)
{
  // basic
  {
    constexpr auto maxSize = 100U;

    SerializableEventQueue eventQueue(maxSize, false);

    for (auto i = 0U; i < maxSize + 1; i++)
    {
      if (i % 2 == 0)
      {
        eventQueue.push({});
      }
      else
      {
        eventQueue.push(std::move(event));
      }
    }
    EXPECT_EQ(eventQueue.getContents().size(), maxSize);
  }

  // negative size
  {
    constexpr int maxSize = -30;

    SerializableEventQueue eventQueue(maxSize, false);

    for (int i = 0; i > maxSize - 1; i--)
    {
      eventQueue.push(std::move(event));
    }
    EXPECT_EQ(eventQueue.getContents().size(), 31U);
  }
}

/// @test
/// Treats size zero as unlimited, 2000 pushed events are all retained whether drop-oldest is
/// set or not.
/// @requirements(SEN-574)
TEST(SerializableEventQueue, zeroSize)
{
  constexpr auto eventsNum = 2000U;

  // do not drop oldest
  {
    SerializableEventQueue eventQueue(0U, false);

    for (auto i = 0U; i < eventsNum; i++)
    {
      eventQueue.push(std::move(event));
    }

    EXPECT_EQ(eventQueue.getContents().size(), eventsNum);
  }

  // drop oldest
  {
    SerializableEventQueue eventQueue(0U, true);

    for (auto i = 0U; i < eventsNum; i++)
    {
      eventQueue.push(std::move(event));
    }

    EXPECT_EQ(eventQueue.getContents().size(), eventsNum);
  }
}

/// @test
/// Refuses new events once a no-drop queue is full, the first queued event stays at the front
/// and the event pushed past the limit is not queued.
/// @requirements(SEN-574)
TEST(SerializableEventQueue, noDropOldest)
{
  constexpr size_t maxSizeQueue = 50U;

  // create queue
  SerializableEventQueue eventQueue(maxSizeQueue, false);
  EXPECT_EQ(eventQueue.getContents().size(), 0U);

  // enqueue first serializable event
  auto firstEvent = event;
  firstEvent.producerId = 5;
  eventQueue.push(std::move(firstEvent));

  EXPECT_EQ(eventQueue.getContents().size(), 1U);

  for (auto i = 0U; i < maxSizeQueue - 1; i++)
  {
    eventQueue.push(std::move(event));
  }
  EXPECT_EQ(eventQueue.getContents().size(), maxSizeQueue);

  auto lastEvent = event;
  lastEvent.producerId = 27;

  eventQueue.push(std::move(lastEvent));
  EXPECT_EQ(eventQueue.getContents().size(), maxSizeQueue);

  // ensure we didn't drop the first queued event and also that last event was not queued
  EXPECT_EQ(eventQueue.getContents().front().producerId, ObjectId {5});
  EXPECT_NE(eventQueue.getContents().back().producerId, ObjectId {27});
}

/// @test
/// Evicts the oldest event when a drop-oldest queue is full, the first queued event is gone
/// and the newly pushed event sits at the back.
/// @requirements(SEN-574)
TEST(SerializableEventQueue, dropOldest)
{
  constexpr size_t maxSizeQueue = 30U;

  // create queue
  SerializableEventQueue eventQueue(maxSizeQueue, true);
  EXPECT_EQ(eventQueue.getContents().size(), 0U);

  // enqueue first serializable event
  auto firstEvent = event;
  firstEvent.producerId = 5;
  eventQueue.push(std::move(firstEvent));

  EXPECT_EQ(eventQueue.getContents().size(), 1U);

  for (auto i = 0U; i < maxSizeQueue - 1; i++)
  {
    eventQueue.push(std::move(event));
  }
  EXPECT_EQ(eventQueue.getContents().size(), maxSizeQueue);

  auto lastEvent = event;
  lastEvent.producerId = 27;

  eventQueue.push(std::move(lastEvent));
  EXPECT_EQ(eventQueue.getContents().size(), maxSizeQueue);

  // ensure we dropped the first queued event and enqueued last event
  EXPECT_EQ(eventQueue.getContents().front().producerId, ObjectId {11});
  EXPECT_EQ(eventQueue.getContents().back().producerId, ObjectId {27});
}

/// @test
/// Registers an event callback under a connection id and removes it again, removeConnection
/// returns true for the id just added, for both plain and string-typed callbacks.
/// @requirements(SEN-574)
TEST(EventBuffer, addRemoveConnection)
{
  auto validQueue = WorkQueue(50, false);
  InstanceStorageType obj;
  example_class::makeExampleClassImpl2("obj1", {}, obj);

  // add connection from an event callback of a plain function
  {
    constexpr auto connId = ConnId {1U};

    EventBuffer<uint32_t> buffer;

    buffer.addConnection(obj.get(), EventCallback<uint32_t>(&validQueue, setCounter), connId).keep();
    EXPECT_TRUE(buffer.removeConnection(connId));
  }

  // add connection from an event callback of a function with metadata
  {
    constexpr auto connId = ConnId {2U};

    EventBuffer<std::string> buffer;
    buffer.addConnection(obj.get(), EventCallback<std::string>(&validQueue, setCustomQualifiedName), connId).keep();
    EXPECT_TRUE(buffer.removeConnection(connId));
  }
}

/// @test
/// Runs the connected callback synchronously when producing with Emit now, and defers it to
/// the work queue when producing with Emit onCommit, the effect appears only after the queue
/// executes.
/// @requirements(SEN-574)
TEST(EventBuffer, produce)
{
  constexpr size_t maxSizeQueue = 30U;
  SerializableEventQueue eventQueue(maxSizeQueue, true);

  auto workQueue = WorkQueue(50, false);
  InstanceStorageType obj;
  example_class::makeExampleClassImpl2("obj1", {}, obj);
  const TimeStamp commitTime {0};

  // basic (emit now, unicast)
  {
    counter = 0;
    constexpr uint64_t value = 32U;
    constexpr auto connId = ConnId {1U};

    EventBuffer<uint32_t> buffer;
    buffer.addConnection(obj.get(), EventCallback<uint32_t>(&workQueue, setCounter), connId).keep();

    buffer.produce(Emit::now,
                   event.eventId,
                   &commitTime,
                   event.producerId,
                   TransportMode::unicast,
                   true,
                   &eventQueue,
                   &workQueue,
                   obj.get(),
                   value);

    EXPECT_EQ(counter, value);
  }

  // basic 2 (emit on-commit, confirmed)
  {
    name = "Aircraft1";
    const std::string prefix = "rpr";
    constexpr auto connId = ConnId {2U};

    EventBuffer<std::string> buffer;
    buffer.addConnection(obj.get(), EventCallback<std::string>(&workQueue, setCustomQualifiedName), connId).keep();

    buffer.produce(Emit::onCommit,
                   event.eventId,
                   &commitTime,
                   event.producerId,
                   TransportMode::confirmed,
                   true,
                   &eventQueue,
                   &workQueue,
                   obj.get(),
                   prefix);

    EXPECT_EQ(name, "Aircraft1");

    if (workQueue.executeAll())
    {
      EXPECT_EQ(name, "rpr.Aircraft1");
    }
  }
}

/// @test
/// Queues the connected callback on the work queue when dispatching, for confirmed and
/// multicast transports the effect appears only after the queue executes.
/// @requirements(SEN-574)
TEST(EventBuffer, dispatch)
{
  constexpr size_t maxSizeQueue = 30U;
  SerializableEventQueue eventQueue(maxSizeQueue, true);

  auto workQueue = WorkQueue(50, false);
  InstanceStorageType obj;
  example_class::makeExampleClassImpl2("obj1", {}, obj);

  // confirmed
  {
    counter = 0;
    constexpr uint64_t value = 11U;
    constexpr auto connId = ConnId {1U};

    EventBuffer<uint32_t> buffer;
    buffer.addConnection(obj.get(), EventCallback<uint32_t>(&workQueue, setCounter), connId).keep();

    buffer.dispatch(
      event.eventId, TimeStamp {0}, event.producerId, TransportMode::confirmed, true, &eventQueue, obj.get(), value);

    EXPECT_EQ(counter, 0U);
    if (workQueue.executeAll())
    {
      EXPECT_EQ(counter, value);
    }
  }

  // multicast
  {
    name = "Platform1";
    const std::string prefix = "rpr";
    constexpr auto connId = ConnId {2U};

    EventBuffer<std::string> buffer;
    buffer.addConnection(obj.get(), EventCallback<std::string>(&workQueue, setCustomQualifiedName), connId).keep();

    buffer.dispatch(
      event.eventId, TimeStamp {0}, event.producerId, TransportMode::multicast, false, &eventQueue, obj.get(), prefix);

    EXPECT_EQ(name, "Platform1");
    if (workQueue.executeAll())
    {
      EXPECT_EQ(name, "rpr.Platform1");
    }
  }
}

/// @test
/// Runs the connected callback synchronously from immediateDispatch for confirmed, multicast,
/// and unicast transports.
/// @requirements(SEN-574)
TEST(EventBuffer, dispatchImmediate)
{
  constexpr size_t maxSizeQueue = 30U;
  SerializableEventQueue eventQueue(maxSizeQueue, true);

  auto workQueue = WorkQueue(50, false);
  InstanceStorageType obj;
  example_class::makeExampleClassImpl2("obj1", {}, obj);

  // confirmed
  {
    counter = 0;
    constexpr uint64_t value = 11U;
    constexpr auto connId = ConnId {1U};

    EventBuffer<uint32_t> buffer;
    buffer.addConnection(obj.get(), EventCallback<uint32_t>(&workQueue, setCounter), connId).keep();

    buffer.immediateDispatch(event.eventId, TimeStamp {0}, TransportMode::confirmed, obj.get(), &workQueue, value);

    EXPECT_EQ(counter, value);
  }

  // multicast
  {
    name = "Aircraft1";
    const std::string prefix = "rpr";
    constexpr auto connId = ConnId {2U};

    EventBuffer<std::string> buffer;
    buffer.addConnection(obj.get(), EventCallback<std::string>(&workQueue, setCustomQualifiedName), connId).keep();

    buffer.immediateDispatch(event.eventId, TimeStamp {0}, TransportMode::multicast, obj.get(), &workQueue, prefix);

    EXPECT_EQ(name, "rpr.Aircraft1");
  }

  // unicast
  {
    counter = 0;
    constexpr uint64_t value = 44U;
    constexpr auto connId = ConnId {3U};

    EventBuffer<uint32_t> buffer;
    buffer.addConnection(obj.get(), EventCallback<uint32_t>(&workQueue, setCounter), connId).keep();

    buffer.immediateDispatch(event.eventId, TimeStamp {0}, TransportMode::unicast, obj.get(), &workQueue, value);

    EXPECT_EQ(counter, value);
  }
}

/// @test
/// Reads the event argument back out of a serialized byte buffer in dispatchFromStream and
/// queues the connected callback, the deserialized value reaches the callback once the work
/// queue executes, for a native and a string payload.
/// @requirements(SEN-574)
TEST(EventBuffer, dispatchFromStream)
{
  constexpr size_t maxSizeQueue = 30U;
  SerializableEventQueue eventQueue(maxSizeQueue, true);

  auto workQueue = WorkQueue(50, false);
  InstanceStorageType obj;
  example_class::makeExampleClassImpl2("obj1", {}, obj);

  // multicast, native type
  {
    counter = 0;
    constexpr uint64_t value = 11U;
    constexpr auto connId = ConnId {1U};

    test::BufferedTestReader reader;
    copyIntoBufferAsBytes(reader, value);

    EventBuffer<uint32_t> buffer;
    buffer.addConnection(obj.get(), EventCallback<uint32_t>(&workQueue, setCounter), connId).keep();

    buffer.dispatchFromStream(
      event.eventId, TimeStamp {0}, event.producerId, TransportMode::multicast, reader.getBuffer(), obj.get());

    EXPECT_EQ(counter, 0U);
    if (workQueue.executeAll())
    {
      EXPECT_EQ(counter, value);
    }
  }

  // confirmed, string type
  {
    name = "Aircraft1";
    const std::string prefix = "rpr";
    constexpr auto connId = ConnId {2U};

    test::BufferedTestReader reader;
    copyIntoBufferAsBytes(reader, name);

    EventBuffer<std::string> buffer;
    buffer.addConnection(obj.get(), EventCallback<std::string>(&workQueue, setCustomQualifiedName), connId).keep();

    buffer.dispatchFromStream(
      event.eventId, TimeStamp {0}, event.producerId, TransportMode::confirmed, reader.getBuffer(), obj.get());

    EXPECT_EQ(name, "Aircraft1");
    if (workQueue.executeAll())
    {
      EXPECT_EQ(name, "rpr.Aircraft1");
    }
  }
}

/// @test
/// Dispatches an event with no arguments, the callback runs once the work queue executes and
/// the transport queue holds one event whose serialized size is zero and whose serialize
/// function writes no bytes.
/// @requirements(SEN-574)
TEST(EventBuffer, dispatchNoArguments)
{
  constexpr size_t maxSizeQueue = 30U;
  SerializableEventQueue eventQueue(maxSizeQueue, true);

  auto workQueue = WorkQueue(50, false);
  InstanceStorageType obj;
  example_class::makeExampleClassImpl2("obj1", {}, obj);

  bool invoked = false;
  auto cbFunc = [&invoked] { invoked = true; };

  EventBuffer<> buffer;
  buffer.addConnection(obj.get(), EventCallback<>(&workQueue, cbFunc), ConnId {1U}).keep();

  buffer.dispatch(
    event.eventId, TimeStamp {100}, event.producerId, TransportMode::confirmed, true, &eventQueue, obj.get());

  EXPECT_FALSE(invoked);

  if (workQueue.executeAll())
  {
    EXPECT_TRUE(invoked);
  }

  ASSERT_EQ(eventQueue.getContents().size(), 1U);
  const auto& queuedEvent = eventQueue.getContents().front();
  EXPECT_EQ(queuedEvent.eventId.get(), event.eventId.get());
  EXPECT_EQ(queuedEvent.serializedSize, 0U);

  test::TestWriter writer;
  OutputStream out(writer);
  queuedEvent.serializeFunc(out);
  EXPECT_EQ(writer.getWriteCount(), 0U);
}

/// @test
/// Serializes a dispatched event into the transport queue on request, the queued entry keeps
/// the event id and creation time and its serialize function writes exactly the four argument
/// bytes.
/// @requirements(SEN-574)
TEST(EventBuffer, dispatchSerializationToTransportQueue)
{
  constexpr size_t maxSizeQueue = 10U;
  SerializableEventQueue eventQueue(maxSizeQueue, true);

  auto workQueue = WorkQueue(50, false);
  InstanceStorageType obj;
  example_class::makeExampleClassImpl2("obj1", {}, obj);

  const EventBuffer<uint32_t> buffer;
  constexpr uint32_t testValue = 0xDEADBEEF;

  buffer.dispatch(event.eventId,
                  TimeStamp {12345},
                  event.producerId,
                  TransportMode::confirmed,
                  true,
                  &eventQueue,
                  obj.get(),
                  testValue);

  ASSERT_EQ(eventQueue.getContents().size(), 1U);

  const auto& queuedEvent = eventQueue.getContents().front();
  EXPECT_EQ(queuedEvent.eventId, event.eventId);
  EXPECT_EQ(queuedEvent.creationTime.sinceEpoch().getNanoseconds(), 12345);

  test::TestWriter writer;
  OutputStream out(writer);

  ASSERT_NE(queuedEvent.serializeFunc, nullptr);
  queuedEvent.serializeFunc(out);

  EXPECT_EQ(writer.getBuffer().size(), sizeof(uint32_t));
}

}  // namespace

}  // namespace sen::impl
