// === recordings.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// implementation
#include "bounded_writer.h"
#include "last_error.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/class_helpers.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/callable.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/meta/var.h"
#include "sen/core/meta/variant_type.h"
#include "sen/db/annotation.h"
#include "sen/db/creation.h"
#include "sen/db/deletion.h"
#include "sen/db/event.h"
#include "sen/db/input.h"
#include "sen/db/keyframe.h"
#include "sen/db/property_change.h"
#include "sen/db/snapshot.h"
#include "sen/kernel/type_specs_utils.h"

// generated
#include "stl/sen/db/basic_types.stl.h"
#include "stl/sen/kernel/type_specs.stl.h"

// std
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace
{

using sen::c::impl::BoundedWriter;
using sen::c::impl::fail;
using sen::c::impl::guard;

// What each handle starts with, read as raw bytes before anything else, so a handle of the other kind is refused.
constexpr uint64_t recordingTag = 0x53454e5245434f52ULL;  // "SENRECOR"
constexpr uint64_t cursorTag = 0x53454e43555253ULL;       // "SENCURS"

/// What a recording's handles share: the registry the db library fills from the recording, the reader, and the
/// numbers this library gives the types and events the entries name. Calls on it run one at a time under mutex.
class RecordingState final
{
  SEN_NOCOPY_NOMOVE(RecordingState)

public:
  explicit RecordingState(const std::filesystem::path& path)
    : types_(std::make_unique<sen::CustomTypeRegistry>()), input_(std::make_unique<sen::db::Input>(path, *types_))
  {
  }

  ~RecordingState() = default;

public:
  [[nodiscard]] std::mutex& mutex() noexcept { return mutex_; }
  [[nodiscard]] sen::db::Input& input() noexcept { return *input_; }
  [[nodiscard]] const sen::CustomTypeRegistry& types() const noexcept { return *types_; }

  [[nodiscard]] uint32_t numberType(const sen::ConstTypeHandle<>& type)
  {
    const auto [at, added] = typeNumbers_.try_emplace(type.type(), static_cast<uint32_t>(typeTable_.size()));
    if (added)
    {
      typeTable_.push_back(type);
    }
    return at->second;
  }

  [[nodiscard]] uint32_t numberEvent(const sen::Event* event)
  {
    const auto [at, added] = eventNumbers_.try_emplace(event, static_cast<uint32_t>(eventTable_.size()));
    if (added)
    {
      eventTable_.push_back(event);
    }
    return at->second;
  }

  [[nodiscard]] const sen::Type* typeAt(uint32_t number) const
  {
    return number < typeTable_.size() ? typeTable_[number].type() : nullptr;
  }

  [[nodiscard]] const sen::Event* eventAt(uint32_t number) const noexcept
  {
    return number < eventTable_.size() ? eventTable_[number] : nullptr;
  }

  /// Reads the index file once. The db library's reader appends to its lists as it goes, so a second try after a
  /// failure could list an entry twice; the first failure's message is kept and given to every later call.
  [[nodiscard]] sen_status readIndexes()
  {
    if (indexFailure_.has_value())
    {
      return fail(SEN_E_REFUSED, *indexFailure_);
    }
    try
    {
      std::ignore = input_->getObjectIndexDefinitions();
      std::ignore = input_->getAllKeyframeIndexes();
      return SEN_OK;
    }
    catch (const std::exception& err)
    {
      indexFailure_ = std::string("the recording's index file does not read: ") + err.what();
      return fail(SEN_E_REFUSED, *indexFailure_);
    }
  }

private:
  std::mutex mutex_;
  std::unique_ptr<sen::CustomTypeRegistry> types_;  // outlives the reader, which builds its types into it
  std::unique_ptr<sen::db::Input> input_;
  std::vector<sen::ConstTypeHandle<>> typeTable_;
  std::unordered_map<const sen::Type*, uint32_t> typeNumbers_;
  std::vector<const sen::Event*> eventTable_;
  std::unordered_map<const sen::Event*, uint32_t> eventNumbers_;
  std::optional<std::string> indexFailure_;
};

[[nodiscard]] uint32_t checkedCount(std::size_t count)
{
  if (count > std::numeric_limits<uint32_t>::max())
  {
    sen::throwRuntimeError("a count does not fit the 32 bits the encoding gives it");
  }
  return static_cast<uint32_t>(count);
}

//--------------------------------------------------------------------------------------------------------------
// A value read by name
//--------------------------------------------------------------------------------------------------------------

void writeValue(sen::OutputStream& out, const sen::Var& var);

void writeKind(sen::OutputStream& out, sen_value_kind kind) { out.writeUInt8(static_cast<uint8_t>(kind)); }

void writeValue(sen::OutputStream& out, const sen::Var& var)
{
  std::visit(sen::Overloaded {[&out](const std::monostate& /*val*/) { writeKind(out, SEN_VALUE_EMPTY); },
                              [&out](bool val)
                              {
                                writeKind(out, SEN_VALUE_BOOL);
                                out.writeBool(val);
                              },
                              [&out](uint8_t val)
                              {
                                writeKind(out, SEN_VALUE_U8);
                                out.writeUInt8(val);
                              },
                              [&out](int16_t val)
                              {
                                writeKind(out, SEN_VALUE_I16);
                                out.writeInt16(val);
                              },
                              [&out](uint16_t val)
                              {
                                writeKind(out, SEN_VALUE_U16);
                                out.writeUInt16(val);
                              },
                              [&out](int32_t val)
                              {
                                writeKind(out, SEN_VALUE_I32);
                                out.writeInt32(val);
                              },
                              [&out](uint32_t val)
                              {
                                writeKind(out, SEN_VALUE_U32);
                                out.writeUInt32(val);
                              },
                              [&out](int64_t val)
                              {
                                writeKind(out, SEN_VALUE_I64);
                                out.writeInt64(val);
                              },
                              [&out](uint64_t val)
                              {
                                writeKind(out, SEN_VALUE_U64);
                                out.writeUInt64(val);
                              },
                              [&out](float32_t val)
                              {
                                writeKind(out, SEN_VALUE_F32);
                                out.writeFloat32(val);
                              },
                              [&out](float64_t val)
                              {
                                writeKind(out, SEN_VALUE_F64);
                                out.writeFloat64(val);
                              },
                              [&out](const sen::Duration& val)
                              {
                                writeKind(out, SEN_VALUE_DURATION);
                                out.writeInt64(val.getNanoseconds());
                              },
                              [&out](const sen::TimeStamp& val)
                              {
                                writeKind(out, SEN_VALUE_TIMESTAMP);
                                out.writeInt64(val.sinceEpoch().getNanoseconds());
                              },
                              [&out](const std::string& val)
                              {
                                writeKind(out, SEN_VALUE_STRING);
                                out.writeString(val);
                              },
                              [&out](const sen::VarList& val)
                              {
                                writeKind(out, SEN_VALUE_LIST);
                                out.writeUInt32(checkedCount(val.size()));
                                for (const auto& elem: val)
                                {
                                  writeValue(out, elem);
                                }
                              },
                              [&out](const sen::VarMap& val)
                              {
                                writeKind(out, SEN_VALUE_MAP);
                                out.writeUInt32(checkedCount(val.size()));
                                for (const auto& [key, elem]: val)
                                {
                                  out.writeString(key);
                                  writeValue(out, elem);
                                }
                              },
                              // Left only for a key its variant does not declare, which Sen's reader refuses first:
                              // the key's digits, as Sen's Python module for recordings gives them.
                              [&out](const sen::KeyedVar& val)
                              {
                                writeKind(out, SEN_VALUE_MAP);
                                out.writeUInt32(2U);
                                out.writeString("type");
                                writeKind(out, SEN_VALUE_STRING);
                                out.writeString(std::to_string(std::get<0>(val)));
                                out.writeString("value");
                                const auto& inner = std::get<1>(val);
                                writeValue(out, inner == nullptr ? sen::Var {} : *inner);
                              }},
             static_cast<const sen::Var::ValueType&>(var));
}

[[nodiscard]] sen_status writeVar(const sen::Var& var, uint8_t* out, size_t cap, size_t* needed)
{
  BoundedWriter writer(out, cap);
  sen::OutputStream stream(writer);
  writeValue(stream, var);

  *needed = writer.needed();
  if (writer.overflowed())
  {
    return fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for this value");
  }
  sen::c::impl::clearLastError();
  return SEN_OK;
}

[[nodiscard]] std::string typeName(const sen::Type& type)
{
  if (const auto* custom = type.asCustomType(); custom != nullptr)
  {
    return std::string(custom->getQualifiedName());
  }
  return std::string(type.getName());
}

void nameByType(const sen::Type& type, sen::Var& var);

void nameFields(const sen::StructType& type, sen::VarMap& map)
{
  if (const auto parent = type.getParent(); parent.has_value())
  {
    nameFields(*parent.value(), map);
  }
  for (const auto& field: type.getFields())
  {
    if (auto found = map.find(field.name); found != map.end())
    {
      nameByType(*field.type, found->second);
    }
  }
}

/// Names each variant's alternative by its type and each enum value by its enumerator, leaving numbers as read.
/// Sen's adaptVariant names them too, but saturates a quantity outside its range, changing its kind, and leaves a
/// variant tagged by its key when its value does not adapt.
void nameByType(const sen::Type& type, sen::Var& var)
{
  if (const auto* alias = type.asAliasType(); alias != nullptr)
  {
    nameByType(*alias->getAliasedType(), var);
  }
  else if (const auto* optional = type.asOptionalType(); optional != nullptr)
  {
    if (!var.isEmpty())
    {
      nameByType(*optional->getType(), var);
    }
  }
  else if (const auto* enumType = type.asEnumType(); enumType != nullptr)
  {
    if (const auto* enumerator = enumType->getEnumFromKey(var.getCopyAs<uint32_t>()); enumerator != nullptr)
    {
      var = enumerator->name;
    }
  }
  else if (const auto* sequence = type.asSequenceType(); sequence != nullptr)
  {
    if (auto* list = var.getIf<sen::VarList>(); list != nullptr)
    {
      for (auto& elem: *list)
      {
        nameByType(*sequence->getElementType(), elem);
      }
    }
  }
  else if (const auto* structType = type.asStructType(); structType != nullptr)
  {
    if (auto* map = var.getIf<sen::VarMap>(); map != nullptr)
    {
      nameFields(*structType, *map);
    }
  }
  else if (const auto* variant = type.asVariantType(); variant != nullptr)
  {
    const auto* keyed = var.getIf<sen::KeyedVar>();
    const auto* field = keyed != nullptr ? variant->getFieldFromKey(std::get<0>(*keyed)) : nullptr;
    if (field != nullptr && std::get<1>(*keyed) != nullptr)
    {
      sen::Var inner = *std::get<1>(*keyed);
      nameByType(*field->type, inner);
      sen::VarMap named;
      named.try_emplace("type", typeName(*field->type));
      named.try_emplace("value", std::move(inner));
      var = std::move(named);
    }
  }
}

/// Bytes read as the type, named as the header says. Throws when the bytes do not read as the type.
[[nodiscard]] sen::Var readAs(const sen::Type& type, sen::InputStream& in)
{
  sen::Var var;
  sen::impl::readFromStream(var, in, type);
  nameByType(type, var);
  return var;
}

//--------------------------------------------------------------------------------------------------------------
// An entry's detail
//--------------------------------------------------------------------------------------------------------------

void putU32(std::vector<uint8_t>& out, uint32_t value)
{
  for (uint32_t shift = 0U; shift < 32U; shift += 8U)  // NOLINT(readability-magic-numbers)
  {
    out.push_back(static_cast<uint8_t>(value >> shift));
  }
}

void putBytes(std::vector<uint8_t>& out, const uint8_t* data, std::size_t size)
{
  putU32(out, checkedCount(size));
  if (size != 0U)
  {
    out.insert(out.end(), data, data + size);  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
  }
}

void putString(std::vector<uint8_t>& out, std::string_view text)
{
  putBytes(out, reinterpret_cast<const uint8_t*>(text.data()), text.size());  // NOLINT
}

void putSpan(std::vector<uint8_t>& out, sen::Span<const uint8_t> bytes) { putBytes(out, bytes.data(), bytes.size()); }

void putSnapshot(std::vector<uint8_t>& out, RecordingState& state, const sen::db::Snapshot& snapshot)
{
  putU32(out, snapshot.getObjectId().get());
  putString(out, snapshot.getName());
  putString(out, snapshot.getSessionName());
  putString(out, snapshot.getBusName());

  const auto& classType = snapshot.getType();
  putU32(out, state.numberType(classType));

  const auto properties = classType->getProperties(sen::ClassType::SearchMode::includeParents);
  putU32(out, checkedCount(properties.size()));
  for (const auto& property: properties)
  {
    putSpan(out, snapshot.getPropertyAsBuffer(property.get()));
  }
}

//--------------------------------------------------------------------------------------------------------------
// Handles
//--------------------------------------------------------------------------------------------------------------

/// A data cursor or an annotation cursor, and the entry it is on.
struct CursorState
{
  std::optional<sen::db::DataCursor> data;
  std::optional<sen::db::AnnotationCursor> annotations;
  sen_recording_entry entry {};
  std::vector<uint8_t> detail;
  bool failed = false;
};

}  // namespace

