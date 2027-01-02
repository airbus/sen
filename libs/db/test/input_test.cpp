// === input_test.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "constants.h"
#include "db_test_helpers.h"
#include "requested_bytes.h"
#include "sen/core/base/numbers.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/db/annotation.h"
#include "sen/db/event.h"
#include "sen/db/input.h"
#include "sen/db/output.h"
#include "sen/db/property_change.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/test_kernel.h"
#include "stl/sen/db/basic_types.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <ios>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace sen::db
{
MemberHash computePlatformDependentPropertyId(const ::sen::ClassType* classType, const ::sen::Property* property);
MemberHash computePlatformDependentEventId(const ::sen::ClassType* classType, const ::sen::Event* event);
}  // namespace sen::db

namespace sen::db::test
{

/// Helper function to create a valir archive with one keyframe for corruption tests
static std::filesystem::path createValidArchive(const std::filesystem::path& baseDir, sen::kernel::TestKernel& kernel)
{
  auto settings = makeArchiveSettings("test", baseDir);
  const auto archivePath = makeArchivePath("test", baseDir);

  {
    Output output(std::move(settings), []() {});
    output.keyframe(kernel.getTime(), {});
  }

  return archivePath;
}

/// Helper function to corrupt a file
static void corruptFile(const std::filesystem::path& filePath)
{
  std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
  const char garbage[] = {'\x00',
                          '\x01',
                          '\x02',
                          '\x03',
                          '\x04',
                          '\x05',
                          '\x06',
                          '\x07',
                          '\x08',
                          '\x09',
                          '\x0a',
                          '\x0b',
                          '\x0c',
                          '\x0d',
                          '\x0e',
                          '\x0f'};
  ofs.write(garbage, sizeof(garbage));
}

/// @test
/// Opens a recorded archive and exercises the whole read surface: the summary counts two
/// keyframes and one object, the entry cursor walks at least three entries, keyframe indexes
/// resolve by time and position a cursor, the one indexed object yields a per-object cursor,
/// and the annotation cursor comes back empty.
/// @requirements(SEN-364)
TEST(InputTest, OpenRecordingWithOneKeyframe)
{
  TempDir tempDir;

  auto object = std::make_shared<TestObjImpl>("variantPropObj", sen::VarMap {});

  sen::kernel::TestComponent component;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      auto source = api.getSource("local.test");
      source->add(object);
      return sen::kernel::done();
    });
  component.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });

  sen::kernel::TestKernel kernel(&component);
  kernel.step();

  // get property metadata for serialization
  const auto classType = object->getClass();
  const auto* propMeta = classType.type()->searchPropertyByName("speed");
  ASSERT_NE(propMeta, nullptr);

  auto settings = makeArchiveSettings("test", tempDir);
  const auto archivePath = makeArchivePath("test", tempDir);

  {
    Output output(std::move(settings), []() {});

    auto info = makeObjectInfo(object);
    output.creation(kernel.getTime(), info, true);

    ::sen::kernel::Buffer propBuf;
    {
      sen::ResizableBufferWriter writer(propBuf);
      sen::OutputStream out(writer);
      sen::SerializationTraits<float64_t>::write(out, 123.456);
    }
    output.propertyChange(kernel.getTime(), object->getId(), propMeta->getId(), std::move(propBuf));
    output.keyframe(kernel.getTime(), {});
    kernel.step();
    output.keyframe(kernel.getTime(), {});
  }

  Input input(archivePath.string(), kernel.getTypes());
  const auto& summary = input.getSummary();

  EXPECT_EQ(summary.keyframeCount, 2U);
  EXPECT_EQ(summary.objectCount, 1U);

  {
    auto cursor = input.begin();
    int entryCount = 0;
    while (!cursor.atEnd())
    {
      ++cursor;
      if (cursor.atEnd())
      {
        break;
      }
      ++entryCount;
    }
    EXPECT_GE(entryCount, 3);
  }

  auto keyframes = input.getAllKeyframeIndexes();
  ASSERT_EQ(keyframes.size(), 2U);

  auto exactMatch = input.getKeyframeIndex(keyframes[0].time);
  ASSERT_TRUE(exactMatch.has_value());
  EXPECT_EQ(exactMatch->time, keyframes[0].time);

  auto closestMatch = input.getKeyframeIndex(keyframes[0].time);
  ASSERT_TRUE(closestMatch.has_value());

  {
    auto cursor = input.at(keyframes[1]);
    EXPECT_FALSE(cursor.atEnd());
    ++cursor;
  }

  auto indexedObjects = input.getObjectIndexDefinitions();
  ASSERT_EQ(indexedObjects.size(), 1U);
  {
    auto objCursor = input.makeCursor(indexedObjects[0]);
    int objEntryCount = 0;
    while (!objCursor.atEnd())
    {
      ++objCursor;
      if (objCursor.atEnd())
      {
        break;
      }
      ++objEntryCount;
    }
    EXPECT_GE(objEntryCount, 1);
  }

  {
    auto annCursor = input.annotationsBegin();
    ++annCursor;
    EXPECT_TRUE(annCursor.atEnd());
  }
}

