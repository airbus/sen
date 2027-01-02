// === replayed_object.cpp =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "replayed_object.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/detail/serialization_traits.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/lang/vm.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/time_types.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_visitor.h"
#include "sen/core/meta/var.h"
#include "sen/core/meta/variant_type.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/detail/event_buffer.h"
#include "sen/core/obj/detail/native_object_impl.h"
#include "sen/core/obj/native_object.h"
#include "sen/core/obj/object.h"
#include "sen/db/event.h"
#include "sen/db/property_change.h"
#include "sen/db/snapshot.h"

// std
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::components::replayer
{

//--------------------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------------------

namespace
{

// memcpy is undefined with a null pointer even for a zero-length copy, and an
// empty span carries one. A function rather than a guard at each site: a
// destination like writer.advance() must still run when there is nothing to copy.
void copyBytes(void* destination, const void* source, const size_t size)
{
  if (size != 0U)
  {
    std::memcpy(destination, source, size);
  }
}

/// Throws if a path of field indexes ends at a struct or a variant, or names no field of one. As in a live object,
/// indexes past a single value are ignored.
class FieldPathVisitor: public TypeVisitor
{
public:
  SEN_NOCOPY_NOMOVE(FieldPathVisitor)

public:
  explicit FieldPathVisitor(Span<uint16_t> path): path_(std::move(path)) {}

  ~FieldPathVisitor() override = default;

public:
  void apply(const Type& type) override
  {
    std::string err;
    err.append("trying to extract fields from the non-native type ");
    err.append(type.getName());
    throwRuntimeError(err);
  }

  void apply(const NativeType& /*type*/) override {}

  void apply(const EnumType& /*type*/) override {}

  void apply(const QuantityType& /*type*/) override {}

  void apply(const StructType& type) override { enterField(type); }

  void apply(const VariantType& type) override { enterField(type); }

  void apply(const AliasType& type) override { type.getAliasedType()->accept(*this); }

  void apply(const OptionalType& type) override { type.getType()->accept(*this); }

private:
  template <typename T>
  void enterField(const T& type)
  {
    const auto& fields = type.getFields();
    if (path_.empty() || path_[0] >= fields.size())
    {
      std::string err;
      err.append("the query names no field of ");
      err.append(type.getQualifiedName());
      throwRuntimeError(err);
    }

    const auto& field = fields[path_[0]];
    path_ = path_.subspan(1U);
    field.type->accept(*this);
  }

private:
  Span<uint16_t> path_;
};

/// Reads the value that a checked path of field indexes leads to. As in a live object, a property's enumeration is read
/// as its name, and a field's as its number.
class FieldGetterVisitor: public TypeVisitor
{
public:
  SEN_NOCOPY_NOMOVE(FieldGetterVisitor)

public:
  FieldGetterVisitor(Var value, Span<uint16_t> fields, bool isField = false)
    : value_(std::move(value)), fields_(std::move(fields)), isField_(isField)
  {
  }

  ~FieldGetterVisitor() override = default;

  [[nodiscard]] lang::Value&& takeResult() { return std::move(result_); }

public:
  void apply(const Type& type) override
  {
    std::string err;
    err.append("trying to extract fields from the non-native type ");
    err.append(type.getName());
    throwRuntimeError(err);
  }

  void apply(const EnumType& type) override
  {
    const auto* enumerator = value_.holds<std::string>() ? type.getEnumFromName(value_.get<std::string>())
                                                         : type.getEnumFromKey(value_.getCopyAs<uint32_t>());
    if (enumerator == nullptr)
    {
      result_ = lang::VariantAccessError {};
    }
    else if (isField_)
    {
      result_ = enumerator->key;
    }
    else
    {
      result_ = enumerator->name;
    }
  }

  void apply(const BoolType& /*type*/) override { result_ = value_.get<bool>(); }

  void apply(const UInt8Type& /*type*/) override { result_ = value_.getCopyAs<uint8_t>(); }

  void apply(const Int16Type& /*type*/) override { result_ = value_.getCopyAs<int16_t>(); }

  void apply(const UInt16Type& /*type*/) override { result_ = value_.getCopyAs<uint16_t>(); }

  void apply(const Int32Type& /*type*/) override { result_ = value_.getCopyAs<int32_t>(); }

  void apply(const UInt32Type& /*type*/) override { result_ = value_.getCopyAs<uint32_t>(); }

  void apply(const Int64Type& /*type*/) override { result_ = value_.getCopyAs<int64_t>(); }

  void apply(const UInt64Type& /*type*/) override { result_ = value_.getCopyAs<uint64_t>(); }

  void apply(const Float32Type& /*type*/) override { result_ = value_.getCopyAs<float32_t>(); }

  void apply(const Float64Type& /*type*/) override { result_ = value_.getCopyAs<float64_t>(); }

  void apply(const DurationType& /*type*/) override { result_ = value_.getCopyAs<Duration>().toSeconds(); }

  void apply(const TimestampType& /*type*/) override
  {
    result_ = value_.getCopyAs<TimeStamp>().sinceEpoch().getNanoseconds();
  }

  void apply(const StringType& /*type*/) override { result_ = value_.getCopyAs<std::string>(); }

  void apply(const StructType& type) override
  {
    const auto& field = type.getFields()[fields_[0]];
    FieldGetterVisitor visitor(value_.get<VarMap>().at(field.name), fields_.subspan(1U), true);
    field.type->accept(visitor);
    result_ = visitor.takeResult();
  }

  void apply(const VariantType& type) override
  {
    const auto& field = type.getFields()[fields_[0]];
    const auto& [key, held] = value_.get<KeyedVar>();
    if (key != field.key)
    {
      result_ = lang::VariantAccessError {};
      return;
    }

    FieldGetterVisitor visitor(*held, fields_.subspan(1U), true);
    field.type->accept(visitor);
    result_ = visitor.takeResult();
  }

  void apply(const QuantityType& type) override
  {
    FieldGetterVisitor visitor(std::move(value_), fields_, isField_);
    type.getElementType()->accept(visitor);
    result_ = visitor.takeResult();
  }

  void apply(const AliasType& type) override
  {
    FieldGetterVisitor visitor(std::move(value_), fields_, isField_);
    type.getAliasedType()->accept(visitor);
    result_ = visitor.takeResult();
  }

  void apply(const OptionalType& type) override
  {
    if (value_.isEmpty())
    {
      result_ = lang::VariantAccessError {};
      return;
    }

    FieldGetterVisitor visitor(std::move(value_), fields_, isField_);
    type.getType()->accept(visitor);
    result_ = visitor.takeResult();
  }

private:
  Var value_;
  lang::Value result_;
  Span<uint16_t> fields_;
  bool isField_;
};

}  // namespace

//--------------------------------------------------------------------------------------------------------------
// ReplayedObject
//--------------------------------------------------------------------------------------------------------------

ReplayedObject::ReplayedObject(const db::Snapshot& snapshot, TimeStamp timeStamp)
  : NativeObject(snapshot.getName())
  , originalId_(snapshot.getObjectId())
  , meta_(snapshot.getType())
  , lastCommitTime_(std::move(timeStamp))
  , allProps_(meta_->getProperties(ClassType::SearchMode::includeParents))
{
  for (const auto& prop: allProps_)
  {
    timeCache_.try_emplace(prop->getId(), timeStamp);
    flags_.try_emplace(prop->getId());

    // create the buffer
    auto [iter, success] = bufferCache_.try_emplace(prop->getId());

    // store the data
    auto span = snapshot.getPropertyAsBuffer(prop.get());
    if (!span.empty())
    {
      iter->second.resize(span.size());
      copyBytes(iter->second.data(), span.data(), span.size());
    }
  }

  changedProperties_.reserve(allProps_.size());
}

ReplayedObject::~ReplayedObject() = default;

const PropertyList& ReplayedObject::getAllProps() const noexcept { return allProps_; }

TimeStamp ReplayedObject::getLastCommitTime() const noexcept { return lastCommitTime_; }

ConstTypeHandle<ClassType> ReplayedObject::getClass() const noexcept { return meta_; }

TimeStamp ReplayedObject::getPropertyLastTime(const Property* property) const
{
  if (auto itr = timeCache_.find(property->getId()); itr != timeCache_.end())
  {
    return itr->second;
  }
  return lastCommitTime_;
}

void ReplayedObject::senImplRemoveTypedConnection(ConnId id)
{
  std::ignore = id;
  throw std::logic_error("calling senImplRemoveTypedConnection on a ReplayedObject");
}

Var ReplayedObject::senImplGetPropertyImpl(MemberHash propertyId) const
{
  auto itr = bufferCache_.find(propertyId);
  if (itr == bufferCache_.end() || itr->second.empty())
  {
    return Var {};
  }

  const auto* prop = meta_->searchPropertyById(propertyId);
  if (!prop)
  {
    return Var {};
  }

  Var result;
  InputStream in(itr->second);
  ::sen::impl::readFromStream(result, in, *prop->getType());
  return result;
}

uint32_t ReplayedObject::senImplComputeMaxReliableSerializedPropertySizeImpl() const
{
  uint32_t maxSize = 0U;

  for (const auto& prop: allProps_)
  {
    const auto category = prop->getCategory();
    if (category == PropertyCategory::dynamicRO || category == PropertyCategory::dynamicRW)
    {
      auto itr = bufferCache_.find(prop->getId());
      if (itr != bufferCache_.end())
      {
        maxSize = std::max(maxSize, static_cast<uint32_t>(itr->second.size()));
      }
    }
  }

  return maxSize;
}

void ReplayedObject::senImplCommitImpl(TimeStamp time)
{
  // we ignore the 'real' time, but use the one set by the replay
  std::ignore = time;
  dropCommittedChanges();

  if (!changedProperties_.empty())
  {
    for (const auto& [propId, propData]: changedProperties_)
    {
      bufferCache_[propId->getId()] = propData->buffer;
      timeCache_[propId->getId()] = propData->time;

      auto& flags = flags_[propId->getId()];
      std::ignore = flags.advanceNext();
      flags.advanceCurrent();
    }
    changesCommitted_ = true;

    // replayed changes are set without createWriterLock
    senImplNoteNextValueSet();
  }
}

void ReplayedObject::dropCommittedChanges()
{
  if (!changesCommitted_)
  {
    return;
  }

  for (const auto& [prop, change]: changedProperties_)
  {
    flags_[prop->getId()].advanceCurrent();
  }
  changedProperties_.clear();
  changesCommitted_ = false;
}

void ReplayedObject::flushPendingChanges(TimeStamp entryTime)
{
  // a seek flushes more than once before the commit
  dropCommittedChanges();
  for (const auto& change: pendingChanges_)
  {
    change();
  }
  lastCommitTime_ = entryTime;
  pendingChanges_.clear();
}

void ReplayedObject::inject(TimeStamp entryTime, const db::PropertyChange& propertyChange)
{
  pendingChanges_.emplace_back(
    [this, entryTime, propertyChange]()
    {
      auto changeData = std::make_unique<ChangedPropertyData>();
      auto span = propertyChange.getValueAsBuffer();

      // save the time, var, and buffer
      changeData->time = entryTime;
      changeData->buffer.resize(span.size());
      copyBytes(changeData->buffer.data(), span.data(), span.size());

      changedProperties_[propertyChange.getProperty()] = std::move(changeData);
      senImplEventEmitted(propertyChange.getProperty()->getId(), {}, EventInfo {entryTime});
    });
}

void ReplayedObject::inject(TimeStamp entryTime, const db::Event& event)
{
  pendingChanges_.emplace_back(
    [this, entryTime, event]()
    {
      auto bufferPtr = std::make_shared<std::vector<uint8_t>>();
      {
        auto span = event.getArgsAsBuffer();
        bufferPtr->resize(span.size());
        copyBytes(bufferPtr->data(), span.data(), span.size());
      }

      // The queue is the runner's and is drained at the start of the next cycle, while a replay
      // removes objects within this one: an entity's last event and its departure arrive in the
      // same slice. The weak handle keeps the work from reaching an object that has gone.
      addWorkToQueue(
        [entryTime, ev = event.getEvent(), buffer = std::move(bufferPtr), us = weak_from_this(), this]()
        {
          const auto ourselves = us.lock();
          if (!ourselves)
          {
            return;
          }

          const auto serializedSize = static_cast<uint32_t>(buffer->size());

          getOutputEventQueue()->push({ev->getId(),
                                       entryTime,
                                       [buf = buffer](OutputStream& out)
                                       { copyBytes(out.getWriter().advance(buf->size()), buf->data(), buf->size()); },
                                       getId(),
                                       ev->getTransportMode(),
                                       serializedSize});

          senImplEventEmitted(
            ev->getId(),
            [buf = buffer, ev]() -> std::vector<Var>
            {
              std::vector<Var> args;
              if (const auto& eventArgs = ev->getArgs(); !eventArgs.empty())
              {
                args.reserve(eventArgs.size());
                InputStream in(*buf);
                for (const auto& arg: eventArgs)
                {
                  ::sen::impl::readFromStream(args.emplace_back(), in, *arg.type);
                }
              }
              return args;
            },
            EventInfo {entryTime});
        },
        impl::cannotBeDropped(event.getEvent()->getTransportMode()));
    });
}

void ReplayedObject::inject(TimeStamp entryTime, const db::Snapshot& snapshot)
{
  pendingChanges_.emplace_back(
    [this, entryTime, snapshot]()
    {
      for (const auto& prop: allProps_)
      {
        auto span = snapshot.getPropertyAsBuffer(prop.get());

        const auto& currentBuffer = bufferCache_.find(prop->getId())->second;

        // check if the property has changed, and store the change if needed
        if (currentBuffer.size() != span.size() ||
            (!span.empty() && std::memcmp(currentBuffer.data(), span.data(), span.size()) != 0))
        {
          auto itr = changedProperties_.find(prop.get());
          if (itr == changedProperties_.end())
          {
            auto [pos, done] = changedProperties_.insert({prop.get(), std::make_unique<ChangedPropertyData>()});
            itr = pos;
          }

          // copy the buffer
          itr->second->buffer.resize(span.size());
          copyBytes(itr->second->buffer.data(), span.data(), span.size());

          itr->second->time = entryTime;
        }
        else
        {
          // the snapshot undoes a change that is not committed yet
          changedProperties_.erase(prop.get());
        }
      }

      lastCommitTime_ = entryTime;
    });
}

void ReplayedObject::senImplWriteChangedPropertiesToStream(OutputStream& confirmed,
                                                           impl::BufferProvider uni,
                                                           impl::BufferProvider multi)
{
  for (const auto& [prop, change]: changedProperties_)
  {
    switch (prop->getTransportMode())
    {
      case TransportMode::unicast:
        writePropertyToStream(uni, prop, change->buffer);
        break;

      case TransportMode::multicast:
        writePropertyToStream(multi, prop, change->buffer);
        break;

      case TransportMode::confirmed:
        writePropertyToStream(confirmed, prop, change->buffer);
        break;
    }
  }
}

void ReplayedObject::senImplWriteAllPropertiesToStream(OutputStream& out) const
{
  for (const auto& prop: allProps_)
  {
    auto itr = bufferCache_.find(prop->getId());
    if (itr != bufferCache_.end())
    {
      writePropertyToStream(out, prop.get(), itr->second);
    }
  }
}

void ReplayedObject::senImplWriteStaticPropertiesToStream(OutputStream& out) const
{
  for (const auto& prop: allProps_)
  {
    if (const auto category = prop->getCategory();
        category == PropertyCategory::staticRO || category == PropertyCategory::staticRW)
    {
      if (const auto itr = bufferCache_.find(prop->getId()); itr != bufferCache_.end())
      {
        writePropertyToStream(out, prop.get(), itr->second);
      }
    }
  }
}

void ReplayedObject::senImplWriteDynamicPropertiesToStream(OutputStream& out) const
{
  for (const auto& prop: allProps_)
  {
    if (const auto category = prop->getCategory();
        category == PropertyCategory::dynamicRO || category == PropertyCategory::dynamicRW)
    {
      if (const auto itr = bufferCache_.find(prop->getId()); itr != bufferCache_.end())
      {
        writePropertyToStream(out, prop.get(), itr->second);
      }
    }
  }
}

void ReplayedObject::writePropertyToStream(impl::BufferProvider& provider,
                                           const Property* property,
                                           const std::vector<uint8_t>& valueBuffer) const
{
  const auto id = property->getId().get();
  const auto valueSize = static_cast<uint32_t>(valueBuffer.size());

  auto writer = provider(impl::getSerializedSize(id) + impl::getSerializedSize(valueSize) + valueSize);
  OutputStream out(writer);
  out.writeUInt32(id);
  out.writeUInt32(valueSize);
  copyBytes(out.getWriter().advance(valueSize), valueBuffer.data(), valueBuffer.size());
}

void ReplayedObject::writePropertyToStream(OutputStream& out,
                                           const Property* property,
                                           const std::vector<uint8_t>& valueBuffer) const
{
  out.writeUInt32(property->getId().get());
  out.writeUInt32(static_cast<uint32_t>(valueBuffer.size()));
  copyBytes(out.getWriter().advance(valueBuffer.size()), valueBuffer.data(), valueBuffer.size());
}

void ReplayedObject::senImplStreamCall(MemberHash methodId, InputStream& in, StreamCallForwarder&& func)
{
  std::ignore = in;

  // only support calls to getter methods
  for (const auto& prop: allProps_)
  {
    if (prop->getGetterMethod().getId() == methodId)
    {
      func([this, prop](OutputStream& out)
           { writePropertyToStream(out, prop.get(), bufferCache_.find(prop->getId())->second); });
      return;
    }
  }

  std::string err;
  err.append("object ");
  err.append(getName());
  err.append(" is being replayed. Methods cannot be called");
  throwRuntimeError(err);
}

void ReplayedObject::senImplVariantCall(MemberHash methodId, const VarList& args, VariantCallForwarder&& func)
{
  std::ignore = args;

  // only support calls to getter methods
  for (const auto& prop: allProps_)
  {
    if (prop->getGetterMethod().getId() == methodId)
    {
      func([this, prop](Var& ret) { ret = getPropertyUntyped(prop.get()); });
      return;
    }
  }

  std::string err;
  err.append("object ");
  err.append(getName());
  err.append(" is being replayed. Methods cannot be called");
  throwRuntimeError(err);
}

impl::FieldValueGetter ReplayedObject::senImplGetFieldValueGetter(MemberHash propertyId, Span<uint16_t> fields) const
{
  const auto* prop = meta_->searchPropertyById(propertyId);
  if (!prop)
  {
    std::string err;
    err.append("property with id ");
    err.append(std::to_string(propertyId.get()));
    err.append(" not found in object ");
    err.append(getName());
    err.append(" of class ");
    err.append(meta_->getQualifiedName());
    throwRuntimeError(err);
  }

  auto bufItr = bufferCache_.find(propertyId);
  if (bufItr == bufferCache_.end())
  {
    std::string err;
    err.append("no buffer found for property with id ");
    err.append(std::to_string(propertyId.get()));
    err.append(" in object ");
    err.append(getName());
    throwRuntimeError(err);
  }

  FieldPathVisitor pathCheck(fields);
  prop->getType()->accept(pathCheck);

  auto read = [prop,
               buffer = &bufItr->second,
               path = std::vector<uint16_t>(fields.begin(), fields.end())]() mutable -> lang::Value
  {
    // the recording holds no value yet
    if (buffer->empty())
    {
      return lang::VariantAccessError {};
    }

    Var value;
    InputStream in(*buffer);
    ::sen::impl::readFromStream(value, in, *prop->getType());

    FieldGetterVisitor visitor(std::move(value), path);
    prop->getType()->accept(visitor);
    return visitor.takeResult();
  };

  return {std::move(read), &flags_.at(propertyId)};
}

Var ReplayedObject::senImplGetNextPropertyUntyped(::sen::MemberHash propertyId) const
{
  std::ignore = propertyId;

  std::string err;
  err.append("object ");
  err.append(getName());
  err.append(" is being replayed. Getters for next property values cannot be called");
  throwRuntimeError(err);
}

void ReplayedObject::senImplSetNextPropertyUntyped(::sen::MemberHash propertyId, const Var& value)
{
  std::ignore = propertyId;
  std::ignore = value;

  std::string err;
  err.append("object ");
  err.append(getName());
  err.append(" is being replayed. Setters cannot be called");
  throwRuntimeError(err);
}

void ReplayedObject::invokeAllPropertyCallbacks()
{
  // no code needed - replayed objects are internal to the replayer, and this functionality is not needed
}

}  // namespace sen::components::replayer