struct sen_recording_s
{
  uint64_t tag = recordingTag;
  std::shared_ptr<RecordingState> state;
};

struct sen_recording_cursor_s
{
  uint64_t tag = cursorTag;
  std::shared_ptr<RecordingState> state;  // declared first, so it outlives the cursor's reader, which reads through it
  CursorState cursor;
};

namespace
{

[[nodiscard]] bool tagIs(const void* handle, uint64_t expected) noexcept
{
  uint64_t tag = 0U;
  std::memcpy(&tag, handle, sizeof(tag));  // the bytes, whatever the handle names
  return tag == expected;
}

[[nodiscard]] RecordingState* toState(sen_recording rec) noexcept
{
  return rec != nullptr && tagIs(rec, recordingTag) ? rec->state.get() : nullptr;
}

[[nodiscard]] sen_recording_cursor_s* toCursor(sen_recording_cursor cursor) noexcept
{
  return cursor != nullptr && tagIs(cursor, cursorTag) ? cursor : nullptr;
}

/// A new cursor's handle over a reader's cursor, sharing the recording.
template <typename Make>
[[nodiscard]] sen_status makeCursor(sen_recording rec, sen_recording_cursor* out, Make&& make)
{
  auto* opened = new sen_recording_cursor_s();  // NOLINT(cppcoreguidelines-owning-memory)
  try
  {
    opened->state = rec->state;
    {
      std::lock_guard lock(opened->state->mutex());
      const sen_status made = make(*opened->state, opened->cursor);
      if (made != SEN_OK)
      {
        delete opened;  // NOLINT(cppcoreguidelines-owning-memory)
        return made;
      }
    }
    opened->cursor.entry.size = static_cast<uint32_t>(sizeof(sen_recording_entry));
    opened->cursor.entry.kind = SEN_RECORDING_ENTRY_NONE;
    *out = opened;
    sen::c::impl::clearLastError();
    return SEN_OK;
  }
  catch (...)
  {
    delete opened;  // NOLINT(cppcoreguidelines-owning-memory)
    throw;
  }
}

/// Fills the cursor's entry and detail from the reader's current data entry.
void describeData(RecordingState& state, CursorState& cursor)
{
  const auto& current = cursor.data->get();
  auto& entry = cursor.entry;
  auto& detail = cursor.detail;
  entry.time = current.time.sinceEpoch().getNanoseconds();

  std::visit(sen::Overloaded {[&entry](const std::monostate& /*val*/) { entry.kind = SEN_RECORDING_ENTRY_NONE; },
                              [&entry](const sen::db::End& /*val*/) { entry.kind = SEN_RECORDING_ENTRY_END; },
                              [&](const sen::db::PropertyChange& val)
                              {
                                const auto* property = val.getProperty();
                                if (property == nullptr)
                                {
                                  sen::throwRuntimeError("a property change names no property of its class");
                                }
                                entry.kind = SEN_RECORDING_ENTRY_PROPERTY_CHANGE;
                                entry.object_id = val.getObjectId().get();
                                entry.member_id = property->getId().get();
                                putU32(detail, state.numberType(property->getType()));
                                putString(detail, property->getName());
                                putSpan(detail, val.getValueAsBuffer());
                              },
                              [&](const sen::db::Event& val)
                              {
                                const auto* event = val.getEvent();
                                if (event == nullptr)
                                {
                                  sen::throwRuntimeError("an event entry names no event of its class");
                                }
                                entry.kind = SEN_RECORDING_ENTRY_EVENT;
                                entry.object_id = val.getObjectId().get();
                                entry.member_id = event->getId().get();
                                putU32(detail, state.numberEvent(event));
                                putString(detail, event->getName());
                                putSpan(detail, val.getArgsAsBuffer());
                              },
                              [&](const sen::db::Keyframe& val)
                              {
                                entry.kind = SEN_RECORDING_ENTRY_KEYFRAME;
                                const auto snapshots = val.getSnapshots();
                                putU32(detail, checkedCount(snapshots.size()));
                                for (const auto& snapshot: snapshots)
                                {
                                  putSnapshot(detail, state, snapshot);
                                }
                              },
                              [&](const sen::db::Creation& val)
                              {
                                entry.kind = SEN_RECORDING_ENTRY_CREATION;
                                entry.object_id = val.getSnapshot().getObjectId().get();
                                putSnapshot(detail, state, val.getSnapshot());
                              },
                              [&entry](const sen::db::Deletion& val)
                              {
                                entry.kind = SEN_RECORDING_ENTRY_DELETION;
                                entry.object_id = val.getObjectId().get();
                              }},
             current.payload);
}

/// Fills the cursor's entry and detail from the reader's current annotation entry.
void describeAnnotation(RecordingState& state, CursorState& cursor)
{
  const auto& current = cursor.annotations->get();
  auto& entry = cursor.entry;
  entry.time = current.time.sinceEpoch().getNanoseconds();

  std::visit(sen::Overloaded {[&entry](const std::monostate& /*val*/) { entry.kind = SEN_RECORDING_ENTRY_NONE; },
                              [&entry](const sen::db::End& /*val*/) { entry.kind = SEN_RECORDING_ENTRY_END; },
                              [&](const sen::db::Annotation& val)
                              {
                                entry.kind = SEN_RECORDING_ENTRY_ANNOTATION;
                                putU32(cursor.detail, state.numberType(val.getType()));
                                putSpan(cursor.detail, val.getValueAsBuffer());
                              }},
             current.payload);
}

[[nodiscard]] bool atEnd(const CursorState& cursor) noexcept
{
  return cursor.failed || (cursor.data.has_value() && cursor.data->atEnd()) ||
         (cursor.annotations.has_value() && cursor.annotations->atEnd());
}

void clearEntry(CursorState& cursor, sen_recording_entry_kind kind) noexcept
{
  cursor.entry = sen_recording_entry {};
  cursor.entry.size = static_cast<uint32_t>(sizeof(sen_recording_entry));
  cursor.entry.kind = kind;
  cursor.detail.clear();
}

[[nodiscard]] sen::Var objectIndexes(sen::db::Input& input)
{
  sen::VarList list;
  for (const auto& def: input.getObjectIndexDefinitions())
  {
    sen::VarMap map;
    map.try_emplace("objectId", def.objectId.get());
    map.try_emplace("indexId", def.indexId);
    map.try_emplace("name", def.name);
    map.try_emplace("session", def.session);
    map.try_emplace("bus", def.bus);
    map.try_emplace("type", std::string(def.type->getQualifiedName()));
    list.emplace_back(std::move(map));
  }
  return list;
}

[[nodiscard]] sen::Var keyframeIndexes(sen::db::Input& input)
{
  sen::VarList list;
  for (const auto& index: input.getAllKeyframeIndexes())
  {
    sen::VarMap map;
    map.try_emplace("offset", index.offset);
    map.try_emplace("time", index.time);
    list.emplace_back(std::move(map));
  }
  return list;
}

/// Sen's spec of the type, read by name as Sen's Python module for recordings gives it.
[[nodiscard]] sen::Var describe(const sen::CustomType& type)
{
  auto spec = sen::kernel::makeCustomTypeSpec(&type);

  // sen.TimeStamp is a quantity whose values read as timestamps; as an alias the spec describes the value.
  if (spec.qualifiedName == "sen.TimeStamp" && std::holds_alternative<sen::kernel::QuantityTypeSpec>(spec.data))
  {
    spec.data = sen::kernel::AliasTypeSpec {"TimeStamp"};
  }

  auto var = sen::toVariant(spec);
  std::ignore =
    sen::impl::adaptVariant(*sen::MetaTypeTrait<sen::kernel::CustomTypeSpec>::meta(), var, std::nullopt, true);
  return var;
}

[[nodiscard]] sen::Var typeInfo(RecordingState& state, const sen::Type& type)
{
  sen::VarList properties;
  if (const auto* classType = type.asClassType(); classType != nullptr)
  {
    for (const auto& property: classType->getProperties(sen::ClassType::SearchMode::includeParents))
    {
      sen::VarMap map;
      map.try_emplace("name", std::string(property->getName()));
      map.try_emplace("id", property->getId().get());
      map.try_emplace("type", state.numberType(property->getType()));
      properties.emplace_back(std::move(map));
    }
  }

  sen::VarMap info;
  info.try_emplace("name", typeName(type));
  info.try_emplace("properties", std::move(properties));
  return info;
}

}  // namespace

