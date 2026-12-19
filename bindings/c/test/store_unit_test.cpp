// === store_unit_test.cpp =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The store on its own, as the subscriptions feed it: its layout, its growth and its compaction, with no kernel.

#include "sen/c/sen.h"

// test support
#include "test_support.h"

// implementation
#include "store.h"

// generated
#include "stl/sen_c_model.stl.h"

// sen
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/sequence_type.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

//--------------------------------------------------------------------------------------------------------------
// The store on its own: the rules without a kernel
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies arrivals pack from position zero, a departure moves the last position into the hole and raises the
/// freed slot's generation, a handle of the old generation no longer resolves, and the next arrival reuses the
/// slot under the raised generation.
TEST(SenCStoreUnit, ArrivalsPackDeparturesRaiseTheGenerationAndSlotsAreReused)
{
  sen::c::impl::Store store;
  const uint32_t set = store.addSet(1U, {{10U, SEN_CELL_INLINE, 4U}});

  const auto a = store.arrive(set, 100U, 1);
  const auto b = store.arrive(set, 200U, 2);
  const auto c = store.arrive(set, 300U, 3);
  EXPECT_EQ(a.index, 0U);
  EXPECT_EQ(b.index, 1U);
  EXPECT_EQ(c.index, 2U);
  EXPECT_EQ(c.position, 2U);
  EXPECT_TRUE(store.write(set, c.position, 10U, littleEndian(33U).data(), 4U));
  EXPECT_FALSE(store.write(set, c.position, 99U, littleEndian(1U).data(), 4U));  // no column for that id

  EXPECT_EQ(store.depart(set, a.index), 0U);
  store.endCycle({}, {});
  const sen_store_view* view = store.view();
  EXPECT_EQ(view->sets[0].count, 2U);
  EXPECT_EQ(view->sets[0].positions[a.index], SEN_STORE_NO_POSITION);
  EXPECT_EQ(view->sets[0].generations[a.index], 1U);
  EXPECT_EQ(view->sets[0].ids[0], 300U);  // the last position filled the hole
  EXPECT_EQ(view->sets[0].indices[0], c.index);
  EXPECT_EQ(view->sets[0].positions[c.index], 0U);
  EXPECT_EQ(std::vector<uint8_t>(view->sets[0].columns[0].cells, view->sets[0].columns[0].cells + 4),
            littleEndian(33U));
  EXPECT_FALSE(store.positionOf(set, a.index, 0U).has_value());

  const auto d = store.arrive(set, 400U, 4);
  EXPECT_EQ(d.index, a.index);
  EXPECT_EQ(d.generation, 1U);
  EXPECT_EQ(store.positionOf(set, d.index, 1U), d.position);
  EXPECT_FALSE(store.positionOf(set, d.index, 0U).has_value());
}

/// @test
/// Verifies growth doubles the capacity, moves the columns, raises the generation once, keeps every value, and
/// holds the old buffers until the next cycle, where the byte count falls back.
TEST(SenCStoreUnit, GrowthMovesTheColumnsRaisesTheGenerationOnceAndRetiresOneCycleLater)
{
  sen::c::impl::Store store;
  const uint32_t set = store.addSet(1U, {{10U, SEN_CELL_INLINE, 4U}});
  for (uint32_t n = 0U; n < 16U; ++n)
  {
    const auto slot = store.arrive(set, 1000U + n, 1);
    EXPECT_TRUE(store.write(set, slot.position, 10U, littleEndian(n).data(), 4U));
  }
  store.endCycle({}, {});
  const uint64_t before = store.view()->generation;
  const uint8_t* oldBase = store.view()->sets[0].columns[0].cells;
  const uint64_t settled = store.view()->mapped_bytes;
  EXPECT_EQ(store.view()->sets[0].capacity, 16U);

  const auto seventeenth = store.arrive(set, 1016U, 1);
  EXPECT_TRUE(store.write(set, seventeenth.position, 10U, littleEndian(16U).data(), 4U));
  store.endCycle({}, {});
  EXPECT_EQ(store.view()->sets[0].capacity, 32U);
  EXPECT_EQ(store.view()->generation, before + 1U);
  EXPECT_NE(store.view()->sets[0].columns[0].cells, oldBase);
  const uint64_t grown = store.view()->mapped_bytes;
  EXPECT_GT(grown, settled);
  for (uint32_t position = 0U; position < 17U; ++position)
  {
    const uint8_t* cell = store.view()->sets[0].columns[0].cells + static_cast<size_t>(position) * 4U;  // NOLINT
    EXPECT_EQ(readU32(cell), position) << "position " << position;
  }

  store.beginCycle();
  store.endCycle({}, {});
  EXPECT_LT(store.view()->mapped_bytes, grown);
  EXPECT_EQ(store.view()->generation, before + 1U);  // nothing moved this cycle
}

