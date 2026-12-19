// === recordings_test.cpp =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// test support
#include "recording_fixture.h"
#include "test_support.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/var.h"

// google test
#include <gtest/gtest.h>

// std
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using sen_c_fixture::TempFolder;

constexpr int64_t oneSecond = 1'000'000'000;

[[nodiscard]] int64_t at(int64_t secondsAfterStart)
{
  return (sen::c::test::recordingStart + secondsAfterStart) * oneSecond;
}

//--------------------------------------------------------------------------------------------------------------
// Reading what the entries write
//--------------------------------------------------------------------------------------------------------------

/// Reads what an entry wrote, failing the test's expectation by throwing on anything short.
class Reader
{
public:
  explicit Reader(const std::vector<uint8_t>& bytes): bytes_(bytes) {}

  [[nodiscard]] bool atEnd() const noexcept { return at_ == bytes_.size(); }

  template <typename T>
  [[nodiscard]] T read()
  {
    need(sizeof(T));
    T value {};
    std::memcpy(&value, bytes_.data() + at_, sizeof(T));  // the host is little-endian, as the encoding is
    at_ += sizeof(T);
    return value;
  }

  [[nodiscard]] std::string string()
  {
    const auto count = read<uint32_t>();
    need(count);
    std::string text(reinterpret_cast<const char*>(bytes_.data() + at_), count);  // NOLINT
    at_ += count;
    return text;
  }

  [[nodiscard]] std::vector<uint8_t> bytes()
  {
    const auto count = read<uint32_t>();
    need(count);
    std::vector<uint8_t> out(bytes_.begin() + static_cast<std::ptrdiff_t>(at_),
                             bytes_.begin() + static_cast<std::ptrdiff_t>(at_ + count));
    at_ += count;
    return out;
  }

  /// A value read by name, back as the Var it was written from.
  [[nodiscard]] sen::Var value()
  {
    switch (read<uint8_t>())
    {
      case SEN_VALUE_EMPTY:
        return {};
      case SEN_VALUE_BOOL:
        return read<uint8_t>() != 0U;
      case SEN_VALUE_U8:
        return read<uint8_t>();
      case SEN_VALUE_I16:
        return read<int16_t>();
      case SEN_VALUE_U16:
        return read<uint16_t>();
      case SEN_VALUE_I32:
        return read<int32_t>();
      case SEN_VALUE_U32:
        return read<uint32_t>();
      case SEN_VALUE_I64:
        return read<int64_t>();
      case SEN_VALUE_U64:
        return read<uint64_t>();
      case SEN_VALUE_F32:
        return read<float32_t>();
      case SEN_VALUE_F64:
        return read<float64_t>();
      case SEN_VALUE_DURATION:
        return sen::Duration(std::chrono::nanoseconds(read<int64_t>()));
      case SEN_VALUE_TIMESTAMP:
        return sen::TimeStamp(sen::Duration(std::chrono::nanoseconds(read<int64_t>())));
      case SEN_VALUE_STRING:
        return string();
      case SEN_VALUE_LIST:
      {
        sen::VarList list;
        for (auto count = read<uint32_t>(); count > 0U; --count)
        {
          list.push_back(value());
        }
        return list;
      }
      case SEN_VALUE_MAP:
      {
        sen::VarMap map;
        std::string previous;
        for (auto count = read<uint32_t>(); count > 0U; --count)
        {
          auto key = string();
          if (!map.empty() && !(previous < key))
          {
            throw std::runtime_error("a map's keys are not in the order of their bytes");
          }
          previous = key;
          map.try_emplace(std::move(key), value());
        }
        return map;
      }
      default:
        throw std::runtime_error("a value of an unknown kind");
    }
  }

private:
  void need(std::size_t count) const
  {
    if (bytes_.size() - at_ < count)
    {
      throw std::runtime_error("the bytes end early");
    }
  }

  const std::vector<uint8_t>& bytes_;
  std::size_t at_ = 0U;
};

/// One sized read: ask with a small buffer, check the refusal, then read with what it needed.
template <typename Entry>
[[nodiscard]] std::vector<uint8_t> sized(Entry&& entry, sen_status* status = nullptr)
{
  std::vector<uint8_t> buffer(1U);
  size_t needed = 0U;
  sen_status first = entry(buffer.data(), buffer.size(), &needed);
  if (first == SEN_E_BUFFER_TOO_SMALL)
  {
    buffer.resize(needed);
    first = entry(buffer.data(), buffer.size(), &needed);
  }
  if (status != nullptr)
  {
    *status = first;
  }
  else
  {
    EXPECT_EQ(first, SEN_OK) << sen_last_error();
  }
  buffer.resize(first == SEN_OK ? needed : 0U);
  return buffer;
}

[[nodiscard]] sen::Var valueOf(const std::vector<uint8_t>& bytes)
{
  Reader reader(bytes);
  auto var = reader.value();
  EXPECT_TRUE(reader.atEnd()) << "bytes are left over after the value";
  return var;
}

[[nodiscard]] const sen::Var& field(const sen::Var& map, const std::string& key)
{
  const auto& fields = map.get<sen::VarMap>();
  const auto found = fields.find(key);
  if (found == fields.end())
  {
    throw std::runtime_error("no field " + key);
  }
  return found->second;
}