extern "C"
{

sen_status sen_recording_open(const char* path, sen_recording* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (path == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "path and out are required");
      }
      *out = nullptr;

      const std::filesystem::path folder(path);
      std::error_code error;
      if (!std::filesystem::is_directory(folder, error))
      {
        return fail(SEN_E_NOT_FOUND, "there is no folder at " + folder.string());
      }

      auto opened = std::make_unique<sen_recording_s>();
      try
      {
        opened->state = std::make_shared<RecordingState>(folder);
      }
      catch (const std::exception& err)
      {
        return fail(SEN_E_REFUSED, std::string("not a recording Sen's db library reads: ") + err.what());
      }

      *out = opened.release();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_recording_release(sen_recording rec)
{
  return guard(
    [&]() -> sen_status
    {
      if (toState(rec) == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "that handle is not a recording");
      }
      rec->tag = 0U;
      delete rec;  // NOLINT(cppcoreguidelines-owning-memory)
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_recording_summary_get(sen_recording rec, sen_recording_summary* out)
{
  return guard(
    [&]() -> sen_status
    {
      RecordingState* state = toState(rec);
      if (state == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording and out are required");
      }
      if (out->size != sizeof(sen_recording_summary))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "out.size is not this library's sizeof(sen_recording_summary)");
      }

      std::lock_guard lock(state->mutex());
      const auto& summary = state->input().getSummary();
      const uint32_t size = out->size;
      *out = sen_recording_summary {};
      out->size = size;
      out->first_time = summary.firstTime.sinceEpoch().getNanoseconds();
      out->last_time = summary.lastTime.sinceEpoch().getNanoseconds();
      out->keyframe_count = summary.keyframeCount;
      out->object_count = summary.objectCount;
      out->type_count = summary.typeCount;
      out->annotation_count = summary.annotationCount;
      out->indexed_object_count = summary.indexedObjectCount;
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_recording_type_names(sen_recording rec, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      RecordingState* state = toState(rec);
      if (state == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording, out and needed are required");
      }
      *needed = 0U;

      std::lock_guard lock(state->mutex());
      std::vector<std::string> names;
      for (const auto& [name, type]: state->types().getAll())
      {
        names.push_back(name);
      }
      std::sort(names.begin(), names.end());

      sen::VarList list;
      list.reserve(names.size());
      for (auto& name: names)
      {
        list.emplace_back(std::move(name));
      }
      return writeVar(list, out, cap, needed);
    });
}

sen_status sen_recording_type_describe(sen_recording rec,
                                       const char* qualified_name,
                                       uint8_t* out,
                                       size_t cap,
                                       size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      RecordingState* state = toState(rec);
      if (state == nullptr || qualified_name == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording, qualified_name, out and needed are required");
      }
      *needed = 0U;

      std::lock_guard lock(state->mutex());
      const auto found = state->types().get(std::string(qualified_name));
      const sen::CustomType* custom = found.has_value() ? (*found)->asCustomType() : nullptr;
      if (custom == nullptr)
      {
        return fail(SEN_E_NOT_FOUND, "the recording holds no type of that qualified name");
      }
      return writeVar(describe(*custom), out, cap, needed);
    });
}

