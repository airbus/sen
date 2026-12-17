// === store.h =========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_STORE_H
#define SEN_C_STORE_H

#include "sen/c/sen.h"

// sen
#include "sen/core/meta/type.h"

// std
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace sen::c::impl
{

/// The widest wire size a value of this type can take, or nothing for a type whose values grow (a string, an
/// unbounded sequence, or anything holding one) and for one whose widest value does not fit a uint32_t stride. A
/// variant reserves its widest alternative.
[[nodiscard]] std::optional<uint32_t> widestWireSize(const sen::Type& type);

/// How one selected property is laid out in a set, decided once from its type.
struct ColumnShape
{
  uint32_t propertyId = 0U;
  sen_cell_layout layout = SEN_CELL_UNKNOWN;
  uint32_t stride = 0U;
};

/// Where an object sits after it arrived: its set, its stable index, the generation the index carries and its
/// dense position.
struct StoreSlot
{
  uint32_t set = 0U;
  uint32_t index = 0U;
  uint32_t generation = 0U;
  uint32_t position = 0U;
};

/// The memory a binding maps: the class sets with their columns and arrays, the growth that moves them, and
/// the count of every byte held. It knows nothing of Sen but a type's width; the subscription feeds it. Every
/// buffer it hands out through the view is stable until the view's generation moves, and a buffer replaced by
/// growth is kept until the next cycle, when nothing can point into it.
class Store final
{
  SEN_NOCOPY_NOMOVE(Store)

public:
  Store();
  ~Store();

public:
  /// A class set laid out from these columns. Raises the generation. Answers the set's index.
  uint32_t addSet(uint32_t classId, const std::vector<ColumnShape>& columns);
  [[nodiscard]] std::optional<uint32_t> findSet(uint32_t classId) const noexcept;

  /// Takes a slot for an arriving object, growing the set if it must (which raises the generation).
  [[nodiscard]] StoreSlot arrive(uint32_t set, sen_object_id id, int64_t commitTimeNs);

  /// Writes one value's wire bytes into the object's cell for that property and records the column as moved,
  /// so the binding patches from the cycle's change list. False when the set has no column for the id: the property
  /// is not selected.
  bool write(uint32_t set, uint32_t position, uint32_t propertyId, const uint8_t* bytes, uint32_t length);

  /// The same write for an arriving object's initial values, which are not a change: the binding fills the row
  /// whole from the added list.
  bool writeInitial(uint32_t set, uint32_t position, uint32_t propertyId, const uint8_t* bytes, uint32_t length);

  /// Refreshes the commit time of the object at that position; nothing else moves.
  void touch(uint32_t set, uint32_t position, int64_t commitTimeNs);

  /// Frees the object's slot: the last position moves into the hole, the index goes to the free list with its
  /// generation raised. Answers the generation the slot carried.
  uint32_t depart(uint32_t set, uint32_t index);

  /// The dense position of a stable index while it carries this generation.
  [[nodiscard]] std::optional<uint32_t> positionOf(uint32_t set, uint32_t index, uint32_t generation) const noexcept;

  /// Whether a stable index of a set is in use, and if so at which position and generation.
  [[nodiscard]] std::optional<StoreSlot> slotOf(uint32_t set, uint32_t index) const noexcept;

  /// The start of a cycle: frees what the previous cycle retired.
  void beginCycle();

  /// The end of a cycle: compacts every area whose dead bytes outweigh its live ones, publishes the cycle's lists and
  /// counts.
  void endCycle(const std::vector<sen_store_slot>& added, const std::vector<sen_store_slot>& removed);

  [[nodiscard]] const sen_store_view* view() const noexcept { return &view_; }
  [[nodiscard]] uint64_t mappedBytes() const noexcept { return view_.mapped_bytes; }
  [[nodiscard]] std::size_t count() const noexcept;

  /// Frees everything at once, for the subscription's release.
  void clear();

private:
  using Buffer = std::vector<uint8_t>;

  struct Column
  {
    ColumnShape shape;
    Buffer cells;  // capacity * stride bytes
  };

  struct Set
  {
    uint32_t classId = 0U;
    uint32_t count = 0U;
    uint32_t capacity = 0U;
    std::vector<Column> columns;
    std::unordered_map<uint32_t, uint32_t> columnOf;  // property id to column index, the first column of an id
    std::vector<sen_store_column> columnViews;
    Buffer ids;          // per position: sen_object_id
    Buffer commitTimes;  // per position: int64_t
    Buffer indices;      // per position: uint32_t
    Buffer positions;    // per index: uint32_t, SEN_STORE_NO_POSITION when free
    Buffer generations;  // per index: uint32_t
    std::vector<uint32_t> freeIndices;
    Buffer area;
    uint64_t areaUsed = 0U;
    uint64_t areaDead = 0U;
  };

  bool writeCell(uint32_t set,
                 uint32_t position,
                 uint32_t propertyId,
                 const uint8_t* bytes,
                 uint32_t length,
                 bool asChange);
  void recordChange(uint32_t set, uint32_t position, uint32_t column);
  void reserveChangeBuffers();
  void grow(Set& set, uint32_t neededCapacity);
  void growArea(Set& set, uint64_t neededBytes);
  void compactArea(uint32_t setIndex, Set& set);
  void retire(Buffer&& buffer);
  void publish();
  void recount();

private:
  std::vector<Set> sets_;
  std::vector<sen_store_set> setViews_;
  std::vector<sen_store_slot> added_;
  std::vector<sen_store_slot> removed_;
  // The cycle builds into the pending pair and endCycle copies it into the published one, so a publish during the
  // cycle shows the previous cycle's whole list.
  std::vector<sen_store_change> changes_;
  std::vector<uint64_t> masks_;
  std::vector<sen_store_change> pendingChanges_;
  std::vector<uint64_t> pendingMasks_;
  std::vector<Buffer> retired_;
  sen_store_view view_ {};
};

}  // namespace sen::c::impl

#endif  // SEN_C_STORE_H