/// @test
/// Reports in the summary exactly the three keyframes written to the archive.
/// @requirements(SEN-364)
TEST(InputTest, OpenRecordingWithKeyframes)
{
  TempDir tempDir;

  auto kernel = sen::kernel::TestKernel::fromYamlString("");

  OutSettings settings;
  settings.name = "test";
  settings.folder = tempDir.path().string();
  settings.indexKeyframes = true;

  const auto archivePath = tempDir.path() / settings.name;

  {
    Output output(std::move(settings), []() {});

    output.keyframe(kernel.getTime(), {});
    kernel.step();
    output.keyframe(kernel.getTime(), {});
    kernel.step();
    output.keyframe(kernel.getTime(), {});
  }

  Input input(archivePath.string(), kernel.getTypes());
  const auto& summary = input.getSummary();

  EXPECT_EQ(3U, summary.keyframeCount);
}

/// @test
/// Starts the entry cursor in its beginning state and advances it across the recording until
/// atEnd reports true.
/// @requirements(SEN-364)
TEST(InputTest, CanIterateThroughEntries)
{
  TempDir tempDir;

  auto kernel = sen::kernel::TestKernel::fromYamlString("");

  OutSettings settings;
  settings.name = "test";
  settings.folder = tempDir.path().string();
  settings.indexKeyframes = true;

  const auto archivePath = tempDir.path() / settings.name;

  {
    Output output(std::move(settings), []() {});

    output.keyframe(kernel.getTime(), {});
    kernel.step();
    output.keyframe(kernel.getTime(), {});
    kernel.step();
    output.keyframe(kernel.getTime(), {});
  }

  Input input(archivePath.string(), kernel.getTypes());

  // Cursor starts at beginning (monostate), ++cursor reads entries until atEnd()
  auto cursor = input.begin();
  EXPECT_TRUE(cursor.atBegining());
  EXPECT_FALSE(cursor.atEnd());

  // Advance and check we can reach the end
  while (!cursor.atEnd())
  {
    ++cursor;
  }

  EXPECT_TRUE(cursor.atEnd());
}

/// @test
/// Opens and iterates to the end of an archive whose runtime file lost its final 20 bytes,
/// without throwing.
/// @requirements(SEN-364)
TEST(InputTest, TruncatedRuntimeHandledGracefully)
{
  TempDir tempDir;

  auto kernel = sen::kernel::TestKernel::fromYamlString("");

  OutSettings settings;
  settings.name = "test";
  settings.folder = tempDir.path().string();
  settings.indexKeyframes = true;

  const auto archivePath = tempDir.path() / settings.name;
  const auto runtimePath = archivePath / "runtime";

  {
    Output output(std::move(settings), []() {});

    for (int i = 0; i < 5; ++i)
    {
      output.keyframe(kernel.getTime(), {});
      kernel.step();
    }
  }

  const auto originalSize = std::filesystem::file_size(runtimePath);
  if (originalSize <= 50U)
  {
    GTEST_SKIP() << "Recording too small to truncate meaningfully";
  }

  // Truncate to simulate crash
  std::filesystem::resize_file(runtimePath, originalSize - 20);

  // Should not throw when opening or iterating
  EXPECT_NO_THROW({
    Input input(archivePath.string(), kernel.getTypes());
    auto cursor = input.begin();

    while (!cursor.atEnd())
    {
      ++cursor;
    }
  });
}

/// @test
/// Reads a runtime file truncated one byte short without throwing, returning nine of the ten
/// written keyframes and dropping only the entry the cut landed in.
/// @requirements(SEN-364)
TEST(InputTest, TruncatedRuntime_EOFProducesFewerEntries)
{
  TempDir tempDir;

  auto kernel = sen::kernel::TestKernel::fromYamlString("");

  OutSettings settings;
  settings.name = "test";
  settings.folder = tempDir.path().string();
  settings.indexKeyframes = true;

  const auto archivePath = tempDir.path() / settings.name;
  const auto runtimePath = archivePath / "runtime";
  constexpr int writtenKeyframes = 10;

  {
    Output output(std::move(settings), []() {});

    for (int i = 0; i < writtenKeyframes; ++i)
    {
      output.keyframe(kernel.getTime(), {});
      kernel.step();
    }
  }

  // truncate: remove last byte to guarantee cutting mid-entry
  const auto originalSize = std::filesystem::file_size(runtimePath);
  std::filesystem::resize_file(runtimePath, originalSize - 1);

  // read and count entries
  Input input(archivePath.string(), kernel.getTypes());
  int readEntries = 0;
  auto cursor = input.begin();

  EXPECT_NO_THROW({
    while (!cursor.atEnd())
    {
      ++cursor;
      if (!cursor.atEnd())
      {
        ++readEntries;
      }
    }
  }) << "Reading a truncated file should handle EOF without throwing";

  // EOF handling: truncation must produce fewer entries than written
  EXPECT_GT(readEntries, 0) << "Should read at least some valid entries";
  EXPECT_EQ(readEntries, writtenKeyframes - 1) << "Truncation should invalidate the last entry (EOF handled)";
}