sen_status sen_recording_objects(sen_recording rec, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      RecordingState* state = toState(rec);
      if (state == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording, out and needed are required");
      }
      *needed = 0U;

      std::lock_guard lock(state->mutex());
      if (const sen_status read = state->readIndexes(); read != SEN_OK)
      {
        return read;
      }
      return writeVar(objectIndexes(state->input()), out, cap, needed);
    });
}

sen_status sen_recording_keyframes(sen_recording rec, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      RecordingState* state = toState(rec);
      if (state == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording, out and needed are required");
      }
      *needed = 0U;

      std::lock_guard lock(state->mutex());
      if (const sen_status read = state->readIndexes(); read != SEN_OK)
      {
        return read;
      }
      return writeVar(keyframeIndexes(state->input()), out, cap, needed);
    });
}

sen_status sen_recording_keyframe_nearest(sen_recording rec,
                                          sen_timestamp_ns time,
                                          sen_bool* found,
                                          uint64_t* offset,
                                          sen_timestamp_ns* at)
{
  return guard(
    [&]() -> sen_status
    {
      RecordingState* state = toState(rec);
      if (state == nullptr || found == nullptr || offset == nullptr || at == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording, found, offset and at are required");
      }
      *found = 0U;

      std::lock_guard lock(state->mutex());
      if (const sen_status read = state->readIndexes(); read != SEN_OK)
      {
        return read;
      }
      const auto nearest =
        state->input().getKeyframeIndex(sen::TimeStamp(sen::Duration(std::chrono::nanoseconds(time))));
      if (nearest.has_value())
      {
        *found = 1U;
        *offset = nearest->offset;
        *at = nearest->time.sinceEpoch().getNanoseconds();
      }
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_recording_cursor_begin(sen_recording rec, sen_recording_cursor* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (toState(rec) == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording and out are required");
      }
      *out = nullptr;
      return makeCursor(rec,
                        out,
                        [](RecordingState& state, CursorState& cursor)
                        {
                          cursor.data.emplace(state.input().begin());
                          return SEN_OK;
                        });
    });
}

sen_status sen_recording_cursor_keyframe(sen_recording rec, uint64_t offset, sen_recording_cursor* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (toState(rec) == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording and out are required");
      }
      *out = nullptr;
      return makeCursor(rec,
                        out,
                        [offset](RecordingState& state, CursorState& cursor)
                        {
                          if (const sen_status read = state.readIndexes(); read != SEN_OK)
                          {
                            return read;
                          }
                          for (const auto& index: state.input().getAllKeyframeIndexes())
                          {
                            if (index.offset == offset)
                            {
                              cursor.data.emplace(state.input().at(index));
                              return SEN_OK;
                            }
                          }
                          return fail(SEN_E_NOT_FOUND, "the recording indexed no keyframe at that offset");
                        });
    });
}

