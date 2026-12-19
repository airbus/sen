// === store_test.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// test support
#include "kernel_fixture.h"
#include "subscription_record_access.h"
#include "test_support.h"

// implementation
#include "handles.h"
#include "objects.h"
#include "subscriptions.h"

// generated
#include "stl/sen_c_model.stl.h"

// sen
#include "sen/core/io/util.h"
#include "sen/core/meta/var.h"
#include "sen/kernel/component_api.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

const char* const plainQuery = "SELECT sen_c_model.Plain FROM local.test";

[[nodiscard]] uint32_t propertyId(const char* name) { return memberId(SEN_MEMBER_PROPERTY, name); }

/// A deep copy of the view, taken on the runner, so a test reads it from its own thread.
struct SetSnap
{
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  uint32_t classId = 0U;
  uint32_t count = 0U;
  uint32_t capacity = 0U;
  std::vector<sen_store_column> columns;
  std::vector<std::vector<uint8_t>> cells;  // per column, count * stride bytes
  std::vector<sen_object_id> ids;
  std::vector<int64_t> commitTimes;
  std::vector<uint32_t> indices;
  std::vector<uint32_t> positions;
  std::vector<uint32_t> generations;
  std::vector<uint8_t> area;
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  [[nodiscard]] const sen_store_column* column(uint32_t propertyId) const
  {
    for (const auto& col: columns)
    {
      if (col.property_id == propertyId)
      {
        return &col;
      }
    }
    return nullptr;
  }

  [[nodiscard]] std::vector<uint8_t> cell(uint32_t propertyId, uint32_t position) const
  {
    for (size_t at = 0U; at < columns.size(); ++at)
    {
      if (columns[at].property_id == propertyId)
      {
        const auto& bytes = cells[at];
        const size_t stride = columns[at].stride;
        return {bytes.begin() + static_cast<std::ptrdiff_t>(position * stride),
                bytes.begin() + static_cast<std::ptrdiff_t>((position + 1U) * stride)};
      }
    }
    return {};
  }

  /// The value an offset cell points at, out of the area.
  [[nodiscard]] std::vector<uint8_t> areaValue(uint32_t propertyId, uint32_t position) const
  {
    const std::vector<uint8_t> ref = cell(propertyId, position);
    if (ref.size() != 8U)
    {
      return {};
    }
    const uint32_t offset = readU32(ref.data());
    const uint32_t length = readU32(ref.data() + 4U);
    if (offset + length > area.size())
    {
      return {};
    }
    return {area.begin() + offset, area.begin() + offset + length};
  }

  /// The position whose count cell holds this value, or nothing.
  [[nodiscard]] std::optional<uint32_t> positionWithCount(uint32_t value) const
  {
    const uint32_t countId = propertyId("count");
    for (uint32_t position = 0U; position < count; ++position)
    {
      if (cell(countId, position) == littleEndian(value))
      {
        return position;
      }
    }
    return std::nullopt;
  }
};

/// One entry of a cycle's change list, with its mask decoded into the columns it names.
struct ChangeSnap
{
  uint32_t set = 0U;
  uint32_t position = 0U;
  std::vector<uint32_t> columns;
};

struct Snap
{
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  bool valid = false;
  uint64_t generation = 0U;
  uint64_t cycle = 0U;
  uint64_t mappedBytes = 0U;
  std::vector<SetSnap> sets;
  std::vector<sen_store_slot> added;
  std::vector<sen_store_slot> removed;
  std::vector<ChangeSnap> changed;
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  [[nodiscard]] size_t count() const
  {
    size_t total = 0U;
    for (const auto& set: sets)
    {
      total += set.count;
    }
    return total;
  }
};

[[nodiscard]] Snap snapOf(const sen_store_view* view)
{
  Snap snap;
  if (view == nullptr)
  {
    return snap;
  }
  snap.valid = true;
  snap.generation = view->generation;
  snap.cycle = view->cycle;
  snap.mappedBytes = view->mapped_bytes;
  for (uint32_t s = 0U; s < view->set_count; ++s)
  {
    const auto* set = reinterpret_cast<const sen_store_set*>(                                   // NOLINT
      reinterpret_cast<const uint8_t*>(view->sets) + static_cast<size_t>(s) * view->set_size);  // NOLINT
    SetSnap out;
    out.classId = set->class_id;
    out.count = set->count;
    out.capacity = set->capacity;
    for (uint32_t c = 0U; c < set->column_count; ++c)
    {
      const auto* col = reinterpret_cast<const sen_store_column*>(                                    // NOLINT
        reinterpret_cast<const uint8_t*>(set->columns) + static_cast<size_t>(c) * set->column_size);  // NOLINT
      out.columns.push_back(*col);
      out.cells.emplace_back(col->cells, col->cells + static_cast<size_t>(set->count) * col->stride);  // NOLINT
    }
    out.ids.assign(set->ids, set->ids + set->count);                             // NOLINT
    out.commitTimes.assign(set->commit_times, set->commit_times + set->count);   // NOLINT
    out.indices.assign(set->indices, set->indices + set->count);                 // NOLINT
    out.positions.assign(set->positions, set->positions + set->capacity);        // NOLINT
    out.generations.assign(set->generations, set->generations + set->capacity);  // NOLINT
    out.area.assign(set->area, set->area + set->area_bytes);                     // NOLINT
    snap.sets.push_back(std::move(out));
  }
  for (uint32_t c = 0U; c < view->changed_count; ++c)
  {
    const auto* entry = reinterpret_cast<const sen_store_change*>(                                    // NOLINT
      reinterpret_cast<const uint8_t*>(view->changed) + static_cast<size_t>(c) * view->change_size);  // NOLINT
    ChangeSnap out;
    out.set = entry->set;
    out.position = entry->position;
    const size_t columns = snap.sets.at(entry->set).columns.size();
    for (size_t bit = 0U; bit < columns; ++bit)
    {
      if ((view->masks[entry->masks_at + bit / 64U] & (1ULL << (bit % 64U))) != 0U)  // NOLINT
      {
        out.columns.push_back(static_cast<uint32_t>(bit));
      }
    }
    snap.changed.push_back(std::move(out));
  }
  for (uint32_t a = 0U; a < view->added_count; ++a)
  {
    snap.added.push_back(*reinterpret_cast<const sen_store_slot*>(                                 // NOLINT
      reinterpret_cast<const uint8_t*>(view->added) + static_cast<size_t>(a) * view->slot_size));  // NOLINT
  }
  for (uint32_t r = 0U; r < view->removed_count; ++r)
  {
    snap.removed.push_back(*reinterpret_cast<const sen_store_slot*>(                                 // NOLINT
      reinterpret_cast<const uint8_t*>(view->removed) + static_cast<size_t>(r) * view->slot_size));  // NOLINT
  }
  return snap;
}