/// @test
/// Verifies an offset cell points at its value in the area and a departed object's bytes are dead; that dead bytes
/// fewer than the live ones stay in place, every offset unchanged; and that once they outweigh the live ones the
/// cycle's end compacts, moving the live values down without moving the area itself.
TEST(SenCStoreUnit, OffsetCellsLandInTheAreaAndCompactionWaitsUntilTheDeadBytesOutweighTheLive)
{
  sen::c::impl::Store store;
  const uint32_t set = store.addSet(1U, {{20U, SEN_CELL_OFFSET, 8U}});
  const std::vector<std::string> texts = {"first", "second", "third"};
  std::vector<sen::c::impl::StoreSlot> slots;
  for (size_t n = 0U; n < texts.size(); ++n)
  {
    slots.push_back(store.arrive(set, 100U + static_cast<uint32_t>(n), 1));
    const std::vector<uint8_t> value = wireString(texts[n]);
    EXPECT_TRUE(store.write(set, slots.back().position, 20U, value.data(), static_cast<uint32_t>(value.size())));
  }
  store.endCycle({}, {});
  const sen_store_view* view = store.view();
  const uint8_t* areaBefore = view->sets[0].area;
  EXPECT_EQ(view->sets[0].area_bytes, 9U + 10U + 9U);

  // The value at a position, read through its offset cell.
  auto valueAt = [&view](uint32_t position)
  {
    const uint8_t* cell = view->sets[0].columns[0].cells + static_cast<size_t>(position) * 8U;  // NOLINT
    const uint32_t offset = readU32(cell);
    const uint32_t length = readU32(cell + 4U);
    return std::vector<uint8_t>(view->sets[0].area + offset, view->sets[0].area + offset + length);  // NOLINT
  };

  store.beginCycle();
  std::ignore = store.depart(set, slots[1].index);  // "second" dies, 10 bytes of 28; "third" moves into position 1
  store.endCycle({}, {});
  view = store.view();
  EXPECT_EQ(view->sets[0].area_bytes, 9U + 10U + 9U) << "10 dead bytes against 18 live ones are left in place";
  EXPECT_EQ(readU32(view->sets[0].columns[0].cells + 8U), 19U) << "third's offset did not move";  // NOLINT
  EXPECT_EQ(valueAt(0U), wireString("first"));
  EXPECT_EQ(valueAt(1U), wireString("third"));

  store.beginCycle();
  std::ignore = store.depart(set, slots[0].index);  // "first" dies too: 19 dead bytes against 9 live
  store.endCycle({}, {});
  view = store.view();
  EXPECT_EQ(view->sets[0].area_bytes, 9U);
  EXPECT_EQ(view->sets[0].area, areaBefore);
  EXPECT_EQ(readU32(view->sets[0].columns[0].cells), 0U) << "third moved down to the area's start";  // NOLINT
  EXPECT_EQ(valueAt(0U), wireString("third"));
}