sen_status sen_recording_cursor_object(sen_recording rec, uint32_t index_id, sen_recording_cursor* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (toState(rec) == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording and out are required");
      }
      *out = nullptr;
      return makeCursor(rec,
                        out,
                        [index_id](RecordingState& state, CursorState& cursor)
                        {
                          if (const sen_status read = state.readIndexes(); read != SEN_OK)
                          {
                            return read;
                          }
                          for (const auto& def: state.input().getObjectIndexDefinitions())
                          {
                            if (def.indexId == index_id)
                            {
                              cursor.data.emplace(state.input().makeCursor(def));
                              return SEN_OK;
                            }
                          }
                          return fail(SEN_E_NOT_FOUND, "the recording indexed no object of that index id");
                        });
    });
}

sen_status sen_recording_cursor_annotations(sen_recording rec, sen_recording_cursor* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (toState(rec) == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording and out are required");
      }
      *out = nullptr;
      return makeCursor(rec,
                        out,
                        [](RecordingState& state, CursorState& cursor)
                        {
                          cursor.annotations.emplace(state.input().annotationsBegin());
                          return SEN_OK;
                        });
    });
}

sen_status sen_recording_cursor_advance(sen_recording_cursor cursor, sen_recording_entry* out)
{
  return guard(
    [&]() -> sen_status
    {
      auto* opened = toCursor(cursor);
      if (opened == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a cursor and out are required");
      }
      if (out->size != sizeof(sen_recording_entry))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "out.size is not this library's sizeof(sen_recording_entry)");
      }

      std::lock_guard lock(opened->state->mutex());
      auto& state = *opened->state;
      auto& current = opened->cursor;

      sen_status status = SEN_OK;
      if (!atEnd(current))
      {
        clearEntry(current, SEN_RECORDING_ENTRY_NONE);
        try
        {
          if (current.data.has_value())
          {
            ++*current.data;
            describeData(state, current);
          }
          else
          {
            ++*current.annotations;
            describeAnnotation(state, current);
          }
        }
        catch (const std::exception& err)
        {
          current.failed = true;
          clearEntry(current, SEN_RECORDING_ENTRY_END);
          status = fail(SEN_E_INTERNAL, std::string("the recording does not read on: ") + err.what());
        }
      }
      current.entry.detail_size = current.detail.size();

      const uint32_t size = out->size;
      *out = current.entry;
      out->size = size;
      if (status == SEN_OK)
      {
        sen::c::impl::clearLastError();
      }
      return status;
    });
}