//--------------------------------------------------------------------------------------------------------------
// The fixture: the shared kernel, with the store's snapshots and the Plain and Other objects the store tests publish
//--------------------------------------------------------------------------------------------------------------

class SenCStore: public KernelFixture
{
protected:
  [[nodiscard]] Snap snapNow()
  {
    Snap snap;
    std::ignore = onConsumer(
      [this, &snap](sen_component)
      {
        const sen_store_view* view = nullptr;
        if (sen_subscription_store(sub_, &view) == SEN_OK)
        {
          snap = snapOf(view);
        }
      });
    return snap;
  }

  /// Polls the view until the predicate holds or patience runs out; answers the last snapshot.
  [[nodiscard]] Snap waitFor(const std::function<bool(const Snap&)>& holds)
  {
    const auto deadline = std::chrono::steady_clock::now() + patience;
    Snap snap;
    while (std::chrono::steady_clock::now() < deadline)
    {
      snap = snapNow();
      if (snap.valid && holds(snap))
      {
        return snap;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return snap;
  }

  void publishPlain(const std::string& name, uint32_t count, const std::string& label)
  {
    ASSERT_TRUE(onPublisher(
      [this, name, count, label](sen::kernel::RunApi& api)
      {
        sen::VarMap args;
        args.emplace("count", sen::toVariant<uint32_t>(count));
        args.emplace("label", sen::toVariant<std::string>(label));
        auto object = std::make_shared<sen_c_model::PlainBase>(name, args);
        published_[name] = object;
        ids_[name] = object->getId().get();
        EXPECT_TRUE(publisher_.source(api)->add(object)) << "could not publish " << name;
      }));
  }

  void publishOther(const std::string& name)
  {
    ASSERT_TRUE(onPublisher(
      [this, name](sen::kernel::RunApi& api)
      {
        auto object = std::make_shared<sen_c_model::OtherBase>(name);
        published_[name] = object;
        ids_[name] = object->getId().get();
        EXPECT_TRUE(publisher_.source(api)->add(object)) << "could not publish " << name;
      }));
  }
};

//--------------------------------------------------------------------------------------------------------------
// The store fed by a kernel
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies an arriving object is written whole into the set's columns as its wire bytes: a number inline at its
/// width, an enum at its storage width, a string through an offset cell into the area; with its id, a commit
/// time, and a stable index whose position and generation agree.
TEST_F(SenCStore, AnArrivalIsWrittenWholeIntoTheColumnsAsWireBytes)
{
  start("store.arrival");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  publishPlain("one", 7U, "seven");
  publishPlain("two", 9U, "nine");
  const Snap snap = waitFor([](const Snap& s) { return s.count() == 2U; });
  ASSERT_TRUE(snap.valid);
  ASSERT_EQ(snap.sets.size(), 1U);
  const SetSnap& set = snap.sets[0];
  EXPECT_EQ(set.classId, idOf(*sen_c_model::PlainBase::meta()));
  ASSERT_EQ(set.count, 2U);
  ASSERT_EQ(set.columns.size(), 3U);

  const sen_store_column* count = set.column(propertyId("count"));
  const sen_store_column* label = set.column(propertyId("label"));
  const sen_store_column* colour = set.column(propertyId("colour"));
  ASSERT_NE(count, nullptr);
  ASSERT_NE(label, nullptr);
  ASSERT_NE(colour, nullptr);
  EXPECT_EQ(count->layout, static_cast<uint32_t>(SEN_CELL_INLINE));
  EXPECT_EQ(count->stride, 4U);
  EXPECT_EQ(colour->layout, static_cast<uint32_t>(SEN_CELL_INLINE));
  EXPECT_EQ(colour->stride, 1U);
  EXPECT_EQ(label->layout, static_cast<uint32_t>(SEN_CELL_OFFSET));
  EXPECT_EQ(label->stride, 8U);

  const auto one = set.positionWithCount(7U);
  const auto two = set.positionWithCount(9U);
  ASSERT_TRUE(one.has_value());
  ASSERT_TRUE(two.has_value());
  EXPECT_EQ(set.areaValue(propertyId("label"), *one), wireString("seven"));
  EXPECT_EQ(set.areaValue(propertyId("label"), *two), wireString("nine"));
  EXPECT_EQ(set.cell(propertyId("colour"), *one), std::vector<uint8_t> {0U});
  EXPECT_EQ(set.ids[*one], ids_.at("one"));
  EXPECT_EQ(set.ids[*two], ids_.at("two"));
  EXPECT_GT(set.commitTimes[*one], 0);
  for (uint32_t position = 0U; position < set.count; ++position)
  {
    EXPECT_EQ(set.positions[set.indices[position]], position);
    EXPECT_EQ(set.generations[set.indices[position]], 0U);
  }
}

/// @test
/// Verifies a value the owner commits after the object arrived reaches its cell at the store's next cycle, through
/// the proxy's changed-properties writer: the inline cell holds the new number, the offset cell points at the new
/// bytes, and the commit time has moved past the arrival's.
TEST_F(SenCStore, AValueCommittedAfterArrivalReachesItsCellAtTheNextCycle)
{
  start("store.patch");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  publishPlain("one", 7U, "seven");
  const Snap arrived = waitFor([](const Snap& s) { return s.count() == 1U; });
  ASSERT_TRUE(arrived.valid);
  const auto before = arrived.sets[0].positionWithCount(7U);
  ASSERT_TRUE(before.has_value());
  const int64_t arrivalCommit = arrived.sets[0].commitTimes[*before];

  ASSERT_TRUE(onPublisher(
    [this](sen::kernel::RunApi&)
    {
      auto plain = std::static_pointer_cast<sen_c_model::PlainBase>(published_.at("one"));
      plain->setNextCount(8U);
      plain->setNextLabel("a label longer than the first one");
    }));

  const Snap patched =
    waitFor([](const Snap& s) { return s.count() == 1U && s.sets[0].positionWithCount(8U).has_value(); });
  ASSERT_TRUE(patched.valid);
  const SetSnap& set = patched.sets[0];
  const auto after = set.positionWithCount(8U);
  ASSERT_TRUE(after.has_value());
  EXPECT_EQ(set.areaValue(propertyId("label"), *after), wireString("a label longer than the first one"));
  EXPECT_EQ(set.ids[*after], ids_.at("one"));
  EXPECT_GT(set.commitTimes[*after], arrivalCommit);
  EXPECT_EQ(patched.generation, arrived.generation);  // a patch moves nothing a binding was given
}

/// @test
/// Verifies a silent object costs the cycle nothing it can see: its cells are byte-identical across cycles while
/// its commit time follows the owner, which stamps every object at every commit.
TEST_F(SenCStore, ASilentObjectsCellsHoldWhileItsCommitTimeFollowsTheOwner)
{
  start("store.silent");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  publishPlain("one", 7U, "seven");
  const Snap first = waitFor([](const Snap& s) { return s.count() == 1U; });
  ASSERT_TRUE(first.valid);
  const auto one = first.sets[0].positionWithCount(7U);
  ASSERT_TRUE(one.has_value());
  const int64_t firstCommit = first.sets[0].commitTimes[*one];

  const Snap later =
    waitFor([&](const Snap& s)
            { return s.count() == 1U && s.cycle > first.cycle + 2U && s.sets[0].commitTimes[*one] > firstCommit; });
  ASSERT_TRUE(later.valid);
  // The wait's own condition, asserted: a snapshot the wait gave up on is valid and says nothing.
  ASSERT_GT(later.cycle, first.cycle + 2U);
  ASSERT_GT(later.sets[0].commitTimes[*one], firstCommit);
  const SetSnap& set = later.sets[0];
  EXPECT_EQ(set.cell(propertyId("count"), *one), first.sets[0].cell(propertyId("count"), *one));
  EXPECT_EQ(set.cell(propertyId("colour"), *one), first.sets[0].cell(propertyId("colour"), *one));
  EXPECT_EQ(set.areaValue(propertyId("label"), *one), wireString("seven"));
  EXPECT_EQ(later.generation, first.generation);
}

/// @test
/// Verifies the change list a binding patches from: a cycle over two present objects that nobody staged on
/// publishes an EMPTY change list, and a cycle after one of them is staged names that object alone and the one
/// column that moved. The quiet cycle catches a list that names every object.
TEST_F(SenCStore, AQuietCyclePublishesNoChangeAndAStagedObjectNamesItsColumnAlone)
{
  start("store.changed");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  publishPlain("one", 7U, "seven");
  publishPlain("two", 9U, "nine");
  const Snap both = waitFor([](const Snap& s) { return s.count() == 2U; });
  ASSERT_TRUE(both.valid);

  // Past the settling: an arrival is written whole and its proxy's first drain patches it once more, so the
  // quiet this test checks is the one after that.
  const Snap quiet =
    waitFor([&](const Snap& s) { return s.count() == 2U && s.cycle > both.cycle + 3U && s.changed.empty(); });
  ASSERT_TRUE(quiet.valid);
  ASSERT_GT(quiet.cycle, both.cycle + 3U);
  ASSERT_TRUE(quiet.changed.empty()) << "two silent objects cost the cycle " << quiet.changed.size() << " entries";

  // The change lives in one cycle, which a poller on this thread can miss under load, so every cycle that carries
  // one is kept on the consumer's runner.
  std::mutex cyclesMutex;
  std::vector<Snap> changedCycles;
  const Watch watch = watchEachCycle(
    [this, &cyclesMutex, &changedCycles](sen_component)
    {
      const sen_store_view* view = nullptr;
      if (sen_subscription_store(sub_, &view) == SEN_OK && view->changed_count != 0U)
      {
        const std::scoped_lock lock(cyclesMutex);
        changedCycles.push_back(snapOf(view));
      }
    });

  ASSERT_TRUE(onPublisher(
    [this](sen::kernel::RunApi&)
    {
      auto plain = std::static_pointer_cast<sen_c_model::PlainBase>(published_.at("one"));
      plain->setNextCount(8U);
    }));

  Snap moved;
  const auto deadline = std::chrono::steady_clock::now() + patience;
  while (!moved.valid && std::chrono::steady_clock::now() < deadline)
  {
    {
      const std::scoped_lock lock(cyclesMutex);
      if (!changedCycles.empty())
      {
        moved = changedCycles.front();
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  ASSERT_TRUE(moved.valid) << "no cycle carried the staged change";
  ASSERT_EQ(moved.changed.size(), 1U);
  const SetSnap& set = moved.sets.at(moved.changed[0].set);
  EXPECT_EQ(set.ids.at(moved.changed[0].position), ids_.at("one"));
  ASSERT_EQ(moved.changed[0].columns.size(), 1U);
  EXPECT_EQ(set.columns.at(moved.changed[0].columns[0]).property_id, propertyId("count"));
}

/// @test
/// Verifies a subscription that names no class lays out one set per class it meets, each with the class's own
/// columns.
TEST_F(SenCStore, ASubscriptionNamingNoClassLaysOutOneSetPerClass)
{
  start("store.classless");
  subscribe("SELECT * FROM local.test", nullptr);
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  publishPlain("one", 7U, "seven");
  publishOther("other");
  const Snap snap = waitFor([](const Snap& s) { return s.sets.size() == 2U && s.count() == 2U; });
  ASSERT_TRUE(snap.valid);
  ASSERT_EQ(snap.sets.size(), 2U);

  const SetSnap* plain = nullptr;
  const SetSnap* other = nullptr;
  for (const auto& set: snap.sets)
  {
    if (set.classId == idOf(*sen_c_model::PlainBase::meta()))
    {
      plain = &set;
    }
    if (set.classId == idOf(*sen_c_model::OtherBase::meta()))
    {
      other = &set;
    }
  }
  ASSERT_NE(plain, nullptr);
  ASSERT_NE(other, nullptr);
  EXPECT_EQ(plain->columns.size(), 3U);
  EXPECT_EQ(plain->count, 1U);
  ASSERT_EQ(other->columns.size(), 1U);
  EXPECT_EQ(other->columns[0].property_id, propertyId("label"));
  EXPECT_EQ(other->columns[0].layout, static_cast<uint32_t>(SEN_CELL_OFFSET));
  EXPECT_EQ(other->count, 1U);
}

/// @test
/// Verifies one query's WHERE resolves against each class it meets: an Other, which has no count and so matches
/// nothing, is met first, and the Plains that come after it are still filtered on their own count.
TEST_F(SenCStore, AWhereResolvesAgainstEachClassItMeets)
{
  start("store.perclass");
  subscribe("SELECT * FROM local.test WHERE count = 7", nullptr);
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  publishOther("other");
  const Snap first = waitFor([](const Snap& s) { return s.valid; });
  ASSERT_TRUE(first.valid);
  const uint64_t otherMet = first.cycle;
  // waitFor answers its last snapshot when the wait runs out, so each wait's own condition is asserted.
  const Snap filtered = waitFor([otherMet](const Snap& s) { return s.cycle >= otherMet + 3U; });
  ASSERT_GE(filtered.cycle, otherMet + 3U) << "the Other is filtered before any Plain exists";
  EXPECT_EQ(filtered.count(), 0U);

  publishPlain("seven", 7U, "kept");
  publishPlain("eight", 8U, "left out");
  const Snap arrived = waitFor([](const Snap& s) { return s.count() == 1U; });
  ASSERT_EQ(arrived.count(), 1U) << "the Plain whose count is 7 never arrived";
  const uint64_t plainsMet = arrived.cycle;
  const Snap snap = waitFor([plainsMet](const Snap& s) { return s.cycle >= plainsMet + 3U; });
  ASSERT_GE(snap.cycle, plainsMet + 3U);
  ASSERT_EQ(snap.sets.size(), 1U);
  const SetSnap& set = snap.sets[0];
  EXPECT_EQ(set.classId, idOf(*sen_c_model::PlainBase::meta()));
  ASSERT_EQ(set.count, 1U);
  const auto seven = set.positionWithCount(7U);
  ASSERT_TRUE(seven.has_value());
  EXPECT_EQ(set.ids[*seven], ids_.at("seven"));
}

/// @test
/// Verifies a population crossing the set's capacity raises the generation once, moves the column bases, keeps
/// every value readable through the new bases, and holds the old buffers for exactly one cycle.
TEST_F(SenCStore, GrowthRaisesTheGenerationAndRetiresTheOldRegionAtTheNextCycle)
{
  start("store.growth");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  struct Frame
  {
    uint64_t cycle;
    uint64_t generation;
    uint64_t mappedBytes;
    uint32_t count;
  };
  std::mutex framesMutex;
  std::vector<Frame> frames;
  const Watch watch = watchEachCycle(
    [this, &framesMutex, &frames](sen_component)
    {
      const sen_store_view* view = nullptr;
      if (sen_subscription_store(sub_, &view) == SEN_OK)
      {
        const std::scoped_lock lock(framesMutex);
        frames.push_back(
          {view->cycle, view->generation, view->mapped_bytes, static_cast<uint32_t>(view->sets[0].count)});
      }
    });

  for (uint32_t n = 0U; n < 16U; ++n)
  {
    publishPlain("p" + std::to_string(n), n, "x");
  }
  const Snap sixteen = waitFor([](const Snap& s) { return s.count() == 16U; });
  ASSERT_TRUE(sixteen.valid);
  ASSERT_EQ(sixteen.sets[0].capacity, 16U);
  const uint64_t generationAtSixteen = sixteen.generation;
  const uint8_t* baseAtSixteen = sixteen.sets[0].column(propertyId("count"))->cells;

  publishPlain("p16", 16U, "x");
  const Snap seventeen = waitFor([](const Snap& s) { return s.count() == 17U; });
  ASSERT_TRUE(seventeen.valid);
  EXPECT_EQ(seventeen.sets[0].capacity, 32U);
  EXPECT_EQ(seventeen.generation, generationAtSixteen + 1U);
  EXPECT_NE(seventeen.sets[0].column(propertyId("count"))->cells, baseAtSixteen);
  for (uint32_t n = 0U; n < 17U; ++n)
  {
    EXPECT_TRUE(seventeen.sets[0].positionWithCount(n).has_value()) << "value " << n << " is not in the grown columns";
  }

  // The old buffers were held for exactly one cycle: the byte count rises in the growth cycle and falls back in
  // the next, with the generation unchanged. The wait is for the frame after the growth's.
  const auto growthAt = [&frames]
  {
    for (size_t at = 1U; at < frames.size(); ++at)
    {
      if (frames[at].generation != frames[at - 1U].generation && frames[at].count == 17U)
      {
        return at;
      }
    }
    return frames.size();
  };
  const bool followed = eventually(
    [&]
    {
      const std::scoped_lock lock(framesMutex);
      return growthAt() + 1U < frames.size();
    });
  unwatch();
  const std::scoped_lock lock(framesMutex);
  ASSERT_TRUE(followed) << "no growth cycle was seen in " << frames.size() << " frames, or none after it";
  const size_t growth = growthAt();
  EXPECT_GT(frames[growth].mappedBytes, frames[growth + 1U].mappedBytes);
  EXPECT_EQ(frames[growth + 1U].generation, frames[growth].generation);
}

/// @test
/// Verifies a departure frees the slot with its generation raised and reports it in the cycle's removed list,
/// the arrays stay packed, the next arrival reuses the slot under the new generation, and a handle of the old
/// generation is refused while the new one resolves.
TEST_F(SenCStore, ADepartedSlotIsFreedWithItsGenerationRaisedAndAReusedSlotRefusesTheOldHandle)
{
  start("store.reuse");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  std::mutex seenMutex;
  std::vector<sen_store_slot> departures;
  const Watch watch = watchEachCycle(
    [this, &seenMutex, &departures](sen_component)
    {
      const sen_store_view* view = nullptr;
      if (sen_subscription_store(sub_, &view) == SEN_OK)
      {
        const std::scoped_lock lock(seenMutex);
        for (uint32_t r = 0U; r < view->removed_count; ++r)
        {
          departures.push_back(view->removed[r]);  // NOLINT
        }
      }
    });

  publishPlain("a", 1U, "a");
  publishPlain("b", 2U, "b");
  const Snap two = waitFor([](const Snap& s) { return s.count() == 2U; });
  ASSERT_TRUE(two.valid);
  const auto positionA = two.sets[0].positionWithCount(1U);
  ASSERT_TRUE(positionA.has_value());
  const uint32_t indexA = two.sets[0].indices[*positionA];
  const uint32_t generationA = two.sets[0].generations[indexA];

  unpublish("a");
  const Snap one = waitFor([](const Snap& s) { return s.count() == 1U; });
  ASSERT_TRUE(one.valid);
  EXPECT_EQ(one.sets[0].positions[indexA], SEN_STORE_NO_POSITION);
  EXPECT_EQ(one.sets[0].generations[indexA], generationA + 1U);
  EXPECT_EQ(one.sets[0].positionWithCount(2U), std::optional<uint32_t>(0U));  // b moved into the hole
  {
    const std::scoped_lock lock(seenMutex);
    ASSERT_EQ(departures.size(), 1U);
    EXPECT_EQ(departures[0].id, ids_.at("a"));
    EXPECT_EQ(departures[0].index, indexA);
    EXPECT_EQ(departures[0].generation, generationA);
  }

  publishPlain("c", 3U, "c");
  const Snap again = waitFor([](const Snap& s) { return s.count() == 2U; });
  ASSERT_TRUE(again.valid);
  const auto positionC = again.sets[0].positionWithCount(3U);
  ASSERT_TRUE(positionC.has_value());
  EXPECT_EQ(again.sets[0].indices[*positionC], indexA);
  EXPECT_EQ(again.sets[0].generations[indexA], generationA + 1U);

  sen_status oldHandle = SEN_OK;
  sen_status newHandle = SEN_E_INTERNAL;
  std::string nameThroughNewHandle;
  ASSERT_TRUE(onConsumer(
    [this, indexA, generationA, &oldHandle, &newHandle, &nameThroughNewHandle](sen_component)
    {
      sen_object object = nullptr;
      oldHandle = sen_subscription_object_at(sub_, 0U, indexA, generationA, &object);
      newHandle = sen_subscription_object_at(sub_, 0U, indexA, generationA + 1U, &object);
      if (newHandle == SEN_OK)
      {
        nameThroughNewHandle = sen::c::impl::toObjectRecord(object)->object().getName();
      }
    }));
  EXPECT_EQ(oldHandle, SEN_E_NOT_FOUND);
  EXPECT_EQ(newHandle, SEN_OK);
  EXPECT_EQ(nameThroughNewHandle, "c");
}

/// @test
/// Verifies a borrowed handle keeps answering until its object leaves, and answers detached in the cycle the
/// departure is applied; no freed record is reached.
TEST_F(SenCStore, ABorrowedHandleAnswersDetachedOnceItsObjectLeft)
{
  start("store.borrow");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  publishPlain("a", 5U, "a");
  ASSERT_TRUE(waitFor([](const Snap& s) { return s.count() == 1U; }).valid);

  sen_object handle = nullptr;
  sen_status borrowed = SEN_E_INTERNAL;
  sen_status readWhilePresent = SEN_E_INTERNAL;
  std::vector<uint8_t> block(roomEnough);
  ASSERT_TRUE(onConsumer(
    [this, &handle, &borrowed, &readWhilePresent, &block](sen_component)
    {
      borrowed = sen_subscription_object_borrow_by_name(sub_, "a", &handle);
      size_t needed = 0U;
      readWhilePresent = sen_object_get(handle, propertyId("count"), block.data(), block.size(), &needed);
      block.resize(readWhilePresent == SEN_OK ? needed : 0U);
    }));
  ASSERT_EQ(borrowed, SEN_OK);
  ASSERT_EQ(readWhilePresent, SEN_OK);
  std::vector<uint8_t> expected = littleEndian(propertyId("count"));
  const std::vector<uint8_t> size = littleEndian(4U);
  const std::vector<uint8_t> value = littleEndian(5U);
  expected.insert(expected.end(), size.begin(), size.end());
  expected.insert(expected.end(), value.begin(), value.end());
  EXPECT_EQ(block, expected);

  std::atomic<sen_status> readAtDeparture {SEN_OK};
  std::atomic<bool> departureSeen {false};
  const Watch watch = watchEachCycle(
    [this, handle, &readAtDeparture, &departureSeen](sen_component)
    {
      const sen_store_view* view = nullptr;
      if (sen_subscription_store(sub_, &view) == SEN_OK && view->removed_count > 0U && !departureSeen.load())
      {
        uint8_t room[64] = {};
        size_t needed = 0U;
        readAtDeparture.store(sen_object_get(handle, propertyId("count"), room, sizeof(room), &needed));
        departureSeen.store(true);
      }
    });
  unpublish("a");
  const auto deadline = std::chrono::steady_clock::now() + patience;
  while (!departureSeen.load() && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  unwatch();
  ASSERT_TRUE(departureSeen.load());
  EXPECT_EQ(readAtDeparture.load(), SEN_E_DETACHED);
}

/// @test
/// Verifies a subscription made onto a list that already holds an object sees it through the added list at its
/// first cycle with a count, its cells written: Sen seeds existing matches inline at the attach, so they land in
/// the callbacks before anything reads.
TEST_F(SenCStore, ASubscriptionOntoAPopulatedListSeesTheObjectThroughTheAddedList)
{
  start("store.populated");
  publishPlain("a", 7U, "seeded");
  std::ignore = onPublisher([](sen::kernel::RunApi&) {});  // the publisher's next cycle: the add is committed

  std::mutex mutex;
  Snap first;
  std::atomic<bool> captured {false};
  const Watch watch = watchEachCycle(
    [this, &mutex, &first, &captured](sen_component)
    {
      const sen_store_view* view = nullptr;
      if (sub_ != nullptr && !captured.load() && sen_subscription_store(sub_, &view) == SEN_OK)
      {
        Snap snap = snapOf(view);
        if (snap.count() > 0U)
        {
          const std::scoped_lock lock(mutex);
          first = std::move(snap);
          captured.store(true);
        }
      }
    });
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;
  const auto deadline = std::chrono::steady_clock::now() + patience;
  while (!captured.load() && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  unwatch();
  ASSERT_TRUE(captured.load()) << "the seeded object never arrived";

  const std::scoped_lock lock(mutex);
  ASSERT_EQ(first.added.size(), 1U) << "the first cycle with a count carries the arrival";
  EXPECT_EQ(first.added[0].id, ids_.at("a"));
  ASSERT_EQ(first.sets.size(), 1U);
  EXPECT_EQ(first.sets[0].count, 1U);
  EXPECT_EQ(first.sets[0].cell(propertyId("count"), 0U), littleEndian(7U));
  EXPECT_EQ(first.sets[0].areaValue(propertyId("label"), 0U), wireString("seeded"));
}

/// @test
/// Verifies a borrow by an id no present object has, and by a name none has, answers NOT_FOUND and hands out no
/// handle, while the same entries answer the object that is present.
TEST_F(SenCStore, ABorrowOfAnAbsentIdOrNameIsNotFound)
{
  start("store.absent");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;
  publishPlain("a", 1U, "a");
  ASSERT_TRUE(waitFor([](const Snap& s) { return s.count() == 1U; }).valid);

  sen_status byAbsentId = SEN_OK;
  sen_status byAbsentName = SEN_OK;
  sen_status byPresentName = SEN_E_INTERNAL;
  bool absentIdHandedOut = true;
  bool absentNameHandedOut = true;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      auto handle = reinterpret_cast<sen_object>(&byAbsentId);  // NOLINT: a sentinel the refusal must overwrite
      byAbsentId = sen_subscription_object_borrow(sub_, ids_.at("a") + 1U, &handle);
      absentIdHandedOut = handle != nullptr;
      handle = reinterpret_cast<sen_object>(&byAbsentId);  // NOLINT
      byAbsentName = sen_subscription_object_borrow_by_name(sub_, "nobody", &handle);
      absentNameHandedOut = handle != nullptr;
      byPresentName = sen_subscription_object_borrow_by_name(sub_, "a", &handle);
    }));
  EXPECT_EQ(byAbsentId, SEN_E_NOT_FOUND);
  EXPECT_FALSE(absentIdHandedOut);
  EXPECT_EQ(byAbsentName, SEN_E_NOT_FOUND);
  EXPECT_FALSE(absentNameHandedOut);
  EXPECT_EQ(byPresentName, SEN_OK) << "the refusal is about the name, not the entry";
}

/// @test
/// Verifies the query is checked before anything attaches: a class named must be the class selected, a query
/// naming no bus is refused, a WHERE naming a missing member is refused with the member named, an unknown class
/// is not found, and a query Sen cannot compile carries Sen's message.
TEST_F(SenCStore, AQueryIsCheckedBeforeAnythingAttaches)
{
  start("store.queries");
  subscribe("SELECT * FROM local.test", "sen_c_model.Plain");
  EXPECT_EQ(subscribeStatus_, SEN_E_INVALID_ARGUMENT) << subscribeMessage_;
  EXPECT_NE(subscribeMessage_.find("select that class"), std::string::npos) << subscribeMessage_;

  subscribe("SELECT sen_c_model.Plain FROM *", "sen_c_model.Plain");
  EXPECT_EQ(subscribeStatus_, SEN_E_INVALID_ARGUMENT) << subscribeMessage_;

  subscribe("SELECT sen_c_model.Plain FROM local.test WHERE nosuch = 1", "sen_c_model.Plain");
  EXPECT_EQ(subscribeStatus_, SEN_E_NOT_FOUND) << subscribeMessage_;
  EXPECT_NE(subscribeMessage_.find("nosuch"), std::string::npos) << subscribeMessage_;

  subscribe("SELECT sen_c_model.Nobody FROM local.test", "sen_c_model.Nobody");
  EXPECT_EQ(subscribeStatus_, SEN_E_NOT_FOUND) << subscribeMessage_;

  subscribe("SELECT FROM", nullptr);
  EXPECT_EQ(subscribeStatus_, SEN_E_INTERNAL) << subscribeMessage_;
  EXPECT_NE(subscribeMessage_, "");

  subscribe(plainQuery, "sen_c_model.Plain");
  EXPECT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;
}

/// @test
/// Verifies a subscription opened with no source is opened on the bus its query names: the consumer takes no
/// source of its own and still sees the object published there, while FROM * with no source is still refused.
TEST_F(SenCStore, WithNoSourceTheSubscriptionOpensOnTheBusItsQueryNames)
{
  start("store.nosource");
  sen_status refused = SEN_OK;
  std::string refusedMessage;
  sen_status opened = SEN_E_INTERNAL;
  std::string message;
  ASSERT_TRUE(onConsumer(
    [this, &refused, &refusedMessage, &opened, &message](sen_component component)
    {
      sen_subscription none = nullptr;
      refused = sen_host_subscription_take_new(
        hostOf(component), nullptr, "SELECT sen_c_model.Plain FROM *", "sen_c_model.Plain", nullptr, 0U, &none);
      refusedMessage = sen_last_error();
      opened =
        sen_host_subscription_take_new(hostOf(component), nullptr, plainQuery, "sen_c_model.Plain", nullptr, 0U, &sub_);
      message = sen_last_error();
    }));
  // The message, not the status alone: a null source refused outright answers the same status.
  EXPECT_EQ(refused, SEN_E_INVALID_ARGUMENT);
  EXPECT_NE(refusedMessage.find("FROM *"), std::string::npos) << refusedMessage;
  ASSERT_EQ(opened, SEN_OK) << message;

  publishPlain("a", 7U, "unsourced");
  const Snap snap = waitFor([](const Snap& seen) { return seen.count() > 0U; });
  ASSERT_EQ(snap.count(), 1U) << "the published object never arrived";
  ASSERT_EQ(snap.sets.size(), 1U);
  EXPECT_EQ(snap.sets[0].count, 1U);
  EXPECT_EQ(snap.sets[0].cell(propertyId("count"), 0U), littleEndian(7U));
}

/// @test
/// Verifies every subscription and source entry belongs to the component's runner: from the test's thread each
/// answers the wrong thread, before it does anything.
TEST_F(SenCStore, TheSubscriptionAndSourceEntriesTakeTheRunnerOnly)
{
  start("store.runner");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  size_t count = 0U;
  const sen_store_view* view = nullptr;
  sen_object object = nullptr;
  sen_source source = nullptr;
  sen_subscription sub = nullptr;
  EXPECT_EQ(sen_subscription_count(sub_, &count), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_subscription_store(sub_, &view), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_subscription_object_borrow(sub_, 1U, &object), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_subscription_object_borrow_by_name(sub_, "a", &object), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_subscription_object_at(sub_, 0U, 0U, 0U, &object), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_subscription_release(sub_), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_source_take(hostOf(consumer_.handle), bus, &source), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_source_release(source_), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_subscription_take_new(hostOf(consumer_.handle), source_, plainQuery, nullptr, nullptr, 0U, &sub),
            SEN_E_WRONG_THREAD);

  // And the subscription still works on its runner after every refusal above.
  ASSERT_TRUE(onConsumer([this, &count](sen_component) { std::ignore = sen_subscription_count(sub_, &count); }));
}

/// @test
/// Verifies a release on the runner frees the store, that a released subscription answers detached, and that
/// the component's release at the stop frees what was left, so nothing is held after the join.
TEST_F(SenCStore, ReleaseFreesTheStoreAndTheStopFreesTheRest)
{
  start("store.release");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;
  sen_subscription first = sub_;
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;
  sen_subscription second = sub_;

  publishPlain("a", 1U, "a");
  ASSERT_TRUE(waitFor([](const Snap& s) { return s.count() == 1U; }).valid);

  sen_status released = SEN_E_INTERNAL;
  sen_status countAfter = SEN_OK;
  uint64_t heldBefore = 0U;
  uint64_t heldAfter = 0U;
  uint64_t secondHolds = 0U;
  ASSERT_TRUE(onConsumer(
    [&](sen_component component)
    {
      auto* record = sen::c::impl::toComponentRecord(component);
      heldBefore = record->mappedBytes();
      released = sen_subscription_release(first);
      size_t count = 0U;
      countAfter = sen_subscription_count(first, &count);
      heldAfter = record->mappedBytes();
      const sen_store_view* view = nullptr;
      if (sen_subscription_store(second, &view) == SEN_OK)
      {
        secondHolds = view->mapped_bytes;
      }
    }));
  EXPECT_EQ(released, SEN_OK);
  EXPECT_EQ(countAfter, SEN_E_DETACHED);
  EXPECT_GT(heldBefore, heldAfter);
  EXPECT_EQ(heldAfter, secondHolds);
  EXPECT_GT(secondHolds, 0U);

  stopKernel();
  size_t count = 0U;
  EXPECT_EQ(sen_subscription_count(second, &count), SEN_E_DETACHED);
  EXPECT_EQ(sen_subscription_release(second), SEN_E_DETACHED);
  EXPECT_EQ(sen::c::impl::toComponentRecord(consumer_.handle)->mappedBytes(), 0U);
}

/// @test
/// Verifies a released subscription keeps none of the buffers its cycles grew: its record lives on as a released
/// handle until its component goes, holding no room for the objects it saw.
TEST_F(SenCStore, AReleasedSubscriptionKeepsNoneOfItsBuffers)
{
  start("store.release.buffers");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;
  publishPlain("a", 1U, "a");
  publishPlain("b", 2U, "b");
  ASSERT_TRUE(waitFor([](const Snap& s) { return s.count() == 2U; }).valid);

  size_t heldBefore = 0U;
  size_t heldAfter = 1U;
  sen_status released = SEN_E_INTERNAL;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      const auto& record = *sen::c::impl::toSubscriptionRecord(sub_);
      heldBefore = sen::c::impl::SubscriptionRecordTestAccess::heldBufferBytes(record);
      released = sen_subscription_release(sub_);
      heldAfter = sen::c::impl::SubscriptionRecordTestAccess::heldBufferBytes(record);
    }));
  EXPECT_GT(heldBefore, 0U) << "the arrivals grew the buffers this test reads";
  EXPECT_EQ(released, SEN_OK);
  EXPECT_EQ(heldAfter, 0U);
}

/// @test
/// Verifies a selection that names a property twice lays out one column for it, which the arrival writes, and no
/// second column of that id that no write would reach.
TEST_F(SenCStore, APropertySelectedTwiceGetsOneColumn)
{
  start("store.selection.repeated");
  subscribe(plainQuery, "sen_c_model.Plain", {propertyId("count"), propertyId("count"), propertyId("label")});
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;

  publishPlain("one", 7U, "seven");
  const Snap snap = waitFor([](const Snap& s) { return s.count() == 1U; });
  ASSERT_TRUE(snap.valid);
  ASSERT_EQ(snap.sets.size(), 1U);
  const SetSnap& set = snap.sets[0];
  ASSERT_EQ(set.columns.size(), 2U);
  EXPECT_EQ(set.columns[0].property_id, propertyId("count"));
  EXPECT_EQ(set.columns[1].property_id, propertyId("label"));
  EXPECT_EQ(set.cell(propertyId("count"), 0U), littleEndian(7U));
  EXPECT_EQ(set.areaValue(propertyId("label"), 0U), wireString("seven"));
}

/// @test
/// Verifies one subscription whose release fails does not stop the release: when the run ends the next one is
/// released and every byte the stores held has gone. Read in run_ended, since the release runs again at the unload.
TEST_F(SenCStore, OneSubscriptionsFailingReleaseDoesNotStopTheOthers)
{
  start("store.release.failing");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;
  sen_subscription first = sub_;
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;
  sen_subscription second = sub_;
  publishPlain("a", 1U, "a");
  ASSERT_TRUE(waitFor([](const Snap& s) { return s.count() == 1U; }).valid);
  ASSERT_TRUE(onConsumer(
    [first](sen_component)
    { sen::c::impl::SubscriptionRecordTestAccess::failAfterRelease(*sen::c::impl::toSubscriptionRecord(first)); }));

  bool secondReleased = false;
  uint64_t heldAtRunEnd = 1U;
  {
    const std::scoped_lock lock(consumer_.mutex);
    consumer_.atRunEnd = [second, &secondReleased, &heldAtRunEnd](sen_component component)
    {
      secondReleased = sen::c::impl::toSubscriptionRecord(second)->isReleased();
      heldAtRunEnd = sen::c::impl::toComponentRecord(component)->mappedBytes();
    };
  }
  stopKernel();
  EXPECT_TRUE(secondReleased) << "the release stopped at the failure";
  EXPECT_EQ(heldAtRunEnd, 0U);
}

/// @test
/// Verifies the owner entry answers NOT_FOUND for an object published in this process, for which Sen gives a
/// null pointer. A remote owner needs two processes, which this suite does not have.
TEST_F(SenCStore, TheOwnerOfASameProcessObjectIsNotFound)
{
  start("store.owner");
  subscribe(plainQuery, "sen_c_model.Plain");
  ASSERT_EQ(subscribeStatus_, SEN_OK) << subscribeMessage_;
  publishPlain("a", 1U, "owned here");
  const Snap arrived = waitFor([](const Snap& snap) { return snap.count() == 1U; });
  ASSERT_TRUE(arrived.valid) << "the object must be in the set before it can be asked about";

  sen_status status = SEN_OK;
  size_t needed = 7U;
  uint8_t room[512];
  std::memset(room, 0xab, sizeof(room));
  std::string message;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      sen_object object = nullptr;
      if (sen_subscription_object_borrow_by_name(sub_, "a", &object) != SEN_OK)
      {
        return;
      }
      status = sen_object_owner_info(object, room, sizeof(room), &needed);
      // Read here and not after: the message is this thread's, and this is the runner.
      message = sen_last_error();
    }));

  EXPECT_EQ(status, SEN_E_NOT_FOUND) << "the publisher is this process, which Sen reports as no owner info";
  EXPECT_EQ(needed, 0U) << "nothing is needed because nothing is written";
  EXPECT_EQ(room[0], 0xab) << "the buffer is untouched on the path that answers nothing";
  EXPECT_NE(message.find("owned in this process"), std::string::npos) << message;
}