/// @test
/// Appends an annotation to an archive recorded without any, so a reopened Input counts
/// exactly one annotation entry.
/// @requirements(SEN-364)
TEST(InputTest, AppendAndReadAnnotations)
{
  TempDir tempDir;

  auto kernel = sen::kernel::TestKernel::fromYamlString("");
  const auto typeInt32 = sen::Int32Type::get();

  OutSettings settings;
  settings.name = "test";
  settings.folder = tempDir.path().string();
  settings.indexKeyframes = true;

  const auto archivePath = tempDir.path() / settings.name;

  {
    Output output(std::move(settings), []() {});

    // Need at least one keyframe to make it a valid db
    output.keyframe(kernel.getTime(), {});
  }

  {
    Input input(archivePath.string(), kernel.getTypes());

    // Cursor starts in monostate (atBegining). Advance to first entry and expect End.
    auto cursor = input.annotationsBegin();
    EXPECT_TRUE(cursor.atBegining());
    ++cursor;
    EXPECT_TRUE(cursor.atEnd());

    // Add annotation
    std::vector<uint8_t> annValue = {99, 0, 0, 0};  // simplified int32 value
    input.addAnnotation(kernel.getTime(), typeInt32.type(), std::move(annValue));
  }

  // Create a new input to verify the annotation is there
  {
    Input input(archivePath.string(), kernel.getTypes());
    auto cursor = input.annotationsBegin();

    int count = 0;
    while (!cursor.atEnd())
    {
      ++cursor;
      if (cursor.atEnd())
      {
        break;
      }
      ++count;
    }
    EXPECT_EQ(count, 1);
  }
}

/// @test
/// Retrieves both keyframe indexes, finds one by time, positions a cursor at a chosen
/// keyframe, and opens a per-object cursor from the single indexed object definition.
/// @requirements(SEN-364)
TEST(InputTest, RetrieveIndexedObjectsAndKeyframes)
{
  TempDir tempDir;

  auto object = std::make_shared<TestObjImpl>("indexedObj", sen::VarMap {});

  sen::kernel::TestComponent component;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      auto source = api.getSource("local.test");
      source->add(object);
      return sen::kernel::done();
    });
  component.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });

  sen::kernel::TestKernel kernel(&component);
  kernel.step();

  OutSettings settings;
  settings.name = "test";
  settings.folder = tempDir.path().string();
  settings.indexKeyframes = true;

  const auto archivePath = tempDir.path() / settings.name;

  {
    Output output(std::move(settings), []() {});

    // Create an object and index it
    ObjectInfo info = {object.get(), "session1", "bus1"};
    output.creation(kernel.getTime(), info, true /* indexed */);

    output.keyframe(kernel.getTime(), {});
    kernel.step();
    output.keyframe(kernel.getTime(), {});
  }

  Input input(archivePath.string(), kernel.getTypes());

  // Verify keyframes
  auto keyframes = input.getAllKeyframeIndexes();
  EXPECT_EQ(keyframes.size(), 2U);

  auto fetchedKeyframe = input.getKeyframeIndex(kernel.getTime());  // will get nearest
  EXPECT_TRUE(fetchedKeyframe.has_value());

  // Iterate from specific keyframe
  auto targetedCursor = input.at(keyframes[keyframes.size() - 1]);
  EXPECT_FALSE(targetedCursor.atEnd());

  // Verify indexed objects
  auto indexedObjects = input.getObjectIndexDefinitions();
  EXPECT_EQ(indexedObjects.size(), 1U);

  // Use makeCursor for the found indexed definition
  auto objectCursor = input.makeCursor(indexedObjects[0]);
  EXPECT_TRUE(objectCursor.atBegining());
  ++objectCursor;
  EXPECT_FALSE(objectCursor.atEnd());
}

/// @test
/// Throws when constructed on an archive path that does not exist.
/// @requirements(SEN-364)
TEST(InputTest, OpenNonExistentArchive)
{
  auto kernel = sen::kernel::TestKernel::fromYamlString("");
  EXPECT_ANY_THROW(Input("/invalid/path", kernel.getTypes()));
}

/// @test
/// Throws when constructed on an archive whose runtime data file is empty.
/// @requirements(SEN-364)
TEST(InputTest, OpenArchiveWithEmptyFile)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");

  const auto archivePath = tempDir.path() / "test";
  std::filesystem::create_directories(archivePath);

  {
    auto dataFilePath = archivePath / "runtime";
    std::ofstream ofs(dataFilePath, std::ios::binary);
  }

  EXPECT_ANY_THROW(Input(archivePath.string(), kernel.getTypes()));
}

/// @test
/// Opening an archive whose runtime file is corrupt is refused.
/// @requirements(SEN-364)
TEST(InputTest, CorruptRuntimeFile)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");
  const auto archivePath = createValidArchive(tempDir.path(), kernel);

  corruptFile(archivePath / "runtime");

  EXPECT_ANY_THROW(Input(archivePath.string(), kernel.getTypes()));
}

/// @test
/// Opening an archive whose summary file is corrupt is refused.
/// @requirements(SEN-364)
TEST(InputTest, CorruptSummaryFile)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");
  const auto archivePath = createValidArchive(tempDir.path(), kernel);

  corruptFile(archivePath / "summary");

  EXPECT_ANY_THROW(Input(archivePath.string(), kernel.getTypes()));
}

/// @test
/// Opening an archive whose annotations file is corrupt is refused.
/// @requirements(SEN-364)
TEST(InputTest, CorruptAnnotationsFile)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");
  const auto archivePath = createValidArchive(tempDir.path(), kernel);

  corruptFile(archivePath / "annotations");

  EXPECT_ANY_THROW(Input(archivePath.string(), kernel.getTypes()));
}