/// A numbered type, as sen_recording_type_info gives it.
struct TypeInfo
{
  std::string name;
  std::vector<std::string> propertyNames;
  std::vector<uint32_t> propertyIds;
  std::vector<uint32_t> propertyTypes;
};

[[nodiscard]] TypeInfo typeInfo(sen_recording rec, uint32_t type)
{
  const auto info = valueOf(sized([&](uint8_t* out, size_t cap, size_t* needed)
                                  { return sen_recording_type_info(rec, type, out, cap, needed); }));
  TypeInfo result;
  result.name = field(info, "name").get<std::string>();
  for (const auto& property: field(info, "properties").get<sen::VarList>())
  {
    result.propertyNames.push_back(field(property, "name").get<std::string>());
    result.propertyIds.push_back(field(property, "id").get<uint32_t>());
    result.propertyTypes.push_back(field(property, "type").get<uint32_t>());
  }
  return result;
}

[[nodiscard]] sen::Var valueAs(sen_recording rec, uint32_t type, const std::vector<uint8_t>& bytes)
{
  return valueOf(sized([&](uint8_t* out, size_t cap, size_t* needed)
                       { return sen_recording_value(rec, type, bytes.data(), bytes.size(), out, cap, needed); }));
}

/// A snapshot as an entry's detail writes it.
struct Snapshot
{
  uint32_t objectId = 0U;
  std::string name;
  std::string session;
  std::string bus;
  uint32_t classType = 0U;
  std::vector<std::vector<uint8_t>> properties;
};

[[nodiscard]] Snapshot snapshotFrom(Reader& reader)
{
  Snapshot snapshot;
  snapshot.objectId = reader.read<uint32_t>();
  snapshot.name = reader.string();
  snapshot.session = reader.string();
  snapshot.bus = reader.string();
  snapshot.classType = reader.read<uint32_t>();
  for (auto count = reader.read<uint32_t>(); count > 0U; --count)
  {
    snapshot.properties.push_back(reader.bytes());
  }
  return snapshot;
}

/// A snapshot's properties read by name, keyed by property name.
[[nodiscard]] sen::VarMap valuesOf(sen_recording rec, const Snapshot& snapshot)
{
  const auto info = typeInfo(rec, snapshot.classType);
  EXPECT_EQ(info.propertyNames.size(), snapshot.properties.size());
  sen::VarMap values;
  for (std::size_t i = 0U; i < info.propertyNames.size() && i < snapshot.properties.size(); ++i)
  {
    values.try_emplace(info.propertyNames[i], valueAs(rec, info.propertyTypes[i], snapshot.properties[i]));
  }
  return values;
}

/// An entry and its detail.
struct Entry
{
  sen_recording_entry info {};
  std::vector<uint8_t> detail;
};

[[nodiscard]] Entry advance(sen_recording_cursor cursor)
{
  Entry entry;
  entry.info.size = sizeof(sen_recording_entry);
  EXPECT_EQ(sen_recording_cursor_advance(cursor, &entry.info), SEN_OK) << sen_last_error();
  entry.detail = sized([&](uint8_t* out, size_t cap, size_t* needed)
                       { return sen_recording_cursor_detail(cursor, out, cap, needed); });
  EXPECT_EQ(entry.detail.size(), entry.info.detail_size);
  return entry;
}

[[nodiscard]] std::vector<Entry> walk(sen_recording_cursor cursor)
{
  std::vector<Entry> entries;
  for (int guard = 0; guard < 100; ++guard)  // NOLINT(readability-magic-numbers)
  {
    entries.push_back(advance(cursor));
    if (entries.back().info.kind == SEN_RECORDING_ENTRY_END)
    {
      break;
    }
  }
  return entries;
}

[[nodiscard]] std::vector<int32_t> kindsOf(const std::vector<Entry>& entries)
{
  std::vector<int32_t> kinds;
  kinds.reserve(entries.size());
  for (const auto& entry: entries)
  {
    kinds.push_back(entry.info.kind);
  }
  return kinds;
}

//--------------------------------------------------------------------------------------------------------------
// The recording
//--------------------------------------------------------------------------------------------------------------

class SenCRecording: public ::testing::Test
{
protected:
  static void SetUpTestSuite()
  {
    folder_ = new TempFolder();  // NOLINT(cppcoreguidelines-owning-memory)
    sen::c::test::writeRecording(folder_->path());
  }

  static void TearDownTestSuite()
  {
    delete folder_;  // NOLINT(cppcoreguidelines-owning-memory)
    folder_ = nullptr;
  }

  void SetUp() override { ASSERT_EQ(sen_recording_open(path().string().c_str(), &rec_), SEN_OK) << sen_last_error(); }

  void TearDown() override
  {
    if (rec_ != nullptr)
    {
      EXPECT_EQ(sen_recording_release(rec_), SEN_OK);
    }
  }

  [[nodiscard]] static std::filesystem::path path() { return folder_->path() / sen::c::test::recordingName; }

