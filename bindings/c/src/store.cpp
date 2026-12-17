// === store.cpp =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "store.h"

#include "sen/c/sen.h"

// implementation
#include "counts.h"

// sen
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/variant_type.h"

// std
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::c::impl
{
namespace
{

constexpr uint32_t initialCapacity = 16U;
constexpr uint64_t initialAreaBytes = 256U;

template <typename T>
[[nodiscard]] T* at(std::vector<uint8_t>& buffer, std::size_t index) noexcept
{
  return reinterpret_cast<T*>(buffer.data() + index * sizeof(T));  // NOLINT
}

template <typename T>
[[nodiscard]] const T* at(const std::vector<uint8_t>& buffer, std::size_t index) noexcept
{
  return reinterpret_cast<const T*>(buffer.data() + index * sizeof(T));  // NOLINT
}

[[nodiscard]] uint32_t readU32(const uint8_t* bytes) noexcept
{
  uint32_t value = 0U;
  std::memcpy(&value, bytes, sizeof(value));
  return value;
}

void writeU32(uint8_t* bytes, uint32_t value) noexcept { std::memcpy(bytes, &value, sizeof(value)); }

/// The widest a stride can be. Every width below is checked against it as it is summed, so none wraps.
constexpr uint64_t widestStride = std::numeric_limits<uint32_t>::max();

/// width plus extra, or nothing when the sum is wider than widestStride.
[[nodiscard]] std::optional<uint64_t> widened(std::optional<uint64_t> width, uint64_t extra) noexcept
{
  if (!width.has_value() || extra > widestStride - *width)
  {
    return std::nullopt;
  }
  return *width + extra;
}

/// widestWireSize's walk, in 64 bits.
[[nodiscard]] std::optional<uint64_t> widestBytes(const sen::Type& type)
{
  if (!type.isBounded())
  {
    return std::nullopt;
  }
  if (const auto* numeric = type.asNumericType(); numeric != nullptr)
  {
    return numeric->getByteSize();
  }
  if (type.isBoolType())
  {
    return 1U;
  }
  if (const auto* quantity = type.asQuantityType(); quantity != nullptr)
  {
    return quantity->getElementType()->getByteSize();
  }
  if (const auto* enumeration = type.asEnumType(); enumeration != nullptr)
  {
    return enumeration->getStorageType().getByteSize();
  }
  if (const auto* alias = type.asAliasType(); alias != nullptr)
  {
    return widestBytes(*alias->getAliasedType());
  }
  if (const auto* optional = type.asOptionalType(); optional != nullptr)
  {
    return widened(widestBytes(*optional->getType()), 1U);
  }
  if (const auto* structure = type.asStructType(); structure != nullptr)
  {
    std::optional<uint64_t> total = 0U;
    for (const auto& field: structure->getAllFields())
    {
      const auto width = widestBytes(*field.type);
      if (!width.has_value())
      {
        return std::nullopt;
      }
      total = widened(total, *width);
    }
    return total;
  }
  if (const auto* variant = type.asVariantType(); variant != nullptr)
  {
    uint64_t widest = 0U;
    for (const auto& field: variant->getFields())
    {
      const auto width = widestBytes(*field.type);
      if (!width.has_value())
      {
        return std::nullopt;
      }
      widest = std::max(widest, *width);
    }
    return widened(widest, 4U);
  }
  if (const auto* sequence = type.asSequenceType(); sequence != nullptr)
  {
    const auto element = widestBytes(*sequence->getElementType());
    const auto bound = sequence->getMaxSize();
    if (!element.has_value() || !bound.has_value())
    {
      return std::nullopt;
    }
    if (*element != 0U && *bound > widestStride / *element)
    {
      return std::nullopt;
    }
    const uint64_t elements = static_cast<uint64_t>(*bound) * *element;
    return sequence->hasFixedSize() ? std::optional<uint64_t>(elements) : widened(elements, 4U);
  }
  return std::nullopt;  // a class is never a value, and a kind not named above is not laid out inline
}

}  // namespace

std::optional<uint32_t> widestWireSize(const sen::Type& type)
{
  const auto bytes = widestBytes(type);
  if (!bytes.has_value() || *bytes > widestStride)
  {
    return std::nullopt;
  }
  return static_cast<uint32_t>(*bytes);
}

//--------------------------------------------------------------------------------------------------------------
// Store
//--------------------------------------------------------------------------------------------------------------

Store::Store()
{
  view_.size = static_cast<uint32_t>(sizeof(sen_store_view));
  view_.set_size = static_cast<uint32_t>(sizeof(sen_store_set));
  view_.slot_size = static_cast<uint32_t>(sizeof(sen_store_slot));
  publish();
}

Store::~Store() { counts().mappedBytes.fetch_sub(view_.mapped_bytes); }

uint32_t Store::addSet(uint32_t classId, const std::vector<ColumnShape>& columns)
{
  Set set;
  set.classId = classId;
  set.capacity = initialCapacity;
  for (const auto& shape: columns)
  {
    Column column;
    column.shape = shape;
    column.cells.assign(static_cast<std::size_t>(set.capacity) * shape.stride, 0U);
    set.columnOf.emplace(shape.propertyId, static_cast<uint32_t>(set.columns.size()));
    set.columns.push_back(std::move(column));
  }
  set.ids.assign(static_cast<std::size_t>(set.capacity) * sizeof(sen_object_id), 0U);
  set.commitTimes.assign(static_cast<std::size_t>(set.capacity) * sizeof(int64_t), 0U);
  set.indices.assign(static_cast<std::size_t>(set.capacity) * sizeof(uint32_t), 0U);
  set.positions.assign(static_cast<std::size_t>(set.capacity) * sizeof(uint32_t), 0xffU);
  set.generations.assign(static_cast<std::size_t>(set.capacity) * sizeof(uint32_t), 0U);
  set.area.assign(initialAreaBytes, 0U);
  for (uint32_t index = set.capacity; index > 0U; --index)
  {
    set.freeIndices.push_back(index - 1U);  // the lowest index is taken first
  }
  sets_.push_back(std::move(set));

  reserveChangeBuffers();

  // A new set moves the array the binding walks; the generation announces it.
  ++view_.generation;
  publish();
  return static_cast<uint32_t>(sets_.size() - 1U);
}

std::optional<uint32_t> Store::findSet(uint32_t classId) const noexcept
{
  for (std::size_t index = 0U; index < sets_.size(); ++index)
  {
    if (sets_[index].classId == classId)
    {
      return static_cast<uint32_t>(index);
    }
  }
  return std::nullopt;
}

StoreSlot Store::arrive(uint32_t setIndex, sen_object_id id, int64_t commitTimeNs)
{
  Set& set = sets_[setIndex];
  if (set.freeIndices.empty())
  {
    grow(set, set.capacity * 2U);
  }

  const uint32_t index = set.freeIndices.back();
  set.freeIndices.pop_back();
  const uint32_t position = set.count++;

  *at<uint32_t>(set.positions, index) = position;
  *at<sen_object_id>(set.ids, position) = id;
  *at<int64_t>(set.commitTimes, position) = commitTimeNs;
  *at<uint32_t>(set.indices, position) = index;
  for (auto& column: set.columns)
  {
    std::memset(column.cells.data() + static_cast<std::size_t>(position) * column.shape.stride, 0, column.shape.stride);
  }

  StoreSlot slot;
  slot.set = setIndex;
  slot.index = index;
  slot.generation = *at<uint32_t>(set.generations, index);
  slot.position = position;
  return slot;
}

bool Store::write(uint32_t setIndex, uint32_t position, uint32_t propertyId, const uint8_t* bytes, uint32_t length)
{
  return writeCell(setIndex, position, propertyId, bytes, length, true);
}

bool Store::writeInitial(uint32_t setIndex,
                         uint32_t position,
                         uint32_t propertyId,
                         const uint8_t* bytes,
                         uint32_t length)
{
  return writeCell(setIndex, position, propertyId, bytes, length, false);
}

bool Store::writeCell(uint32_t setIndex,
                      uint32_t position,
                      uint32_t propertyId,
                      const uint8_t* bytes,
                      uint32_t length,
                      bool asChange)
{
  Set& set = sets_[setIndex];
  const auto found = set.columnOf.find(propertyId);
  if (found == set.columnOf.end())
  {
    return false;
  }
  const uint32_t index = found->second;
  Column& column = set.columns[index];
  uint8_t* cell = column.cells.data() + static_cast<std::size_t>(position) * column.shape.stride;
  if (column.shape.layout == SEN_CELL_INLINE)
  {
    // A value wider than its stride is a layout defect of this library's own: the cell stays zero and the
    // write answers false.
    if (length > column.shape.stride)
    {
      return false;
    }
    std::memset(cell, 0, column.shape.stride);
    std::memcpy(cell, bytes, length);
    if (asChange)
    {
      recordChange(setIndex, position, index);
    }
    return true;
  }

  // An offset cell: a previous value at this cell becomes dead bytes for a later compaction.
  const uint32_t oldLength = readU32(cell + 4U);
  set.areaDead += oldLength;
  if (set.areaUsed + length > set.area.size())
  {
    growArea(set, set.areaUsed + length);
  }
  std::memcpy(set.area.data() + set.areaUsed, bytes, length);
  writeU32(cell, static_cast<uint32_t>(set.areaUsed));
  writeU32(cell + 4U, length);
  set.areaUsed += length;
  if (asChange)
  {
    recordChange(setIndex, position, index);
  }
  return true;
}

void Store::reserveChangeBuffers()
{
  std::size_t entries = 0U;
  std::size_t words = 0U;
  for (const auto& set: sets_)
  {
    entries += set.capacity;
    words += static_cast<std::size_t>(set.capacity) * ((set.columns.size() + 63U) / 64U);
  }
  changes_.reserve(entries);
  pendingChanges_.reserve(entries);
  masks_.reserve(words);
  pendingMasks_.reserve(words);
}

void Store::recordChange(uint32_t setIndex, uint32_t position, uint32_t column)
{
  const std::size_t words = (sets_[setIndex].columns.size() + 63U) / 64U;

  // One entry per object per cycle. The subscription writes every block of one object before the next object, so
  // while it writes, the last entry is this object's.
  if (!pendingChanges_.empty() && pendingChanges_.back().set == setIndex && pendingChanges_.back().position == position)
  {
    pendingMasks_[pendingChanges_.back().masks_at + column / 64U] |= 1ULL << (column % 64U);
    return;
  }

  sen_store_change entry {};
  entry.size = static_cast<uint32_t>(sizeof(sen_store_change));
  entry.set = setIndex;
  entry.position = position;
  entry.masks_at = static_cast<uint32_t>(pendingMasks_.size());
  pendingMasks_.resize(pendingMasks_.size() + words, 0U);
  pendingMasks_[entry.masks_at + column / 64U] |= 1ULL << (column % 64U);
  pendingChanges_.push_back(entry);
}

void Store::touch(uint32_t setIndex, uint32_t position, int64_t commitTimeNs)
{
  *at<int64_t>(sets_[setIndex].commitTimes, position) = commitTimeNs;
}

uint32_t Store::depart(uint32_t setIndex, uint32_t index)
{
  Set& set = sets_[setIndex];
  const uint32_t position = *at<uint32_t>(set.positions, index);
  const uint32_t generation = *at<uint32_t>(set.generations, index);
  const uint32_t last = set.count - 1U;

  // The departing object's variable-length bytes are dead from here.
  for (auto& column: set.columns)
  {
    if (column.shape.layout == SEN_CELL_OFFSET)
    {
      set.areaDead += readU32(column.cells.data() + static_cast<std::size_t>(position) * column.shape.stride + 4U);
    }
  }

  // The last position fills the hole, so the arrays stay packed and no position is an identity.
  if (position != last)
  {
    *at<sen_object_id>(set.ids, position) = *at<sen_object_id>(set.ids, last);
    *at<int64_t>(set.commitTimes, position) = *at<int64_t>(set.commitTimes, last);
    const uint32_t movedIndex = *at<uint32_t>(set.indices, last);
    *at<uint32_t>(set.indices, position) = movedIndex;
    *at<uint32_t>(set.positions, movedIndex) = position;
    for (auto& column: set.columns)
    {
      std::memcpy(column.cells.data() + static_cast<std::size_t>(position) * column.shape.stride,
                  column.cells.data() + static_cast<std::size_t>(last) * column.shape.stride,
                  column.shape.stride);
    }
  }
  --set.count;

  *at<uint32_t>(set.positions, index) = SEN_STORE_NO_POSITION;
  *at<uint32_t>(set.generations, index) = generation + 1U;
  set.freeIndices.push_back(index);
  return generation;
}

std::optional<uint32_t> Store::positionOf(uint32_t setIndex, uint32_t index, uint32_t generation) const noexcept
{
  const auto slot = slotOf(setIndex, index);
  if (!slot.has_value() || slot->generation != generation)
  {
    return std::nullopt;
  }
  return slot->position;
}

std::optional<StoreSlot> Store::slotOf(uint32_t setIndex, uint32_t index) const noexcept
{
  if (setIndex >= sets_.size())
  {
    return std::nullopt;
  }
  const Set& set = sets_[setIndex];
  if (index >= set.capacity)
  {
    return std::nullopt;
  }
  const uint32_t position = *at<uint32_t>(set.positions, index);
  if (position == SEN_STORE_NO_POSITION)
  {
    return std::nullopt;
  }
  StoreSlot slot;
  slot.set = setIndex;
  slot.index = index;
  slot.generation = *at<uint32_t>(set.generations, index);
  slot.position = position;
  return slot;
}

void Store::beginCycle()
{
  retired_.clear();
  pendingChanges_.clear();
  pendingMasks_.clear();
}

void Store::endCycle(const std::vector<sen_store_slot>& added, const std::vector<sen_store_slot>& removed)
{
  // An area is compacted once its dead bytes outweigh its live ones, so each compaction is paid for by the writes that
  // made them dead, and a cycle that changes one value does not move the whole area.
  for (std::size_t index = 0U; index < sets_.size(); ++index)
  {
    if (sets_[index].areaDead > sets_[index].areaUsed / 2U)
    {
      compactArea(static_cast<uint32_t>(index), sets_[index]);
    }
  }

  // The lists are the cycle's. A binding reads them fresh, but their storage is announced like any other: the
  // generation moves when a list's address changed across the copy.
  const auto addedBefore = reinterpret_cast<std::uintptr_t>(added_.data());      // NOLINT
  const auto removedBefore = reinterpret_cast<std::uintptr_t>(removed_.data());  // NOLINT
  const auto changedBefore = reinterpret_cast<std::uintptr_t>(changes_.data());  // NOLINT
  const auto masksBefore = reinterpret_cast<std::uintptr_t>(masks_.data());      // NOLINT
  added_ = added;
  removed_ = removed;
  // Assigned, never swapped: a swap alternates two buffers, so the published address would change every cycle
  // and raise the generation when nothing a binding holds had moved.
  changes_ = pendingChanges_;
  masks_ = pendingMasks_;
  if (reinterpret_cast<std::uintptr_t>(added_.data()) != addedBefore ||      // NOLINT
      reinterpret_cast<std::uintptr_t>(removed_.data()) != removedBefore ||  // NOLINT
      reinterpret_cast<std::uintptr_t>(changes_.data()) != changedBefore ||  // NOLINT
      reinterpret_cast<std::uintptr_t>(masks_.data()) != masksBefore)        // NOLINT
  {
    ++view_.generation;
  }

  ++view_.cycle;
  publish();
}

std::size_t Store::count() const noexcept
{
  std::size_t total = 0U;
  for (const auto& set: sets_)
  {
    total += set.count;
  }
  return total;
}

void Store::clear()
{
  // Swapped with empty vectors so the capacity goes too: a released store holds nothing, and its byte count reads
  // zero.
  std::vector<Set>().swap(sets_);
  std::vector<sen_store_set>().swap(setViews_);
  std::vector<sen_store_slot>().swap(added_);
  std::vector<sen_store_slot>().swap(removed_);
  std::vector<sen_store_change>().swap(changes_);
  std::vector<sen_store_change>().swap(pendingChanges_);
  std::vector<uint64_t>().swap(masks_);
  std::vector<uint64_t>().swap(pendingMasks_);
  std::vector<Buffer>().swap(retired_);
  ++view_.generation;
  publish();
}

void Store::grow(Set& set, uint32_t neededCapacity)
{
  const uint32_t oldCapacity = set.capacity;
  set.capacity = std::max(neededCapacity, oldCapacity * 2U);

  auto regrow = [this, oldCapacity, &set](Buffer& buffer, std::size_t elementBytes, uint8_t fill)
  {
    Buffer replacement(static_cast<std::size_t>(set.capacity) * elementBytes, fill);
    std::memcpy(replacement.data(), buffer.data(), static_cast<std::size_t>(oldCapacity) * elementBytes);
    retire(std::move(buffer));
    buffer = std::move(replacement);
  };

  for (auto& column: set.columns)
  {
    regrow(column.cells, column.shape.stride, 0U);
  }
  regrow(set.ids, sizeof(sen_object_id), 0U);
  regrow(set.commitTimes, sizeof(int64_t), 0U);
  regrow(set.indices, sizeof(uint32_t), 0U);
  regrow(set.positions, sizeof(uint32_t), 0xffU);
  regrow(set.generations, sizeof(uint32_t), 0U);

  for (uint32_t index = set.capacity; index > oldCapacity; --index)
  {
    set.freeIndices.push_back(index - 1U);
  }

  reserveChangeBuffers();

  // Every column moved: the binding re-derives its bases when it sees this.
  ++view_.generation;
}

void Store::growArea(Set& set, uint64_t neededBytes)
{
  Buffer replacement(static_cast<std::size_t>(std::max(neededBytes, static_cast<uint64_t>(set.area.size()) * 2U)), 0U);
  std::memcpy(replacement.data(), set.area.data(), static_cast<std::size_t>(set.areaUsed));
  retire(std::move(set.area));
  set.area = std::move(replacement);
  ++view_.generation;
}

void Store::compactArea(uint32_t setIndex, Set& set)
{
  std::ignore = setIndex;

  // Every live value, in the order it sits in the area, moves down over the dead bytes; offsets follow it.
  // The area's own address does not change, so this announces nothing.
  struct Live
  {
    uint8_t* cell;
    uint32_t offset;
    uint32_t length;
  };
  std::vector<Live> live;
  for (auto& column: set.columns)
  {
    if (column.shape.layout != SEN_CELL_OFFSET)
    {
      continue;
    }
    for (uint32_t position = 0U; position < set.count; ++position)
    {
      uint8_t* cell = column.cells.data() + static_cast<std::size_t>(position) * column.shape.stride;
      live.push_back(Live {cell, readU32(cell), readU32(cell + 4U)});
    }
  }
  std::sort(live.begin(), live.end(), [](const Live& lhs, const Live& rhs) { return lhs.offset < rhs.offset; });

  uint64_t used = 0U;
  for (const auto& value: live)
  {
    if (value.offset != used)
    {
      std::memmove(set.area.data() + used, set.area.data() + value.offset, value.length);
      writeU32(value.cell, static_cast<uint32_t>(used));
    }
    used += value.length;
  }
  set.areaUsed = used;
  set.areaDead = 0U;
}

void Store::retire(Buffer&& buffer) { retired_.push_back(std::move(buffer)); }

void Store::publish()
{
  setViews_.resize(sets_.size());
  for (std::size_t index = 0U; index < sets_.size(); ++index)
  {
    Set& set = sets_[index];
    set.columnViews.resize(set.columns.size());
    for (std::size_t column = 0U; column < set.columns.size(); ++column)
    {
      sen_store_column& out = set.columnViews[column];
      out.size = static_cast<uint32_t>(sizeof(sen_store_column));
      out.property_id = set.columns[column].shape.propertyId;
      out.layout = static_cast<uint32_t>(set.columns[column].shape.layout);
      out.stride = set.columns[column].shape.stride;
      out.cells = set.columns[column].cells.data();
    }

    sen_store_set& out = setViews_[index];
    out.size = static_cast<uint32_t>(sizeof(sen_store_set));
    out.class_id = set.classId;
    out.column_count = static_cast<uint32_t>(set.columns.size());
    out.column_size = static_cast<uint32_t>(sizeof(sen_store_column));
    out.columns = set.columnViews.data();
    out.count = set.count;
    out.capacity = set.capacity;
    out.ids = at<sen_object_id>(set.ids, 0U);
    out.commit_times = at<int64_t>(set.commitTimes, 0U);
    out.indices = at<uint32_t>(set.indices, 0U);
    out.positions = at<uint32_t>(set.positions, 0U);
    out.generations = at<uint32_t>(set.generations, 0U);
    out.area = set.area.data();
    out.area_bytes = set.areaUsed;
  }

  view_.set_count = static_cast<uint32_t>(setViews_.size());
  view_.sets = setViews_.data();
  view_.added_count = static_cast<uint32_t>(added_.size());
  view_.removed_count = static_cast<uint32_t>(removed_.size());
  view_.added = added_.data();
  view_.removed = removed_.data();
  view_.changed_count = static_cast<uint32_t>(changes_.size());
  view_.change_size = static_cast<uint32_t>(sizeof(sen_store_change));
  view_.changed = changes_.data();
  view_.masks = masks_.data();
  recount();
}

void Store::recount()
{
  uint64_t bytes = 0U;
  for (const auto& set: sets_)
  {
    for (const auto& column: set.columns)
    {
      bytes += column.cells.capacity();
    }
    bytes += set.ids.capacity() + set.commitTimes.capacity() + set.indices.capacity() + set.positions.capacity() +
             set.generations.capacity() + set.area.capacity() + set.freeIndices.capacity() * sizeof(uint32_t) +
             set.columnViews.capacity() * sizeof(sen_store_column);
  }
  for (const auto& buffer: retired_)
  {
    bytes += buffer.capacity();
  }
  bytes +=
    setViews_.capacity() * sizeof(sen_store_set) + (added_.capacity() + removed_.capacity()) * sizeof(sen_store_slot);
  bytes += (changes_.capacity() + pendingChanges_.capacity()) * sizeof(sen_store_change) +
           (masks_.capacity() + pendingMasks_.capacity()) * sizeof(uint64_t);
  if (bytes != view_.mapped_bytes)
  {
    counts().mappedBytes.fetch_add(bytes - view_.mapped_bytes);  // the difference, so the process figure follows
    view_.mapped_bytes = bytes;
  }
}

}  // namespace sen::c::impl