/// @test
/// Opening an archive whose types file is corrupt is refused.
/// @requirements(SEN-364)
TEST(InputTest, CorruptTypesFile)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");
  const auto archivePath = createValidArchive(tempDir.path(), kernel);

  corruptFile(archivePath / "types");

  EXPECT_ANY_THROW(Input(archivePath.string(), kernel.getTypes()));
}

/// @test
/// Opens an archive whose indexes file is corrupt, deferring the refusal until the indexes are
/// asked for: getAllKeyframeIndexes throws.
/// @requirements(SEN-364)
TEST(InputTest, CorruptIndexesFile)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");
  const auto archivePath = createValidArchive(tempDir.path(), kernel);

  corruptFile(archivePath / "indexes");

  Input input(archivePath.string(), kernel.getTypes());
  EXPECT_ANY_THROW(std::ignore = input.getAllKeyframeIndexes());
}

/// @test
/// Fills every summary field from a recording, pinning the first and last times, four
/// keyframes, one object, zero types, one annotation, and one indexed object.
TEST(InputTest, Summary)
{
  TempDir tempDir;

  auto object = std::make_shared<TestObjImpl>("variantPropObj", sen::VarMap {});

  sen::kernel::TestComponent component;
  component.onInit(
    [&](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      auto source = api.getSource("local.test");
      source->add(object);
      return sen::kernel::done();
    });
  component.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });

  sen::kernel::TestKernel kernel(&component);
  kernel.step();

  // get property metadata for serialization
  const auto classType = object->getClass();
  const auto* propMeta = classType.type()->searchPropertyByName("speed");
  ASSERT_NE(propMeta, nullptr);

  auto settings = makeArchiveSettings("test", tempDir);
  const auto archivePath = makeArchivePath("test", tempDir);

  {
    Output output(settings, []() {});

    auto info = makeObjectInfo(object);
    output.creation(kernel.getTime(), info, true);

    ::sen::kernel::Buffer propBuf;
    {
      sen::ResizableBufferWriter writer(propBuf);
      sen::OutputStream out(writer);
      sen::SerializationTraits<float64_t>::write(out, 117.85);
    }
    output.propertyChange(kernel.getTime(), object->getId(), propMeta->getId(), std::move(propBuf));
    output.keyframe(kernel.getTime(), {});
    kernel.step();
    output.keyframe(kernel.getTime(), {});
    kernel.step();
    output.keyframe(kernel.getTime(), {});
    kernel.step();
    output.keyframe(kernel.getTime(), {});

    ::sen::kernel::Buffer annBuf;
    {
      sen::ResizableBufferWriter writer(annBuf);
      sen::OutputStream out(writer);
      sen::SerializationTraits<int32_t>::write(out, 134);
    }
    output.annotation(kernel.getTime(), sen::Int32Type::get().type(), std::move(annBuf));
  }

  Input input(archivePath.string(), kernel.getTypes());
  const auto& summary = input.getSummary();

  EXPECT_EQ(summary.firstTime, TimeStamp(1000000000));
  EXPECT_EQ(summary.lastTime, TimeStamp(4000000000));
  EXPECT_EQ(summary.keyframeCount, 4U);
  EXPECT_EQ(summary.objectCount, 1U);
  EXPECT_EQ(summary.typeCount, 0U);
  EXPECT_EQ(summary.annotationCount, 1U);
  EXPECT_EQ(summary.indexedObjectCount, 1U);
}

/// @test
/// A property change written with the member id Sen used before the hash changed still resolves.
///
/// The id is a hash of the member, and its computation changed so that a Windows and a Linux process
/// agree. input.cpp keeps a search by the old hash for recordings written before that, and nothing
/// exercised it: a recording from an older Sen would have stopped being readable without a failing test.
TEST(InputTest, APropertyChangeWithTheOldMemberIdStillResolves)
{
  TempDir tempDir;
  SingleClassSetup setup;

  OutSettings settings;
  settings.name = "test";
  settings.folder = tempDir.path().string();
  settings.indexKeyframes = true;
  const auto archivePath = tempDir.path() / settings.name;

  const auto classType = setup.object->getClass();
  const auto* propMeta = classType.type()->searchPropertyByName("speed");
  ASSERT_NE(propMeta, nullptr);

  const auto oldId = computePlatformDependentPropertyId(classType.type(), propMeta);
  ASSERT_NE(oldId.get(), propMeta->getId().get())
    << "the two hashes agree for this property, so this test cannot reach the fallback it is for";

  {
    Output output(std::move(settings), []() {});

    ObjectInfo info = {setup.object.get(), "test_session", "test_bus"};
    output.creation(setup.kernel->getTime(), info, true);
    setup.kernel->step();

    ::sen::kernel::Buffer propBuf;
    {
      sen::ResizableBufferWriter writer(propBuf);
      sen::OutputStream out(writer);
      sen::SerializationTraits<float64_t>::write(out, 250.0);
    }
    output.propertyChange(setup.kernel->getTime(), setup.object->getId(), oldId, std::move(propBuf));

    setup.kernel->step();
    output.keyframe(setup.kernel->getTime(), {});
  }

  Input input(archivePath.string(), setup.kernel->getTypes());

  bool found = false;
  for (auto cursor = input.begin(); !cursor.atEnd();)
  {
    ++cursor;
    if (cursor.atEnd())
    {
      break;
    }

    const auto& entry = cursor.get();
    if (std::holds_alternative<PropertyChange>(entry.payload))
    {
      const auto& change = std::get<PropertyChange>(entry.payload);
      ASSERT_NE(change.getProperty(), nullptr) << "the old id did not resolve to a property";
      EXPECT_EQ(change.getProperty()->getName(), "speed");
      found = true;
      break;
    }
  }

  EXPECT_TRUE(found) << "no property change was read back";
}

