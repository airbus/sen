// === objects.cpp =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// implementation
#include "bounded_writer.h"
#include "counts.h"
#include "handles.h"
#include "held_handles.h"
#include "last_error.h"
#include "objects.h"
#include "owned.h"

// sen
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/kernel/component_api.h"

// generated
#include "stl/sen/kernel/basic_types.stl.h"

// std
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace sen::c::impl
{

ObjectRecord::~ObjectRecord()
{
  if (detached_.load())
  {
    counts().detachedHandles.fetch_sub(1U);
  }
}

sen_status ObjectRecord::checkRunnerEntry() const
{
  if (detached_.load())
  {
    return fail(SEN_E_DETACHED, "the object's component has been released");
  }
  if (const sen_status checked = owner_->checkRunnerEntry(); checked != SEN_OK)
  {
    return checked;
  }
  if (owned_ != nullptr && owned_->removed)
  {
    return fail(SEN_E_DETACHED, "the object was removed from its source");
  }
  if (gone_ && references_.load() == 0U)
  {
    return fail(SEN_E_DETACHED, "the object has left the subscription's set");
  }
  return SEN_OK;
}

void ObjectRecord::dropOwner()
{
  if (owners_.fetch_sub(1U) != 1U)
  {
    return;
  }
  if (detached_.load())
  {
    delete this;  // NOLINT(cppcoreguidelines-owning-memory): a detached handle, nothing of Sen's inside
    return;
  }
  if (!holdsObject() || owner_->isOnRunnerThread())
  {
    owner_->forgetKept(this);
    delete this;  // NOLINT(cppcoreguidelines-owning-memory)
    return;
  }
  owner_->retireOffRunner(this);
}

bool ObjectRecord::tryHold() noexcept
{
  uint32_t owners = owners_.load();
  do
  {
    if (owners == 0U)
    {
      return false;
    }
  } while (!owners_.compare_exchange_weak(owners, owners + 1U));
  return true;
}

void ObjectRecord::takeReference() noexcept
{
  references_.fetch_add(1U);
  owners_.fetch_add(1U);
}

void ObjectRecord::dropReference()
{
  references_.fetch_sub(1U);
  dropOwner();
}

void ObjectRecord::takeBindingReference() noexcept
{
  bindingReferences_.fetch_add(1U);
  takeReference();
}

bool ObjectRecord::dropBindingReference()
{
  uint32_t taken = bindingReferences_.load();
  do
  {
    if (taken == 0U)
    {
      return false;
    }
  } while (!bindingReferences_.compare_exchange_weak(taken, taken - 1U));
  dropReference();
  return true;
}

void ObjectRecord::detach() noexcept
{
  object_.reset();
  owned_ = nullptr;
  // Counted before the flag shows: a thread that sees the flag may free the record, and its destructor subtracts.
  if (!detached_.load())
  {
    counts().detachedHandles.fetch_add(1U);
    detached_.store(true);
  }
}

}  // namespace sen::c::impl

namespace
{

using sen::c::impl::fail;
using sen::c::impl::guard;
using sen::c::impl::ObjectRecord;

/// Every entry that takes an object handle starts the same way: the handle and its out, then the record's check.
[[nodiscard]] sen_status enterObject(sen_object obj, const void* out, ObjectRecord** record)
{
  if (obj == nullptr || out == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "obj and the out parameter are required");
  }
  *record = sen::c::impl::toObjectRecord(obj);
  return (*record)->checkRunnerEntry();
}

/// A NUL-terminated string into the caller's buffer, or the size it needs.
[[nodiscard]] sen_status writeString(std::string_view text, char* out, size_t cap, size_t* needed)
{
  if (needed == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "needed is required");
  }
  *needed = text.size() + 1U;
  if (cap < *needed)
  {
    return fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for this string");
  }
  std::memcpy(out, text.data(), text.size());
  out[text.size()] = '\0';
  sen::c::impl::clearLastError();
  return SEN_OK;
}

}  // namespace

extern "C"
{

sen_status sen_object_id_of(sen_object obj, sen_object_id* out)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectRecord* record = nullptr;
      if (const sen_status checked = enterObject(obj, out, &record); checked != SEN_OK)
      {
        return checked;
      }
      *out = record->object().getId().get();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_object_name(sen_object obj, char* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectRecord* record = nullptr;
      if (const sen_status checked = enterObject(obj, out, &record); checked != SEN_OK)
      {
        return checked;
      }
      return writeString(record->object().getName(), out, cap, needed);
    });
}