/// @test
/// Verifies the cycle lists move the generation exactly when their storage moves: the first slot, a list too long
/// for the room it had; and not when a list of the same or a smaller size lands in room that suffices.
TEST(SenCStoreUnit, TheCycleListsRaiseTheGenerationOnlyWhenTheirStorageMoves)
{
  sen::c::impl::Store store;
  std::ignore = store.addSet(1U, {{10U, SEN_CELL_INLINE, 4U}});
  store.endCycle({}, {});
  const uint64_t settled = store.view()->generation;

  sen_store_slot slot {};
  slot.size = static_cast<uint32_t>(sizeof(sen_store_slot));
  store.endCycle({slot}, {});
  EXPECT_EQ(store.view()->generation, settled + 1U) << "the first slot gives the added list its storage";
  store.endCycle({slot}, {});
  EXPECT_EQ(store.view()->generation, settled + 1U) << "the same size lands in the same storage";
  store.endCycle({}, {slot});
  EXPECT_EQ(store.view()->generation, settled + 2U) << "the removed list's first slot";
  store.endCycle(std::vector<sen_store_slot>(64U, slot), {});
  EXPECT_EQ(store.view()->generation, settled + 3U) << "a list past the room it had moves";
  store.endCycle(std::vector<sen_store_slot>(2U, slot), {});
  EXPECT_EQ(store.view()->generation, settled + 3U) << "a smaller list lands in room that suffices";
}

/// @test
/// Verifies a cycle's change list names the objects whose cells moved and which columns moved, one entry per
/// object however many of its columns were written, and that an unselected id records nothing.
TEST(SenCStoreUnit, TheChangeListNamesWhatMovedAndOneEntryCarriesAnObjectsColumns)
{
  sen::c::impl::Store store;
  const uint32_t set = store.addSet(1U, {{10U, SEN_CELL_INLINE, 4U}, {11U, SEN_CELL_INLINE, 4U}});
  const auto a = store.arrive(set, 100U, 1);
  const auto b = store.arrive(set, 200U, 2);
  store.endCycle({}, {});

  store.beginCycle();
  EXPECT_TRUE(store.write(set, a.position, 10U, littleEndian(7U).data(), 4U));
  EXPECT_TRUE(store.write(set, a.position, 11U, littleEndian(8U).data(), 4U));
  EXPECT_TRUE(store.write(set, b.position, 11U, littleEndian(9U).data(), 4U));
  EXPECT_FALSE(store.write(set, b.position, 99U, littleEndian(1U).data(), 4U));  // no column for that id
  store.endCycle({}, {});

  const sen_store_view* view = store.view();
  ASSERT_EQ(view->changed_count, 2U);
  EXPECT_EQ(view->change_size, sizeof(sen_store_change));
  EXPECT_EQ(view->changed[0].set, set);
  EXPECT_EQ(view->changed[0].position, a.position);
  EXPECT_EQ(view->masks[view->changed[0].masks_at], 0b11U);  // both columns of the first object
  EXPECT_EQ(view->changed[1].position, b.position);
  EXPECT_EQ(view->masks[view->changed[1].masks_at], 0b10U);  // the second column alone
}

/// @test
/// Verifies an arriving object's initial values are not a change, and that the list is the cycle's alone: a
/// second cycle that writes nothing publishes an empty list.
TEST(SenCStoreUnit, AnInitialWriteIsNotAChangeAndTheListIsTheCyclesAlone)
{
  sen::c::impl::Store store;
  const uint32_t set = store.addSet(1U, {{10U, SEN_CELL_INLINE, 4U}});

  store.beginCycle();
  const auto a = store.arrive(set, 100U, 1);
  EXPECT_TRUE(store.writeInitial(set, a.position, 10U, littleEndian(7U).data(), 4U));
  store.endCycle({}, {});
  EXPECT_EQ(store.view()->changed_count, 0U);

  store.beginCycle();
  EXPECT_TRUE(store.write(set, a.position, 10U, littleEndian(8U).data(), 4U));
  store.endCycle({}, {});
  EXPECT_EQ(store.view()->changed_count, 1U);

  store.beginCycle();
  store.endCycle({}, {});
  EXPECT_EQ(store.view()->changed_count, 0U);
}