/// @test
/// An event written with the member id Sen used before the hash changed still resolves.
TEST(InputTest, AnEventWithTheOldMemberIdStillResolves)
{
  TempDir tempDir;
  SingleClassSetup setup;

  OutSettings settings;
  settings.name = "test";
  settings.folder = tempDir.path().string();
  settings.indexKeyframes = true;
  const auto archivePath = tempDir.path() / settings.name;

  const auto classType = setup.object->getClass();
  const auto* eventMeta = classType.type()->searchEventByName("valueChanged");
  ASSERT_NE(eventMeta, nullptr);

  const auto oldId = computePlatformDependentEventId(classType.type(), eventMeta);
  ASSERT_NE(oldId.get(), eventMeta->getId().get())
    << "the two hashes agree for this event, so this test cannot reach the fallback it is for";

  {
    Output output(std::move(settings), []() {});

    ObjectInfo info = {setup.object.get(), "test_session", "test_bus"};
    output.creation(setup.kernel->getTime(), info, true);
    setup.kernel->step();

    ::sen::kernel::Buffer evBuf;
    {
      sen::ResizableBufferWriter writer(evBuf);
      sen::OutputStream out(writer);
      sen::SerializationTraits<float64_t>::write(out, 99.1);
    }
    output.event(setup.kernel->getTime(), setup.object->getId(), oldId, std::move(evBuf));

    setup.kernel->step();
    output.keyframe(setup.kernel->getTime(), {});
  }

  Input input(archivePath.string(), setup.kernel->getTypes());

  bool found = false;
  for (auto cursor = input.begin(); !cursor.atEnd();)
  {
    ++cursor;
    if (cursor.atEnd())
    {
      break;
    }

    const auto& entry = cursor.get();
    if (std::holds_alternative<db::Event>(entry.payload))
    {
      const auto& event = std::get<db::Event>(entry.payload);
      ASSERT_NE(event.getEvent(), nullptr) << "the old id did not resolve to an event";
      EXPECT_EQ(event.getEvent()->getName(), "valueChanged");
      found = true;
      break;
    }
  }

  EXPECT_TRUE(found) << "no event was read back";
}

/// Copies an archive so that every case in a sweep starts from the same intact bytes.
static std::filesystem::path copyArchiveTo(const std::filesystem::path& from, const std::filesystem::path& to)
{
  std::filesystem::copy(from, to, std::filesystem::copy_options::recursive);
  return to;
}

/// Walks an archive to the end of both cursors. Returns how many entries came back in total, or
/// nothing if the read was refused. Both cursors, because the runtime and the annotations have separate
/// parsers and a sweep over one file must be visible to the count.
static std::optional<int> countEntries(const std::filesystem::path& archive, sen::kernel::TestKernel& kernel)
{
  try
  {
    Input input(archive.string(), kernel.getTypes());

    int entries = 0;
    for (auto cursor = input.begin(); !cursor.atEnd();)
    {
      ++cursor;
      if (cursor.atEnd())
      {
        break;
      }
      ++entries;
    }

    for (auto cursor = input.annotationsBegin(); !cursor.atEnd();)
    {
      ++cursor;
      if (cursor.atEnd())
      {
        break;
      }
      ++entries;
    }

    return entries;
  }
  catch (const std::exception&)
  {
    return std::nullopt;
  }
}

/// Writes an archive with something in every file it has: keyframes drive the runtime and the indexes,
/// an annotation drives the annotations file, and the writer always produces the types and the summary.
static std::filesystem::path writeSweepArchive(const std::filesystem::path& dir, sen::kernel::TestKernel& kernel)
{
  const auto archivePath = makeArchivePath("intact", dir);
  auto settings = makeArchiveSettings("intact", dir);
  settings.indexKeyframes = true;

  Output output(std::move(settings), []() {});
  for (int i = 0; i < 5; ++i)
  {
    output.keyframe(kernel.getTime(), {});
    kernel.step();
  }

  ::sen::kernel::Buffer annotation;
  {
    sen::ResizableBufferWriter writer(annotation);
    sen::OutputStream out(writer);
    sen::SerializationTraits<int32_t>::write(out, 134);
  }
  output.annotation(kernel.getTime(), sen::Int32Type::get().type(), std::move(annotation));

  return archivePath;
}

/// The five files an archive is made of, each with its own parser and its own end-of-file handling.
static const std::array<std::string_view, 5> archiveFileNames {runtimeFileName,
                                                               typesFileName,
                                                               indexesFileName,
                                                               annotationsFileName,
                                                               summaryFileName};

