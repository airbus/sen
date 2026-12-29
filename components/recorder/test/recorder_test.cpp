// === recorder_test.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// components
#include "recorder_test_helpers.h"
#include "util.h"

// sen
#include "sen/core/base/numbers.h"
#include "sen/core/base/timestamp.h"
#include "sen/db/creation.h"
#include "sen/db/deletion.h"
#include "sen/db/event.h"
#include "sen/db/input.h"
#include "sen/db/property_change.h"

// generated code
#include "stl/sen/components/recorder/recorder.stl.h"
#include "stl/sen/db/basic_types.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <chrono>
#include <memory>
#include <variant>

namespace recorder::test
{

using sen::components::recorder::RecorderState;

/// @test
/// Returns the same logger instance named recorder from every getLogger call.
/// @requirements(SEN-364)
TEST(RecorderTest, GetLoggerReturnsSingletonInstance)
{
  const auto first = sen::components::recorder::getLogger();
  const auto second = sen::components::recorder::getLogger();

  ASSERT_NE(first, nullptr);
  EXPECT_EQ(first, second);
  EXPECT_EQ(first->name(), "recorder");
}

/// @test
/// Reports a zero max queue size and stays in the stopped state while the recorder has not
/// been started.
/// @requirements(SEN-364)
TEST(RecorderTest, FetchStatsReturnsDefaultValueWhenStopped)
{
  RecorderSetup setup({"SELECT * FROM local.test"}, false);
  setup.step();

  ASSERT_NE(setup.recorder, nullptr);
  EXPECT_EQ(setup.recorder->getState(), RecorderState::stopped);
  EXPECT_EQ(setup.recorder->fetchStatsDirect().maxQueueSize, 0U);
}

/// @test
/// Throws on start when the selection query names no source bus, leaving the recorder in the
/// stopped state.
/// @requirements(SEN-364)
TEST(RecorderTest, StartThrowsWhenSelectionHasNoSource)
{
  RecorderSetup setup({"SELECT *"}, false);
  setup.step();

  ASSERT_NE(setup.recorder, nullptr);
  EXPECT_ANY_THROW(setup.recorder->startDirect());
  EXPECT_EQ(setup.recorder->getState(), RecorderState::stopped);
}

/// @test
/// A configuration whose selection the query parser refuses puts the recording into the error
/// state. start() is asynchronous and the object machinery catches what it throws into the
/// method's result, so without a callback to read that result the recording stays stopped and
/// nothing anywhere says why.
/// @requirements(SEN-364)
TEST(RecorderTest, AutoStartReportsASelectionTheParserRefuses)
{
  RecorderSetup setup({"SELECT * FROM"}, true);

  // Enough cycles for the queued start to run, its callback to be answered, and the state to
  // reach the property's current value.
  EXPECT_NO_THROW(setup.step(10));

  ASSERT_NE(setup.recorder, nullptr);
  EXPECT_EQ(setup.recorder->getState(), RecorderState::error);
}

/// @test
/// A recording that starts again soon after its last keyframe has a keyframe near its start too.
/// @requirements(SEN-364)
TEST(RecorderTest, ASecondRecordingHasAKeyframeNearItsStart)
{
  RecorderSetup setup({"SELECT * FROM local.test"}, true, std::chrono::seconds(10));
  setup.step(12);
  ASSERT_NE(setup.recorder, nullptr);
  setup.recorder->stop();
  setup.step(2);

  setup.recorder->start();
  setup.step(3);
  setup.recorder->stop();
  setup.step(2);

  const sen::db::Input first(setup.archivePath.string(), setup.kernel->getTypes());
  const sen::db::Input second(setup.archivePath.string() + "_1", setup.kernel->getTypes());
  EXPECT_EQ(first.getSummary().keyframeCount, 1U);
  EXPECT_EQ(second.getSummary().keyframeCount, 1U);
}

/// @test
/// A recording that was stopped starts again, into an archive of its own, and records the object that is there.
/// @requirements(SEN-364)
TEST(RecorderTest, AStoppedRecordingStartsAgain)
{
  RecorderSetup setup;
  setup.step(2);
  ASSERT_NE(setup.recorder, nullptr);

  // called through the component's queue: the writer keeps the order only of what one thread gives it
  setup.recorder->stop();
  setup.step(2);
  ASSERT_EQ(setup.recorder->getState(), RecorderState::stopped);

  setup.recorder->start();
  setup.step(2);
  EXPECT_EQ(setup.recorder->getState(), RecorderState::recording);
  setup.recorder->stop();
  setup.step(2);

  sen::db::Input second(setup.archivePath.string() + "_1", setup.kernel->getTypes());
  bool foundCreation = false;
  for (auto cursor = second.begin(); !cursor.atEnd(); ++cursor)
  {
    const auto* creation = std::get_if<sen::db::Creation>(&cursor.get().payload);
    foundCreation = foundCreation || (creation != nullptr && creation->getSnapshot().getName() == "testObj");
  }
  EXPECT_TRUE(foundCreation);
}

/// @test
/// Writes a creation entry naming the tracked object's session and bus when an object is
/// added during an auto-started recording, and a deletion entry carrying its object id when
/// it is removed.
/// @requirements(SEN-364)
TEST(RecorderTest, AutoStartRecordsCreationAndDeletionEntries)
{
  RecorderSetup setup;
  setup.step();

  ASSERT_NE(setup.recorder, nullptr);
  EXPECT_EQ(setup.recorder->getState(), RecorderState::recording);

  auto trackedObject = std::make_shared<TestObjImpl>("trackedObj", sen::VarMap {});
  setup.objectSource->add(trackedObject);
  setup.step(2);

  setup.objectSource->remove(trackedObject);
  setup.step(2);

  // Two cycles before the stop, one after. The step after the stop is the deferred teardown,
  // which is what lets a late deletion entry reach the archive. One cycle before the stop passes
  // whether the teardown is deferred or not, so cutting it would spend margin and gate nothing.
  setup.recorder->stopDirect();
  setup.step();

  sen::db::Input input(setup.archivePath.string(), setup.kernel->getTypes());

  bool foundCreation = false;
  bool foundDeletion = false;
  auto cursor = input.begin();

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
      const auto& creation = std::get<sen::db::Creation>(entry.payload);
      const auto& snapshot = creation.getSnapshot();

      if (snapshot.getName() == "trackedObj")
      {
        EXPECT_EQ(snapshot.getSessionName(), "local");
        EXPECT_EQ(snapshot.getBusName(), "test");
        foundCreation = true;
      }
    }