sen_status sen_object_class_id(sen_object obj, uint32_t* out)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectRecord* record = nullptr;
      if (const sen_status checked = enterObject(obj, out, &record); checked != SEN_OK)
      {
        return checked;
      }
      *out = record->object().getClass()->getId().get();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_object_class_name(sen_object obj, char* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectRecord* record = nullptr;
      if (const sen_status checked = enterObject(obj, out, &record); checked != SEN_OK)
      {
        return checked;
      }
      return writeString(record->object().getClass()->getQualifiedName(), out, cap, needed);
    });
}

sen_status sen_object_last_commit(sen_object obj, sen_timestamp_ns* out)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectRecord* record = nullptr;
      if (const sen_status checked = enterObject(obj, out, &record); checked != SEN_OK)
      {
        return checked;
      }
      *out = record->object().getLastCommitTime().sinceEpoch().getNanoseconds();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_object_owner_info(sen_object obj, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectRecord* record = nullptr;
      if (const sen_status checked = enterObject(obj, out, &record); checked != SEN_OK)
      {
        return checked;
      }
      if (needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "needed is required");
      }

      // Sen answers a null pointer for an object owned in this process. That is a fact about the object,
      // and NOT_FOUND carries it; nothing is written.
      sen::kernel::KernelApi* api = record->owner().kernelApi();
      if (api == nullptr)
      {
        return fail(SEN_E_STATE, "an object a pipeline built reads this from its registered hook on");
      }
      const sen::kernel::ProcessInfo* owner = api->fetchOwnerInfo(&record->object());
      if (owner == nullptr)
      {
        *needed = 0U;
        return fail(SEN_E_NOT_FOUND, "the object is owned in this process");
      }

      sen::c::impl::BoundedWriter writer(out, cap);
      sen::OutputStream stream(writer);
      sen::SerializationTraits<sen::kernel::ProcessInfo>::write(stream, *owner);

      *needed = writer.needed();
      if (writer.overflowed())
      {
        return fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for the owning process");
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_object_take_ref(sen_object obj, sen_object* kept_out)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectRecord* record = nullptr;
      if (const sen_status checked = enterObject(obj, kept_out, &record); checked != SEN_OK)
      {
        return checked;
      }
      if (record->owned() != nullptr)
      {
        return fail(SEN_E_UNSUPPORTED, "an owned object is held by its own handle until sen_owned_release");
      }
      record->takeBindingReference();
      record->owner().heldHandles().rememberKept(record);
      *kept_out = obj;
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_object_release(sen_object obj)
{
  return guard(
    [&]() -> sen_status
    {
      if (obj == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "obj is required");
      }
      // A registration's reference is the registration's to drop: only one the binding took is dropped here.
      if (!sen::c::impl::toObjectRecord(obj)->dropBindingReference())
      {
        return fail(SEN_E_STATE,
                    "the handle holds no reference taken with sen_object_take_ref: a borrow, or an owned "
                    "object's handle, is not released here");
      }
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_object_get(sen_object obj, uint32_t property_id, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      if (obj == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "obj, out and needed are required");
      }
      *needed = 0U;

      auto* record = sen::c::impl::toObjectRecord(obj);
      if (const sen_status checked = record->checkRunnerEntry(); checked != SEN_OK)
      {
        return checked;
      }

      // Checked against the object's class first: the generated getter answers an unknown id with an
      // empty value, not a refusal.
      const sen::Object& object = record->object();
      const sen::ConstTypeHandle<sen::ClassType> klass = object.getClass();
      const sen::Property* prop = klass->searchPropertyById(sen::MemberHash {property_id});
      if (prop == nullptr)
      {
        return fail(SEN_E_NO_SUCH_MEMBER, "the object's class declares no property with that id");
      }

      sen::c::impl::BoundedWriter writer(out, cap);
      sen::OutputStream stream(writer);

      // One block: the id, a size slot patched once the value's length is known, then the value.
      stream.writeUInt32(property_id);
      const size_t sizeSlot = writer.written();
      stream.writeUInt32(0U);
      const size_t valueStart = writer.written();
      sen::impl::writeToStream(object.getPropertyUntyped(prop), stream, *prop->getType());
      writer.patchUInt32(sizeSlot, static_cast<uint32_t>(writer.written() - valueStart));

      *needed = writer.needed();
      if (writer.overflowed())
      {
        return fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for this property's block");
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