/// @test
/// Every prefix of every file in an archive is either read as far as it goes or refused, and never
/// yields more entries than the whole archive does.
///
/// One truncation at one offset in one file says little: a reader that walks off the end does it at a
/// particular offset in a particular parser, and each of these five files has its own. The contract is
/// deliberately loose about *which* of read-or-refuse happens, because both are defensible for a
/// half-written entry. What it pins is that a shorter file never produces more entries, so a length
/// read out of truncated bytes cannot become a count.
///
/// Its force comes from the nightly sanitizer lanes, which run this suite under the address sanitizer:
/// there, "did not crash" is a statement about bounds rather than about luck.
TEST(InputTest, EveryPrefixOfEveryArchiveFileIsReadOrRefused)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");

  std::filesystem::path intact;
  {
    intact = writeSweepArchive(tempDir.path(), kernel);
  }

  const auto full = countEntries(intact, kernel);
  ASSERT_TRUE(full.has_value()) << "the intact archive could not be read, so the sweep proves nothing";
  ASSERT_GT(*full, 0) << "the intact archive is empty, so a shorter one cannot be shorter";

  for (const auto& fileName: archiveFileNames)
  {
    const auto target = intact / std::string(fileName);
    const auto fileSize = std::filesystem::file_size(target);

    // Deterministic offsets rather than random ones, so a failure is reproducible and the test cannot
    // go green on a different draw. The early ones land inside the magic and the header, the rest
    // across whatever the file holds.
    std::vector<std::uintmax_t> lengths {0U, 1U, 4U, 8U, 12U};
    for (int part = 1; part < 10; ++part)
    {
      lengths.push_back(fileSize * static_cast<std::uintmax_t>(part) / 10U);
    }
    if (fileSize > 0U)
    {
      lengths.push_back(fileSize - 1U);
    }

    // A small file collapses several of those fractions onto the same offset, and each case names its
    // own directory, so the duplicates would copy over one another.
    std::sort(lengths.begin(), lengths.end());
    lengths.erase(std::unique(lengths.begin(), lengths.end()), lengths.end());

    for (const auto length: lengths)
    {
      if (length > fileSize)
      {
        continue;
      }

      const auto candidate = tempDir.path() / ("cut_" + std::string(fileName) + "_" + std::to_string(length));
      copyArchiveTo(intact, candidate);
      std::filesystem::resize_file(candidate / std::string(fileName), length);

      const auto entries = countEntries(candidate, kernel);
      if (entries.has_value())
      {
        EXPECT_LE(*entries, *full) << "cutting '" << fileName << "' to " << length
                                   << " bytes produced more entries than the whole archive";
      }
    }
  }
}

/// @test
/// A single flipped byte anywhere in any archive file is read or refused, and never yields more entries
/// than the whole archive does.
///
/// Truncation only ever removes. This changes bytes in place, which is how a length or a count field
/// comes to claim more than the file holds -- the shape that walks a reader past the end rather than
/// stopping it short.
TEST(InputTest, ASingleFlippedByteIsReadOrRefused)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");

  std::filesystem::path intact;
  {
    intact = writeSweepArchive(tempDir.path(), kernel);
  }

  const auto full = countEntries(intact, kernel);
  ASSERT_TRUE(full.has_value()) << "the intact archive could not be read, so the sweep proves nothing";

  for (const auto& fileName: archiveFileNames)
  {
    const auto target = intact / std::string(fileName);
    const auto fileSize = std::filesystem::file_size(target);

    std::vector<std::uintmax_t> positions {0U, 3U, 4U, 5U, 8U};
    for (int part = 1; part < 8; ++part)
    {
      positions.push_back(fileSize * static_cast<std::uintmax_t>(part) / 8U);
    }

    std::sort(positions.begin(), positions.end());
    positions.erase(std::unique(positions.begin(), positions.end()), positions.end());

    for (const auto position: positions)
    {
      if (position >= fileSize)
      {
        continue;
      }

      const auto candidate = tempDir.path() / ("flip_" + std::string(fileName) + "_" + std::to_string(position));
      copyArchiveTo(intact, candidate);

      {
        std::fstream file(candidate / std::string(fileName), std::ios::binary | std::ios::in | std::ios::out);
        ASSERT_TRUE(file.is_open());
        file.seekg(static_cast<std::streamoff>(position));
        char byte = 0;
        file.read(&byte, 1);
        file.seekp(static_cast<std::streamoff>(position));
        const char flipped = static_cast<char>(~static_cast<unsigned char>(byte));
        file.write(&flipped, 1);
      }

      const auto entries = countEntries(candidate, kernel);
      if (entries.has_value())
      {
        EXPECT_LE(*entries, *full) << "flipping byte " << position << " of '" << fileName
                                   << "' produced more entries than the whole archive";
      }
    }
  }
}

/// How many entries a cursor still gives. Goes on past the end once, which has to stay the end.
template <typename CursorType>
[[nodiscard]] static int countFrom(CursorType cursor)
{
  int entries = 0;
  for (++cursor; !cursor.atEnd(); ++cursor)
  {
    ++entries;
  }

  ++cursor;
  EXPECT_TRUE(cursor.atEnd());
  return entries;
}