  [[nodiscard]] sen_recording_cursor begin() const
  {
    sen_recording_cursor cursor = nullptr;
    EXPECT_EQ(sen_recording_cursor_begin(rec_, &cursor), SEN_OK) << sen_last_error();
    return cursor;
  }

  [[nodiscard]] sen::Var objects() const
  {
    return valueOf(sized([this](uint8_t* out, size_t cap, size_t* needed)
                         { return sen_recording_objects(rec_, out, cap, needed); }));
  }

  [[nodiscard]] sen::Var keyframes() const
  {
    return valueOf(sized([this](uint8_t* out, size_t cap, size_t* needed)
                         { return sen_recording_keyframes(rec_, out, cap, needed); }));
  }

  [[nodiscard]] uint32_t indexIdOf(const std::string& name) const
  {
    const sen::Var list = objects();
    for (const auto& object: list.get<sen::VarList>())
    {
      if (field(object, "name").get<std::string>() == name)
      {
        return field(object, "indexId").get<uint32_t>();
      }
    }
    throw std::runtime_error("no indexed object named " + name);
  }

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  static TempFolder* folder_;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
  sen_recording rec_ = nullptr;
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

TempFolder* SenCRecording::folder_ = nullptr;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

/// alpha's values as it was recorded, before its label changed.
[[nodiscard]] sen::VarMap alphaValues()
{
  sen::VarMap values;
  values.try_emplace("mode", std::string("busy"));
  values.try_emplace("where", sen::VarMap {{"x", 1.5}, {"y", -2.0}});
  values.try_emplace("reading", sen::VarMap {{"type", std::string("string")}, {"value", std::string("hot")}});
  values.try_emplace("samples",
                     sen::VarList {static_cast<uint16_t>(3U), static_cast<uint16_t>(5U), static_cast<uint16_t>(8U)});
  values.try_emplace("note", sen::Var {});
  values.try_emplace("height", 12.5F);
  values.try_emplace("armed", true);
  values.try_emplace("tilt", static_cast<int16_t>(-7));
  values.try_emplace("serial", static_cast<uint64_t>(18000000000000000000ULL));
  values.try_emplace("label", std::string("alpha"));
  values.try_emplace("stamp", sen::TimeStamp(sen::Duration(std::chrono::nanoseconds(at(42)))));
  values.try_emplace("elapsed", sen::Duration(std::chrono::milliseconds(1250)));
  return values;
}

//--------------------------------------------------------------------------------------------------------------
// Opening and releasing
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies opening refuses a null path or out, a missing folder as not found and naming it, and a folder that is
/// not a recording, writing no handle for either folder; and that releasing a null handle of either kind is refused.
TEST(SenCRecordingOpen, RefusesWhatIsNotARecording)
{
  sen_recording rec = nullptr;
  EXPECT_EQ(sen_recording_open(nullptr, &rec), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_recording_open("somewhere", nullptr), SEN_E_INVALID_ARGUMENT);

  TempFolder empty;
  const auto missing = (empty.path() / "missing").string();
  EXPECT_EQ(sen_recording_open(missing.c_str(), &rec), SEN_E_NOT_FOUND);
  EXPECT_EQ(rec, nullptr);
  EXPECT_NE(std::string(sen_last_error()).find("missing"), std::string::npos) << sen_last_error();

  EXPECT_EQ(sen_recording_open(empty.path().string().c_str(), &rec), SEN_E_REFUSED);
  EXPECT_EQ(rec, nullptr);
  EXPECT_FALSE(std::string(sen_last_error()).empty());

  EXPECT_EQ(sen_recording_release(nullptr), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_recording_cursor_release(nullptr), SEN_E_INVALID_ARGUMENT);
}

/// @test
/// Verifies a cursor passed where a recording is expected, and a recording passed where a cursor is, is refused.
TEST_F(SenCRecording, RefusesAHandleOfTheOtherKind)
{
  sen_recording_cursor cursor = begin();
  ASSERT_NE(cursor, nullptr);

  // Each kind of handle starts with its own tag, so one passed as the other is refused before it is used.
  EXPECT_EQ(sen_recording_release(reinterpret_cast<sen_recording>(cursor)), SEN_E_INVALID_ARGUMENT);  // NOLINT
  EXPECT_EQ(sen_recording_cursor_release(reinterpret_cast<sen_recording_cursor>(rec_)),               // NOLINT
            SEN_E_INVALID_ARGUMENT);
  sen_recording_summary summary {};
  summary.size = sizeof(summary);
  EXPECT_EQ(sen_recording_summary_get(reinterpret_cast<sen_recording>(cursor), &summary),  // NOLINT
            SEN_E_INVALID_ARGUMENT);

  EXPECT_EQ(sen_recording_cursor_release(cursor), SEN_OK);
}

/// @test
/// Verifies a cursor reads every entry to the end after its recording's handle is released.
TEST_F(SenCRecording, ACursorKeepsReadingAfterItsRecordingIsReleased)
{
  sen_recording_cursor cursor = begin();
  ASSERT_EQ(sen_recording_release(rec_), SEN_OK);
  rec_ = nullptr;

  const auto entries = walk(cursor);
  ASSERT_EQ(entries.size(), 8U);
  EXPECT_EQ(entries.back().info.kind, SEN_RECORDING_ENTRY_END);
  EXPECT_EQ(sen_recording_cursor_release(cursor), SEN_OK);
}

//--------------------------------------------------------------------------------------------------------------
// Summary, types and indexes
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the summary refuses a short struct and, into a whole one, writes the recording's first and last times
/// and its keyframe, object, annotation, indexed object and type counts.
TEST_F(SenCRecording, SummaryCountsWhatWasWritten)
{
  sen_recording_summary summary {};
  summary.size = 8U;
  EXPECT_EQ(sen_recording_summary_get(rec_, &summary), SEN_E_INVALID_ARGUMENT);

  summary.size = sizeof(summary);
  ASSERT_EQ(sen_recording_summary_get(rec_, &summary), SEN_OK) << sen_last_error();
  EXPECT_EQ(summary.size, sizeof(summary));
  EXPECT_EQ(summary.first_time, at(0));
  EXPECT_EQ(summary.last_time, at(5));
  EXPECT_EQ(summary.keyframe_count, 2U);
  EXPECT_EQ(summary.object_count, 2U);
  EXPECT_EQ(summary.annotation_count, 4U);
  EXPECT_EQ(summary.indexed_object_count, 2U);
  EXPECT_GE(summary.type_count, 3U) << "the two classes and the struct the type listing finds, and the types they use";
}

/// @test
/// Verifies the type names are listed in order with the recorded classes and struct among them, that a class is
/// described by name with its parent, and that an unknown name is not found.
TEST_F(SenCRecording, TypesAreListedAndDescribedByName)
{
  const auto names = valueOf(sized([this](uint8_t* out, size_t cap, size_t* needed)
                                   { return sen_recording_type_names(rec_, out, cap, needed); }))
                       .get<sen::VarList>();
  std::vector<std::string> listed;
  listed.reserve(names.size());
  for (const auto& name: names)
  {
    listed.push_back(name.get<std::string>());
  }
  EXPECT_TRUE(std::is_sorted(listed.begin(), listed.end()));
  EXPECT_NE(std::find(listed.begin(), listed.end(), "sen_c_recorded.Recorded"), listed.end());
  EXPECT_NE(std::find(listed.begin(), listed.end(), "sen_c_recorded.RecordedChild"), listed.end());
  EXPECT_NE(std::find(listed.begin(), listed.end(), "sen_c_recorded.Point"), listed.end());

  const auto spec =
    valueOf(sized([this](uint8_t* out, size_t cap, size_t* needed)
                  { return sen_recording_type_describe(rec_, "sen_c_recorded.RecordedChild", out, cap, needed); }));
  EXPECT_EQ(field(spec, "qualifiedName").get<std::string>(), "sen_c_recorded.RecordedChild");
  const auto& data = field(spec, "data");
  EXPECT_EQ(field(data, "type").get<std::string>(), "sen.kernel.ClassTypeSpec");
  const auto& parents = field(field(data, "value"), "parents").get<sen::VarList>();
  ASSERT_EQ(parents.size(), 1U);
  EXPECT_EQ(parents[0].get<std::string>(), "sen_c_recorded.Recorded");

  sen_status status = SEN_OK;
  std::ignore = sized([this](uint8_t* out, size_t cap, size_t* needed)
                      { return sen_recording_type_describe(rec_, "sen_c_recorded.Missing", out, cap, needed); },
                      &status);
  EXPECT_EQ(status, SEN_E_NOT_FOUND);
}

/// @test
/// Verifies the indexes list each object with its session, bus and type and each keyframe with its time, and that
/// the keyframe nearest an instant is found before or after it, the later one on a tie.
TEST_F(SenCRecording, IndexesListTheObjectsAndTheKeyframes)
{
  const auto listed = objects().get<sen::VarList>();
  ASSERT_EQ(listed.size(), 2U);
  for (const auto& object: listed)
  {
    const auto name = field(object, "name").get<std::string>();
    EXPECT_EQ(field(object, "session").get<std::string>(), "local");
    EXPECT_EQ(field(object, "bus").get<std::string>(), "recorded");
    EXPECT_EQ(field(object, "type").get<std::string>(),
              name == "alpha" ? "sen_c_recorded.Recorded" : "sen_c_recorded.RecordedChild");
  }

  const auto frames = keyframes().get<sen::VarList>();
  ASSERT_EQ(frames.size(), 2U);
  const auto firstTime = field(frames[0], "time").get<sen::TimeStamp>().sinceEpoch().getNanoseconds();
  const auto secondTime = field(frames[1], "time").get<sen::TimeStamp>().sinceEpoch().getNanoseconds();
  EXPECT_EQ(firstTime, at(1));
  EXPECT_EQ(secondTime, at(5));
  const auto secondOffset = field(frames[1], "offset").get<uint64_t>();

  // The nearest keyframe, before or after, the later one on a tie.
  sen_bool found = 0U;
  uint64_t offset = 0U;
  sen_timestamp_ns time = 0;
  ASSERT_EQ(sen_recording_keyframe_nearest(rec_, at(2), &found, &offset, &time), SEN_OK) << sen_last_error();
  EXPECT_EQ(found, 1U);
  EXPECT_EQ(time, at(1));
  ASSERT_EQ(sen_recording_keyframe_nearest(rec_, at(3), &found, &offset, &time), SEN_OK);
  EXPECT_EQ(time, at(5));
  EXPECT_EQ(offset, secondOffset);
  ASSERT_EQ(sen_recording_keyframe_nearest(rec_, at(3) + oneSecond / 2, &found, &offset, &time), SEN_OK);
  EXPECT_EQ(time, at(5));
}

/// @test
/// Verifies an index file cut short is refused at every read of the indexes, with the same message once the file is
/// whole again, while the runtime data still reads.
TEST(SenCRecordingIndexes, AnIndexFileThatDoesNotReadIsRefusedEveryTime)
{
  TempFolder folder;
  sen::c::test::writeRecording(folder.path());
  const auto recording = folder.path() / sen::c::test::recordingName;
  const auto indexes = recording / "indexes";

  // Its last entry cut short, as while a recorder is still writing it.
  std::vector<char> whole(std::filesystem::file_size(indexes));
  {
    std::ifstream original(indexes, std::ios::binary);
    original.read(whole.data(), static_cast<std::streamsize>(whole.size()));
    ASSERT_TRUE(original.good()) << "could not read " << indexes;
  }
  std::filesystem::resize_file(indexes, whole.size() - 1U);

  sen_recording rec = nullptr;
  ASSERT_EQ(sen_recording_open(recording.string().c_str(), &rec), SEN_OK) << sen_last_error();

  sen_status status = SEN_OK;
  std::ignore = sized(
    [rec](uint8_t* out, size_t cap, size_t* needed) { return sen_recording_objects(rec, out, cap, needed); }, &status);
  EXPECT_EQ(status, SEN_E_REFUSED);
  const std::string first = sen_last_error();
  EXPECT_FALSE(first.empty());

  // Whole again, it is still refused: a second read would add to what the first one read before it failed.
  {
    std::ofstream restored(indexes, std::ios::binary | std::ios::trunc);
    restored.write(whole.data(), static_cast<std::streamsize>(whole.size()));
    restored.close();
    ASSERT_TRUE(restored.good()) << "could not rewrite " << indexes;
  }
  std::ignore =
    sized([rec](uint8_t* out, size_t cap, size_t* needed) { return sen_recording_keyframes(rec, out, cap, needed); },
          &status);
  EXPECT_EQ(status, SEN_E_REFUSED);
  EXPECT_EQ(std::string(sen_last_error()), first);

  sen_recording_cursor cursor = nullptr;
  EXPECT_EQ(sen_recording_cursor_object(rec, 0U, &cursor), SEN_E_REFUSED);
  EXPECT_EQ(cursor, nullptr);

  // The runtime data has its own file, which reads.
  ASSERT_EQ(sen_recording_cursor_begin(rec, &cursor), SEN_OK);
  EXPECT_EQ(walk(cursor).size(), 8U);
  EXPECT_EQ(sen_recording_cursor_release(cursor), SEN_OK);
  EXPECT_EQ(sen_recording_release(rec), SEN_OK);
}

//--------------------------------------------------------------------------------------------------------------
// Cursors
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a cursor refuses a short entry struct, has no detail before its first advance, gives every entry in
/// order with its time, object and member, and stays at its end.
TEST_F(SenCRecording, ACursorGivesEveryEntryInOrder)
{
  sen_recording_cursor cursor = begin();

  sen_recording_entry small {};
  small.size = 8U;
  EXPECT_EQ(sen_recording_cursor_advance(cursor, &small), SEN_E_INVALID_ARGUMENT);

  // Before the first advance there is no entry and nothing to read.
  const auto none = sized([cursor](uint8_t* out, size_t cap, size_t* needed)
                          { return sen_recording_cursor_detail(cursor, out, cap, needed); });
  EXPECT_TRUE(none.empty());

  const auto entries = walk(cursor);
  EXPECT_EQ(kindsOf(entries),
            (std::vector<int32_t> {SEN_RECORDING_ENTRY_CREATION,
                                   SEN_RECORDING_ENTRY_CREATION,
                                   SEN_RECORDING_ENTRY_KEYFRAME,
                                   SEN_RECORDING_ENTRY_PROPERTY_CHANGE,
                                   SEN_RECORDING_ENTRY_EVENT,
                                   SEN_RECORDING_ENTRY_DELETION,
                                   SEN_RECORDING_ENTRY_KEYFRAME,
                                   SEN_RECORDING_ENTRY_END}));
  ASSERT_EQ(entries.size(), 8U);
  const std::vector<int64_t> times {at(0), at(0), at(1), at(2), at(3), at(4), at(5)};
  for (std::size_t i = 0U; i < times.size(); ++i)
  {
    EXPECT_EQ(entries[i].info.time, times[i]) << "entry " << i;
  }

  const auto alphaId = entries[0].info.object_id;
  const auto betaId = entries[1].info.object_id;
  EXPECT_NE(alphaId, 0U);
  EXPECT_NE(betaId, 0U);
  EXPECT_NE(alphaId, betaId);
  EXPECT_EQ(entries[2].info.object_id, 0U);
  EXPECT_EQ(entries[3].info.object_id, alphaId);
  EXPECT_EQ(entries[4].info.object_id, alphaId);
  EXPECT_EQ(entries[5].info.object_id, betaId);
  EXPECT_EQ(entries[5].detail.size(), 0U);

  uint32_t labelId = 0U;
  uint32_t movedId = 0U;
  ASSERT_EQ(sen_member_id(SEN_MEMBER_PROPERTY, "label", &labelId), SEN_OK);
  ASSERT_EQ(sen_member_id(SEN_MEMBER_EVENT, "moved", &movedId), SEN_OK);
  EXPECT_EQ(entries[3].info.member_id, labelId);
  EXPECT_EQ(entries[4].info.member_id, movedId);

  // A cursor at its end stays there.
  for (int i = 0; i < 2; ++i)
  {
    const auto after = advance(cursor);
    EXPECT_EQ(after.info.kind, SEN_RECORDING_ENTRY_END);
    EXPECT_TRUE(after.detail.empty());
  }
  EXPECT_EQ(sen_recording_cursor_release(cursor), SEN_OK);
}

/// @test
/// Verifies the snapshots of a creation and of the keyframes carry the object's name, session, bus and class, and
/// that their properties read by name as they were recorded, a child's after its parent's.
TEST_F(SenCRecording, SnapshotsReadByName)
{
  sen_recording_cursor cursor = begin();
  const auto entries = walk(cursor);
  ASSERT_EQ(entries.size(), 8U);
  EXPECT_EQ(sen_recording_cursor_release(cursor), SEN_OK);

  // The creation of alpha.
  Reader creation(entries[0].detail);
  const auto alpha = snapshotFrom(creation);
  EXPECT_TRUE(creation.atEnd());
  EXPECT_EQ(alpha.objectId, entries[0].info.object_id);
  EXPECT_EQ(alpha.name, "alpha");
  EXPECT_EQ(alpha.session, "local");
  EXPECT_EQ(alpha.bus, "recorded");
  EXPECT_EQ(typeInfo(rec_, alpha.classType).name, "sen_c_recorded.Recorded");
  EXPECT_EQ(valuesOf(rec_, alpha), alphaValues());

  // The first keyframe holds both objects; the child's properties come after its parent's.
  Reader keyframe(entries[2].detail);
  ASSERT_EQ(keyframe.read<uint32_t>(), 2U);
  std::vector<Snapshot> snapshots {snapshotFrom(keyframe), snapshotFrom(keyframe)};
  EXPECT_TRUE(keyframe.atEnd());
  const auto& beta = snapshots[0].name == "beta" ? snapshots[0] : snapshots[1];
  const auto betaInfo = typeInfo(rec_, beta.classType);
  EXPECT_EQ(betaInfo.name, "sen_c_recorded.RecordedChild");
  EXPECT_EQ(betaInfo.propertyNames,
            (std::vector<std::string> {"mode",
                                       "where",
                                       "reading",
                                       "samples",
                                       "note",
                                       "height",
                                       "armed",
                                       "tilt",
                                       "serial",
                                       "label",
                                       "stamp",
                                       "elapsed",
                                       "extra"}));
  uint32_t extraId = 0U;
  ASSERT_EQ(sen_member_id(SEN_MEMBER_PROPERTY, "extra", &extraId), SEN_OK);
  EXPECT_EQ(betaInfo.propertyIds.back(), extraId);

  const auto betaValues = valuesOf(rec_, beta);
  EXPECT_EQ(betaValues.at("mode"), sen::Var(std::string("idle")));
  EXPECT_EQ(betaValues.at("reading"), sen::Var(sen::VarMap {{"type", std::string("f64")}, {"value", 2.5}}));
  EXPECT_EQ(betaValues.at("note"), sen::Var(std::string("spare")));
  EXPECT_EQ(betaValues.at("samples"), sen::Var(sen::VarList {}));
  EXPECT_EQ(betaValues.at("extra"), sen::Var(77U));

  // The last keyframe holds alpha with its new label.
  Reader last(entries[6].detail);
  ASSERT_EQ(last.read<uint32_t>(), 1U);
  const auto relabelled = valuesOf(rec_, snapshotFrom(last));
  EXPECT_EQ(relabelled.at("label"), sen::Var(std::string("relabelled")));
}

/// @test
/// Verifies a property change carries the property's name and a value that reads by name, and that an event
/// carries its name and arguments that read by name.
TEST_F(SenCRecording, PropertyChangesAndEventsReadByName)
{
  sen_recording_cursor cursor = begin();
  const auto entries = walk(cursor);
  ASSERT_EQ(entries.size(), 8U);
  EXPECT_EQ(sen_recording_cursor_release(cursor), SEN_OK);

  Reader change(entries[3].detail);
  const auto changeType = change.read<uint32_t>();
  EXPECT_EQ(change.string(), "label");
  const auto changeBytes = change.bytes();
  EXPECT_TRUE(change.atEnd());
  EXPECT_EQ(typeInfo(rec_, changeType).name, "string");
  EXPECT_TRUE(typeInfo(rec_, changeType).propertyNames.empty());
  EXPECT_EQ(valueAs(rec_, changeType, changeBytes), sen::Var(std::string("relabelled")));

  Reader event(entries[4].detail);
  const auto eventNumber = event.read<uint32_t>();
  EXPECT_EQ(event.string(), "moved");
  const auto args = event.bytes();
  EXPECT_TRUE(event.atEnd());
  const auto read =
    valueOf(sized([&](uint8_t* out, size_t cap, size_t* needed)
                  { return sen_recording_event_args(rec_, eventNumber, args.data(), args.size(), out, cap, needed); }));
  EXPECT_EQ(read, sen::Var(sen::VarList {sen::VarMap {{"x", 3.0}, {"y", 4.0}}, std::string("north")}));
}

/// @test
/// Verifies a cursor opened at a keyframe's offset gives that keyframe and then the end, and that an offset with no
/// keyframe is not found.
TEST_F(SenCRecording, AKeyframeCursorStartsAtItsKeyframe)
{
  const auto frames = keyframes().get<sen::VarList>();
  ASSERT_EQ(frames.size(), 2U);
  const auto offset = field(frames[1], "offset").get<uint64_t>();

  sen_recording_cursor cursor = nullptr;
  EXPECT_EQ(sen_recording_cursor_keyframe(rec_, offset + 1U, &cursor), SEN_E_NOT_FOUND);
  EXPECT_EQ(cursor, nullptr);

  ASSERT_EQ(sen_recording_cursor_keyframe(rec_, offset, &cursor), SEN_OK) << sen_last_error();
  const auto entries = walk(cursor);
  EXPECT_EQ(kindsOf(entries), (std::vector<int32_t> {SEN_RECORDING_ENTRY_KEYFRAME, SEN_RECORDING_ENTRY_END}));
  EXPECT_EQ(entries[0].info.time, at(5));
  EXPECT_EQ(sen_recording_cursor_release(cursor), SEN_OK);
}

/// @test
/// Verifies an object's cursor gives only that object's entries, from its creation through its change and its event,
/// and that an unknown index id is not found.
TEST_F(SenCRecording, AnObjectCursorGivesThatObjectsEntriesOnly)
{
  sen_recording_cursor cursor = nullptr;
  EXPECT_EQ(sen_recording_cursor_object(rec_, 1000U, &cursor), SEN_E_NOT_FOUND);  // NOLINT(readability-magic-numbers)
  EXPECT_EQ(cursor, nullptr);

  ASSERT_EQ(sen_recording_cursor_object(rec_, indexIdOf("alpha"), &cursor), SEN_OK) << sen_last_error();
  const auto entries = walk(cursor);
  EXPECT_EQ(sen_recording_cursor_release(cursor), SEN_OK);

  ASSERT_GE(entries.size(), 2U);
  EXPECT_EQ(entries.front().info.kind, SEN_RECORDING_ENTRY_CREATION);
  EXPECT_EQ(entries.back().info.kind, SEN_RECORDING_ENTRY_END);
  bool sawChange = false;
  bool sawEvent = false;
  for (std::size_t i = 0U; i + 1U < entries.size(); ++i)
  {
    EXPECT_EQ(entries[i].info.object_id, entries.front().info.object_id) << "entry " << i;
    sawChange = sawChange || entries[i].info.kind == SEN_RECORDING_ENTRY_PROPERTY_CHANGE;
    sawEvent = sawEvent || entries[i].info.kind == SEN_RECORDING_ENTRY_EVENT;
  }
  EXPECT_TRUE(sawChange);
  EXPECT_TRUE(sawEvent);
}

/// @test
/// Verifies the annotations' cursor gives every annotation in order, each with a type and a value that reads by name:
/// a number, a struct, a variant holding an enum value with no enumerator, and a quantity above its maximum.
TEST_F(SenCRecording, AnnotationsHaveTheirOwnCursor)
{
  sen_recording_cursor cursor = nullptr;
  ASSERT_EQ(sen_recording_cursor_annotations(rec_, &cursor), SEN_OK) << sen_last_error();
  const auto entries = walk(cursor);
  EXPECT_EQ(sen_recording_cursor_release(cursor), SEN_OK);

  EXPECT_EQ(kindsOf(entries),
            (std::vector<int32_t> {SEN_RECORDING_ENTRY_ANNOTATION,
                                   SEN_RECORDING_ENTRY_ANNOTATION,
                                   SEN_RECORDING_ENTRY_ANNOTATION,
                                   SEN_RECORDING_ENTRY_ANNOTATION,
                                   SEN_RECORDING_ENTRY_END}));
  ASSERT_EQ(entries.size(), 5U);
  EXPECT_EQ(entries[0].info.time, at(2));
  EXPECT_EQ(entries[1].info.time, at(3));
  EXPECT_EQ(entries[2].info.time, at(4));
  EXPECT_EQ(entries[3].info.time, at(4));

  Reader number(entries[0].detail);
  const auto numberType = number.read<uint32_t>();
  const auto numberBytes = number.bytes();
  EXPECT_EQ(typeInfo(rec_, numberType).name, "f64");
  EXPECT_EQ(valueAs(rec_, numberType, numberBytes), sen::Var(0.5));

  Reader point(entries[1].detail);
  const auto pointType = point.read<uint32_t>();
  const auto pointBytes = point.bytes();
  EXPECT_EQ(typeInfo(rec_, pointType).name, "sen_c_recorded.Point");
  EXPECT_EQ(valueAs(rec_, pointType, pointBytes), sen::Var(sen::VarMap {{"x", 7.0}, {"y", 8.0}}));

  // A variant keeps its alternative's name when the value inside has no enumerator, and reads as its number.
  Reader choice(entries[2].detail);
  const auto choiceType = choice.read<uint32_t>();
  const auto choiceBytes = choice.bytes();
  EXPECT_EQ(typeInfo(rec_, choiceType).name, "sen_c_recorded.Choice");
  EXPECT_EQ(valueAs(rec_, choiceType, choiceBytes),
            sen::Var(sen::VarMap {{"type", std::string("sen_c_recorded.Mode")}, {"value", static_cast<uint8_t>(7U)}}));

  // A quantity above its maximum reads as recorded, at its own width.
  Reader height(entries[3].detail);
  const auto heightType = height.read<uint32_t>();
  const auto heightBytes = height.bytes();
  EXPECT_EQ(typeInfo(rec_, heightType).name, "sen_c_recorded.Height");
  EXPECT_EQ(valueAs(rec_, heightType, heightBytes), sen::Var(500.0F));
}

//--------------------------------------------------------------------------------------------------------------
// Values
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a value read refuses an unknown type, bytes one short or one long and a null buffer, that the event and
/// type entries refuse an unknown number, and that a short buffer reports what it needs.
TEST_F(SenCRecording, AValueRefusesBytesThatDoNotRead)
{
  sen_recording_cursor cursor = nullptr;
  ASSERT_EQ(sen_recording_cursor_annotations(rec_, &cursor), SEN_OK);
  const auto entry = advance(cursor);
  EXPECT_EQ(sen_recording_cursor_release(cursor), SEN_OK);
  Reader reader(entry.detail);
  const auto type = reader.read<uint32_t>();
  const auto bytes = reader.bytes();
  ASSERT_EQ(bytes.size(), sizeof(float64_t));

  std::vector<uint8_t> out(64U);  // NOLINT(readability-magic-numbers)
  size_t needed = 0U;
  EXPECT_EQ(sen_recording_value(rec_, 1000U, bytes.data(), bytes.size(), out.data(), out.size(), &needed),  // NOLINT
            SEN_E_NOT_FOUND);
  EXPECT_EQ(sen_recording_value(rec_, type, bytes.data(), bytes.size() - 1U, out.data(), out.size(), &needed),
            SEN_E_TYPE_MISMATCH);
  auto longer = bytes;
  longer.push_back(0U);
  EXPECT_EQ(sen_recording_value(rec_, type, longer.data(), longer.size(), out.data(), out.size(), &needed),
            SEN_E_TYPE_MISMATCH);
  EXPECT_EQ(sen_recording_value(rec_, type, nullptr, 1U, out.data(), out.size(), &needed), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(
    sen_recording_event_args(rec_, 1000U, bytes.data(), bytes.size(), out.data(), out.size(), &needed),  // NOLINT
    SEN_E_NOT_FOUND);
  EXPECT_EQ(sen_recording_type_info(rec_, 1000U, out.data(), out.size(), &needed), SEN_E_NOT_FOUND);  // NOLINT

  // A buffer too short says how much it needs and keeps nothing.
  EXPECT_EQ(sen_recording_value(rec_, type, bytes.data(), bytes.size(), out.data(), 4U, &needed),
            SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(needed, 1U + sizeof(float64_t));
}

//--------------------------------------------------------------------------------------------------------------
// Threads
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies cursors of one recording, each on a thread of its own, read every entry at the same time.
TEST_F(SenCRecording, CursorsOfOneRecordingReadOnSeveralThreadsAtOnce)
{
  constexpr int threads = 4;
  constexpr int rounds = 20;
  std::atomic<int> failures {0};
  std::vector<std::thread> readers;
  readers.reserve(threads);
  for (int t = 0; t < threads; ++t)
  {
    readers.emplace_back(
      [this, &failures]()
      {
        for (int round = 0; round < rounds; ++round)
        {
          sen_recording_cursor cursor = nullptr;
          if (sen_recording_cursor_begin(rec_, &cursor) != SEN_OK)
          {
            ++failures;
            return;
          }
          int entries = 0;
          sen_recording_entry entry {};
          entry.size = sizeof(entry);
          do
          {
            if (sen_recording_cursor_advance(cursor, &entry) != SEN_OK)
            {
              ++failures;
              break;
            }
            ++entries;
          } while (entry.kind != SEN_RECORDING_ENTRY_END && entries < 100);  // NOLINT(readability-magic-numbers)
          const bool released = sen_recording_cursor_release(cursor) == SEN_OK;
          if (entries != 8 || !released)
          {
            ++failures;
          }
        }
      });
  }
  for (auto& reader: readers)
  {
    reader.join();
  }
  EXPECT_EQ(failures.load(), 0);
}

}  // namespace