sen_status sen_recording_cursor_detail(sen_recording_cursor cursor, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      auto* opened = toCursor(cursor);
      if (opened == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a cursor, out and needed are required");
      }

      std::lock_guard lock(opened->state->mutex());
      const auto& detail = opened->cursor.detail;
      *needed = detail.size();
      if (detail.size() > cap)
      {
        return fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for this entry");
      }
      if (!detail.empty())
      {
        std::memcpy(out, detail.data(), detail.size());
      }
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_recording_cursor_release(sen_recording_cursor cursor)
{
  return guard(
    [&]() -> sen_status
    {
      auto* opened = toCursor(cursor);
      if (opened == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "that handle is not a recording's cursor");
      }

      // The reader's cursor goes under the recording's lock; the recording itself can go with the handle, after it.
      {
        std::lock_guard lock(opened->state->mutex());
        opened->cursor.data.reset();
        opened->cursor.annotations.reset();
      }
      opened->tag = 0U;
      delete opened;  // NOLINT(cppcoreguidelines-owning-memory)
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_recording_type_info(sen_recording rec, uint32_t type, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      RecordingState* state = toState(rec);
      if (state == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording, out and needed are required");
      }
      *needed = 0U;

      std::lock_guard lock(state->mutex());
      const sen::Type* found = state->typeAt(type);
      if (found == nullptr)
      {
        return fail(SEN_E_NOT_FOUND, "the recording has given no type that number");
      }
      return writeVar(typeInfo(*state, *found), out, cap, needed);
    });
}

sen_status sen_recording_value(sen_recording rec,
                               uint32_t type,
                               const uint8_t* bytes,
                               size_t length,
                               uint8_t* out,
                               size_t cap,
                               size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      RecordingState* state = toState(rec);
      if (state == nullptr || (bytes == nullptr && length != 0U) || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording, the bytes, out and needed are required");
      }
      *needed = 0U;

      std::lock_guard lock(state->mutex());
      const sen::Type* found = state->typeAt(type);
      if (found == nullptr)
      {
        return fail(SEN_E_NOT_FOUND, "the recording has given no type that number");
      }

      sen::Var var;
      try
      {
        sen::InputStream in(sen::Span<const uint8_t>(bytes, length));
        var = readAs(*found, in);
        if (!in.atEnd())
        {
          return fail(SEN_E_TYPE_MISMATCH, "bytes are left over after the value of " + typeName(*found));
        }
      }
      catch (const std::exception& err)
      {
        return fail(SEN_E_TYPE_MISMATCH, "the bytes do not read as " + typeName(*found) + ": " + err.what());
      }
      return writeVar(var, out, cap, needed);
    });
}