/// @test
/// An entry that claims more bytes than its file still holds ends the reading, as in a file that was cut off there.
/// Every kind of cursor gives the entries before it.
/// @requirements(SEN-364)
TEST(InputTest, AnEntryLargerThanTheRestOfItsFileEndsTheReading)
{
  TempDir tempDir;
  SingleClassSetup setup;
  const auto archive = makeArchivePath("test", tempDir);
  {
    Output output(makeArchiveSettings("test", tempDir), []() {});
    output.creation(setup.kernel->getTime(), makeObjectInfo(setup.object), true);
    setup.kernel->step();
    output.keyframe(setup.kernel->getTime(), {makeObjectInfo(setup.object)});
    setup.kernel->step();
    output.deletion(setup.kernel->getTime(), setup.object->getId());

    for (int i = 0; i < 2; ++i)
    {
      ::sen::kernel::Buffer annotation;
      annotation.resize(sizeof(int32_t));
      output.annotation(setup.kernel->getTime(), sen::Int32Type::get().type(), std::move(annotation));
    }
  }

  // reads with every cursor: all entries, those from the keyframe on, those of the object, the annotations
  const auto countAll = [&archive, &setup]() -> std::array<int, 4U>
  {
    Input input(archive.string(), setup.kernel->getTypes());
    return {countFrom(input.begin()),
            countFrom(input.at(input.getAllKeyframeIndexes()[0])),
            countFrom(input.makeCursor(input.getObjectIndexDefinitions()[0])),
            countFrom(input.annotationsBegin())};
  };

  {
    const RequestedBytes requested;
    EXPECT_EQ(countAll(), (std::array<int, 4U> {3, 2, 2, 2}));
    EXPECT_LT(requested.get(), requestBound);
    EXPECT_EQ(requested.get() > 0U, RequestedBytes::isAvailable()) << "what the library allocates is not seen";
  }

  // each entry starts with its size, so the next one follows from it
  const auto runtime = archive / runtimeFileName;
  const auto keyframe = firstEntryOffset + 4 + readUInt32At(runtime, firstEntryOffset);
  const auto deletion = keyframe + 4 + readUInt32At(runtime, keyframe);
  const auto annotations = archive / annotationsFileName;
  const auto lastAnnotation = firstEntryOffset + 4 + readUInt32At(annotations, firstEntryOffset);

  struct Damage
  {
    std::filesystem::path file;
    std::streamoff entry;
    std::array<int, 4U> entriesLeft;
  };
  const std::vector<Damage> damages {
    {runtime, keyframe, {1, 0, 2, 2}}, {runtime, deletion, {2, 1, 1, 2}}, {annotations, lastAnnotation, {3, 2, 2, 1}}};

  for (const auto& [file, entry, entriesLeft]: damages)
  {
    const auto rightSize = readUInt32At(file, entry);
    const auto restOfFile = static_cast<uint32_t>(std::filesystem::file_size(file)) - static_cast<uint32_t>(entry) - 4U;
    for (const auto size: {restOfFile + 1U, 0x04000000U, 0xffffffffU})
    {
      writeUInt32At(file, entry, size);
      const RequestedBytes requested;
      EXPECT_EQ(countAll(), entriesLeft) << size << " bytes claimed at " << entry << " of " << file;
      EXPECT_LT(requested.get(), requestBound) << size << " bytes claimed at " << entry << " of " << file;
    }
    writeUInt32At(file, entry, rightSize);
  }

  EXPECT_EQ(countAll(), (std::array<int, 4U> {3, 2, 2, 2})) << "the archive was not put back as it was";
}

/// @test
/// Entries of several megabytes are read whole, also the last one, which reaches to the end of its file.
/// @requirements(SEN-364)
TEST(InputTest, EntriesOfSeveralMegabytesAreReadWhole)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");
  const auto archive = createValidArchive(tempDir.path(), kernel);

  constexpr std::size_t manyBytes = 3U * 1024U * 1024U;
  const std::vector<std::vector<uint8_t>> written {
    std::vector<uint8_t>(manyBytes, 1U), std::vector<uint8_t>(4U, 2U), std::vector<uint8_t>(manyBytes + 1U, 3U)};

  Input input(archive.string(), kernel.getTypes());
  for (auto value: written)
  {
    input.addAnnotation(kernel.getTime(), sen::Int32Type::get().type(), std::move(value));
  }

  std::vector<std::vector<uint8_t>> read;
  auto cursor = input.annotationsBegin();
  for (++cursor; !cursor.atEnd(); ++cursor)
  {
    const auto value = std::get<Annotation>(cursor.get().payload).getValueAsBuffer();
    read.emplace_back(value.begin(), value.end());
  }
  EXPECT_TRUE(read == written);
}

/// @test
/// A keyframe that claims an unpacked size other than its own is refused.
/// @requirements(SEN-364)
TEST(InputTest, AKeyframeWithAnUnpackedSizeThatCannotBeIsRefused)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");
  const auto archive = createValidArchive(tempDir.path(), kernel);

  // the size of the entry and its kind come before the unpacked size, the packed bytes and their number after it
  const auto runtime = archive / runtimeFileName;
  constexpr auto unpackedSizeOffset = firstEntryOffset + 8;
  const auto unpackedSize = readUInt32At(runtime, unpackedSizeOffset);
  const auto packedSize = readUInt32At(runtime, unpackedSizeOffset + 4);

  Input input(archive.string(), kernel.getTypes());
  EXPECT_EQ(countFrom(input.begin()), 1);

  for (const auto size: {unpackedSize + 1U, packedSize * 255U + 1U, 0x04000000U, 0x7e000000U, 0xffffffffU})
  {
    writeUInt32At(runtime, unpackedSizeOffset, size);
    auto cursor = input.begin();
    const RequestedBytes requested;
    try
    {
      ++cursor;
      ADD_FAILURE() << "the keyframe was read with an unpacked size of " << size << " bytes";
    }
    catch (const std::exception& error)
    {
      EXPECT_STREQ(error.what(), "could not correctly decompress buffer");
    }
    EXPECT_LT(requested.get(), requestBound) << "the keyframe claims " << size << " bytes";
  }
}