/// @test
/// Verifies a source take refuses an address that is not a session and a bus with a message naming it, takes a real
/// one, refuses a second release of the same source, and refuses a subscription on the released source with STATE.
TEST_F(SenCStore, ASourceTakeRefusesAMalformedAddress)
{
  start("store.sources");
  sen_status malformed = SEN_OK;
  std::string message;
  sen_status taken = SEN_E_INTERNAL;
  sen_status released = SEN_E_INTERNAL;
  sen_status releasedAgain = SEN_OK;
  sen_status onReleased = SEN_OK;
  bool onReleasedHandedOut = true;
  ASSERT_TRUE(onConsumer(
    [&](sen_component component)
    {
      sen_source source = nullptr;
      malformed = sen_host_source_take(hostOf(component), "nodot", &source);
      message = sen_last_error();
      taken = sen_host_source_take(hostOf(component), bus, &source);
      released = sen_source_release(source);
      releasedAgain = sen_source_release(source);
      auto sub = reinterpret_cast<sen_subscription>(&source);  // NOLINT: a sentinel the refusal must overwrite
      onReleased = sen_host_subscription_take_new(hostOf(component), source, plainQuery, nullptr, nullptr, 0U, &sub);
      onReleasedHandedOut = sub != nullptr;
    }));
  EXPECT_EQ(malformed, SEN_E_INVALID_ARGUMENT);
  EXPECT_NE(message.find("invalid bus address 'nodot'"), std::string::npos) << message;
  EXPECT_EQ(taken, SEN_OK);
  EXPECT_EQ(released, SEN_OK);
  EXPECT_EQ(releasedAgain, SEN_E_STATE);
  EXPECT_EQ(onReleased, SEN_E_STATE) << "a subscribe on a released source";
  EXPECT_FALSE(onReleasedHandedOut);
}

}  // namespace