sen_status sen_recording_event_args(sen_recording rec,
                                    uint32_t event,
                                    const uint8_t* bytes,
                                    size_t length,
                                    uint8_t* out,
                                    size_t cap,
                                    size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      RecordingState* state = toState(rec);
      if (state == nullptr || (bytes == nullptr && length != 0U) || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a recording, the bytes, out and needed are required");
      }
      *needed = 0U;

      std::lock_guard lock(state->mutex());
      const sen::Event* found = state->eventAt(event);
      if (found == nullptr)
      {
        return fail(SEN_E_NOT_FOUND, "the recording has given no event that number");
      }

      sen::VarList args;
      try
      {
        sen::InputStream in(sen::Span<const uint8_t>(bytes, length));
        for (const auto& arg: found->getArgs())
        {
          args.push_back(readAs(*arg.type, in));
        }
        if (!in.atEnd())
        {
          return fail(SEN_E_TYPE_MISMATCH,
                      "bytes are left over after the arguments of " + std::string(found->getName()));
        }
      }
      catch (const std::exception& err)
      {
        return fail(SEN_E_TYPE_MISMATCH,
                    "the bytes do not read as the arguments of " + std::string(found->getName()) + ": " + err.what());
      }
      return writeVar(args, out, cap, needed);
    });
}

}  // extern "C"