/// @test
/// The indexes are read as they are, whatever numbers of keyframes and of indexed objects the summary gives.
/// @requirements(SEN-364)
TEST(InputTest, TheIndexesAreReadWhateverTheSummaryCounts)
{
  TempDir tempDir;
  SingleClassSetup setup;
  const auto archive = makeArchivePath("test", tempDir);
  {
    Output output(makeArchiveSettings("test", tempDir), []() {});
    output.creation(setup.kernel->getTime(), makeObjectInfo(setup.object), true);
    output.keyframe(setup.kernel->getTime(), {makeObjectInfo(setup.object)});
  }

  // the counts follow the times of the first and the last entry
  constexpr auto keyframeCountOffset = firstEntryOffset + 16;
  constexpr auto indexedObjectCountOffset = keyframeCountOffset + 16;

  for (const auto offset: {keyframeCountOffset, indexedObjectCountOffset})
  {
    ASSERT_EQ(readUInt32At(archive / summaryFileName, offset), 1U);
    for (const auto count: {0x00100000U, 0xffffffffU})
    {
      writeUInt32At(archive / summaryFileName, offset, count);
      const RequestedBytes requested;
      Input input(archive.string(), setup.kernel->getTypes());
      EXPECT_EQ(input.getAllKeyframeIndexes().size(), 1U);
      EXPECT_EQ(input.getObjectIndexDefinitions().size(), 1U);
      EXPECT_LT(requested.get(), requestBound) << "the summary claims " << count;
    }
    writeUInt32At(archive / summaryFileName, offset, 1U);
  }
}

/// Reads every part of an archive and returns the complaint if the read was refused, or nothing if it
/// was accepted. It has to touch all five files: the two cursors leave the indexes file alone, which is
/// opened only when an index is asked for, so a check on that file is invisible to a plain walk.
static std::optional<std::string> refusalFromFullRead(const std::filesystem::path& archive,
                                                      sen::kernel::TestKernel& kernel)
{
  try
  {
    Input input(archive.string(), kernel.getTypes());

    for (auto cursor = input.begin(); !cursor.atEnd();)
    {
      ++cursor;
    }

    for (auto cursor = input.annotationsBegin(); !cursor.atEnd();)
    {
      ++cursor;
    }

    std::ignore = input.getObjectIndexDefinitions();

    const auto keyframes = input.getAllKeyframeIndexes();
    if (!keyframes.empty())
    {
      for (auto cursor = input.at(keyframes[0]); !cursor.atEnd();)
      {
        ++cursor;
      }
    }

    return std::nullopt;
  }
  catch (const std::exception& error)
  {
    return std::string(error.what());
  }
}

/// @test
/// An archive whose header declares a layout this build does not know is refused, and says so.
///
/// Every archive that exists carries version 1, so this is about the day a second layout lands. Until
/// then the field was written and never read, which the flipped-byte sweep above shows by accident: it
/// inverts bytes 4 and 5 of every file and the archive still reads in full. That matters because the
/// format has no framing that would catch a layout change on its own -- the same sweep shows single-byte
/// damage is often accepted -- so a newer file met by an older reader would produce wrong data rather
/// than a refusal.
///
/// The version is a u32 at bytes 4-7 of every file, immediately after the magic, so the test patches a
/// written archive rather than needing a writer for a layout nobody has. Raising the first byte of the
/// field by one gives an unknown version whichever way round the bytes are stored, which is why the
/// assertion names the phrase and not the number.
TEST(InputTest, AnArchiveDeclaringAnUnknownLayoutVersionIsRefused)
{
  TempDir tempDir;
  auto kernel = sen::kernel::TestKernel::fromYamlString("");

  const auto intact = writeSweepArchive(tempDir.path(), kernel);
  ASSERT_FALSE(refusalFromFullRead(intact, kernel).has_value())
    << "the intact archive was refused, so this proves nothing";

  for (const auto& fileName: archiveFileNames)
  {
    const auto candidate = tempDir.path() / ("version_" + std::string(fileName));
    copyArchiveTo(intact, candidate);

    const auto target = candidate / std::string(fileName);
    {
      std::fstream file(target, std::ios::binary | std::ios::in | std::ios::out);
      ASSERT_TRUE(file.is_open()) << "could not open '" << target.string() << "'";

      const auto versionOffset = static_cast<std::streamoff>(sizeof(uint32_t));
      file.seekg(versionOffset);
      char byte = 0;
      ASSERT_TRUE(file.read(&byte, 1)) << "could not read the version field of '" << fileName << "'";

      const char raised = static_cast<char>(static_cast<unsigned char>(byte) + 1U);
      file.seekp(versionOffset);
      ASSERT_TRUE(file.write(&raised, 1)) << "could not patch the version field of '" << fileName << "'";
    }

    const auto message = refusalFromFullRead(candidate, kernel);
    ASSERT_TRUE(message.has_value()) << "an archive declaring an unknown layout in '" << fileName << "' was read";
    EXPECT_NE(message->find("unsupported archive version"), std::string::npos)
      << "refused, but not as an unsupported version: " << *message;
  }
}

}  // namespace sen::db::test