    if (std::holds_alternative<sen::db::Deletion>(entry.payload))
    {
      const auto& deletion = std::get<sen::db::Deletion>(entry.payload);
      if (deletion.getObjectId() == trackedObject->getId())
      {
        foundDeletion = true;
      }
    }
  }

  EXPECT_TRUE(foundCreation) << "A creation entry should be written for the tracked object";
  EXPECT_TRUE(foundDeletion) << "A deletion entry should be written when the tracked object is removed";
}

/// @test
/// Writes a property change entry holding the speed value 250 and an event entry holding the
/// valueChanged argument 99.1 for a tracked object's updates. Both were sent with one commit, so
/// both entries have its time.
/// @requirements(SEN-364)
TEST(RecorderTest, RecordsPropertyChangesAndEvents)
{
  RecorderSetup setup;
  setup.step();

  ASSERT_NE(setup.recorder, nullptr);
  setup.object->setNextSpeed(250.0);
  setup.object->valueChanged(99.1);
  setup.step();

  // The step after the stop is the recorder's deferred teardown. Without it both oracles below
  // are false, which is what makes this test the gate for that behaviour.
  setup.recorder->stopDirect();
  setup.step();

  sen::db::Input input(setup.archivePath.string(), setup.kernel->getTypes());

  bool foundPropertyChange = false;
  bool foundEvent = false;
  sen::TimeStamp changeTime;
  sen::TimeStamp eventTime;
  auto cursor = input.begin();

  while (!cursor.atEnd())
  {
    ++cursor;
    if (cursor.atEnd())
    {
      break;
    }

    const auto& entry = cursor.get();

    if (std::holds_alternative<sen::db::PropertyChange>(entry.payload))
    {
      const auto& change = std::get<sen::db::PropertyChange>(entry.payload);
      EXPECT_EQ(change.getObjectId(), setup.object->getId());
      ASSERT_NE(change.getProperty(), nullptr);
      EXPECT_EQ(change.getProperty()->getName(), "speed");
      EXPECT_DOUBLE_EQ(change.getValueAsVariant().getCopyAs<float64_t>(), 250.0);
      changeTime = entry.time;
      foundPropertyChange = true;
    }

    if (std::holds_alternative<sen::db::Event>(entry.payload))
    {
      const auto& event = std::get<sen::db::Event>(entry.payload);
      EXPECT_EQ(event.getObjectId(), setup.object->getId());
      ASSERT_NE(event.getEvent(), nullptr);
      EXPECT_EQ(event.getEvent()->getName(), "valueChanged");

      const auto args = event.getArgsAsVariants();
      ASSERT_EQ(args.size(), 1U);
      EXPECT_DOUBLE_EQ(args[0].getCopyAs<float64_t>(), 99.1);
      eventTime = entry.time;
      foundEvent = true;
    }
  }

  EXPECT_TRUE(foundPropertyChange) << "A property change entry should be written for speed updates";
  EXPECT_TRUE(foundEvent) << "An event entry should be written for emitted events";
  EXPECT_EQ(eventTime, changeTime);
}

/// @test
/// Emits keyframes on the configured period, three kernel steps under a one second period
/// produce exactly one keyframe in the archive.
/// @requirements(SEN-364)
TEST(RecorderTest, RecordsPeriodicKeyframes)
{
  RecorderSetup setup({"SELECT * FROM local.test"}, true, std::chrono::seconds(1));
  setup.step(3);

  ASSERT_NE(setup.recorder, nullptr);
  setup.recorder->stopDirect();

  sen::db::Input input(setup.archivePath.string(), setup.kernel->getTypes());
  const auto& summary = input.getSummary();

  EXPECT_EQ(summary.keyframeCount, 1U);
}

}  // namespace recorder::test