/// @test
/// Verifies the mask spans as many words as the set's columns need, so a column past the sixty-fourth sets its
/// bit in the second word.
TEST(SenCStoreUnit, TheChangeMaskSpansMoreThanOneWordPastSixtyFourColumns)
{
  std::vector<sen::c::impl::ColumnShape> shapes;
  shapes.reserve(70U);
  for (uint32_t id = 0U; id < 70U; ++id)
  {
    shapes.push_back({id, SEN_CELL_INLINE, 4U});
  }
  sen::c::impl::Store store;
  const uint32_t set = store.addSet(1U, shapes);
  const auto a = store.arrive(set, 100U, 1);
  store.endCycle({}, {});

  store.beginCycle();
  EXPECT_TRUE(store.write(set, a.position, 65U, littleEndian(7U).data(), 4U));
  EXPECT_TRUE(store.write(set, a.position, 2U, littleEndian(8U).data(), 4U));
  store.endCycle({}, {});

  const sen_store_view* view = store.view();
  ASSERT_EQ(view->changed_count, 1U);
  EXPECT_EQ(view->masks[view->changed[0].masks_at], 1ULL << 2U);
  EXPECT_EQ(view->masks[view->changed[0].masks_at + 1U], 1ULL << 1U);  // column 65 is bit 1 of the second word
}

/// @test
/// Verifies the cycle lists reach the view in the order they were applied: a binding that re-seats its rows from
/// the removed list relies on that order.
TEST(SenCStoreUnit, TheCycleListsReachTheViewInTheOrderTheyWereApplied)
{
  sen::c::impl::Store store;
  const uint32_t set = store.addSet(1U, {{10U, SEN_CELL_INLINE, 4U}});
  std::vector<sen_store_slot> added;
  for (sen_object_id id: {300U, 100U, 200U})
  {
    const auto slot = store.arrive(set, id, 1);
    sen_store_slot out {};
    out.size = static_cast<uint32_t>(sizeof(sen_store_slot));
    out.set = set;
    out.index = slot.index;
    out.generation = slot.generation;
    out.id = id;
    added.push_back(out);
  }
  store.endCycle(added, {});

  const sen_store_view* view = store.view();
  ASSERT_EQ(view->added_count, 3U);
  EXPECT_EQ(view->added[0].id, 300U);
  EXPECT_EQ(view->added[1].id, 100U);
  EXPECT_EQ(view->added[2].id, 200U);
}

/// @test
/// Verifies a cycle that records a change for every object of a full set allocates nothing: the buffers the cycle
/// builds into are reserved with the set, so the byte count does not move across the cycle.
TEST(SenCStoreUnit, ACycleRecordingEveryObjectAllocatesNothing)
{
  sen::c::impl::Store store;
  const uint32_t set = store.addSet(1U, {{10U, SEN_CELL_INLINE, 4U}});
  std::vector<uint32_t> positions;
  positions.reserve(16U);
  for (uint32_t n = 0U; n < 16U; ++n)
  {
    positions.push_back(store.arrive(set, 100U + n, 1).position);
  }
  store.endCycle({}, {});
  const uint64_t before = store.view()->mapped_bytes;

  store.beginCycle();
  for (uint32_t position: positions)
  {
    EXPECT_TRUE(store.write(set, position, 10U, littleEndian(position).data(), 4U));
  }
  store.endCycle({}, {});
  ASSERT_EQ(store.view()->changed_count, 16U);
  EXPECT_EQ(store.view()->mapped_bytes, before) << "the cycle grew a buffer it should have had reserved";
}

/// @test
/// Verifies a change recorded after a departure in the same cycle names the object that is at that position when
/// the cycle ends: the C library applies every departure before it writes a changed value, and the departure moves
/// the last object into the hole.
TEST(SenCStoreUnit, AChangeRecordedAfterADepartureInTheSameCycleNamesTheRightObject)
{
  sen::c::impl::Store store;
  const uint32_t set = store.addSet(1U, {{10U, SEN_CELL_INLINE, 4U}});
  const auto first = store.arrive(set, 100U, 1);
  const auto second = store.arrive(set, 200U, 2);
  const auto third = store.arrive(set, 300U, 3);
  store.endCycle({}, {});
  ASSERT_EQ(first.position, 0U);
  ASSERT_EQ(third.position, 2U);

  store.beginCycle();
  store.depart(set, first.index);  // the last position fills the hole, so 300 is now at position 0
  const auto moved = store.positionOf(set, third.index, third.generation);
  ASSERT_TRUE(moved.has_value());
  ASSERT_EQ(*moved, 0U);
  EXPECT_TRUE(store.write(set, *moved, 10U, littleEndian(33U).data(), 4U));
  store.endCycle({}, {});

  const sen_store_view* view = store.view();
  ASSERT_EQ(view->changed_count, 1U);
  EXPECT_EQ(view->changed[0].position, 0U);
  EXPECT_EQ(view->sets[0].ids[view->changed[0].position], 300U) << "the entry named another object";
  EXPECT_EQ(view->sets[0].indices[view->changed[0].position], third.index);
  EXPECT_EQ(second.position, 1U);
}

/// @test
/// Verifies the widest wire size a value can take, which decides a column's layout, follows Sen's own
/// boundedness: a bounded type answers a size and an unbounded one answers nothing.
TEST(SenCStoreUnit, TheWidestWireSizeFollowsSensBoundedness)
{
  const auto& plain = *sen_c_model::PlainBase::meta();
  EXPECT_EQ(sen::c::impl::widestWireSize(*plain.searchPropertyByName("count")->getType()), std::optional<uint32_t>(4U));
  EXPECT_EQ(sen::c::impl::widestWireSize(*plain.searchPropertyByName("colour")->getType()),
            std::optional<uint32_t>(1U));
  EXPECT_FALSE(sen::c::impl::widestWireSize(*plain.searchPropertyByName("label")->getType()).has_value());
}

/// @test
/// Verifies a bounded sequence whose widest value is more than a uint32_t stride holds answers nothing, so its column
/// takes an offset cell, where a 32-bit product would wrap to a stride of a few bytes that refuses every value; and
/// that one inside the limit keeps its width.
TEST(SenCStoreUnit, ABoundedTypeTooWideForAStrideAnswersNoWidth)
{
  constexpr size_t wraps = (size_t {1U} << 29U) + 1U;  // eight bytes each: 2^32 + 8, which wraps to 8
  const auto tooWide =
    sen::SequenceType::make(sen::SequenceSpec("TooWide", "sen_c_test.TooWide", "", sen::UInt64Type::get(), wraps));
  EXPECT_FALSE(sen::c::impl::widestWireSize(*tooWide).has_value());

  const auto fixedTooWide = sen::SequenceType::make(
    sen::SequenceSpec("FixedTooWide", "sen_c_test.FixedTooWide", "", sen::UInt64Type::get(), wraps, true));
  EXPECT_FALSE(sen::c::impl::widestWireSize(*fixedTooWide).has_value());

  constexpr size_t fits = (size_t {1U} << 28U);  // eight bytes each and the count: 2^31 + 4
  const auto wide =
    sen::SequenceType::make(sen::SequenceSpec("Wide", "sen_c_test.Wide", "", sen::UInt64Type::get(), fits));
  EXPECT_EQ(sen::c::impl::widestWireSize(*wide), std::optional<uint32_t>((uint32_t {1U} << 31U) + 4U));
}

}  // namespace
