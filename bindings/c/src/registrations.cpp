// === registrations.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "registrations.h"

#include "objects.h"
#include "sen/c/sen.h"

// implementation
#include "counts.h"
#include "handles.h"
#include "held_handles.h"
#include "last_error.h"
#include "owned.h"
#include "packages.h"

// sen
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/callable.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/kernel/component_api.h"

// std
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <utility>
#include <vector>

namespace sen::c::impl
{

RegistrationRecord::RegistrationRecord(ObjectOwner& owner,
                                       ObjectRecord& object,
                                       void* user,
                                       sen_free_fn userFree) noexcept
  : owner_(&owner), object_(&object), user_(user), userFree_(userFree)
{
  object_->takeReference();
  holdUser(userFree_);
}

RegistrationRecord::~RegistrationRecord()
{
  release();
  if (detached_.load())
  {
    counts().detachedHandles.fetch_sub(1U);
  }
}

void RegistrationRecord::disownUser() noexcept
{
  if (userFree_ != nullptr)
  {
    userFree_ = nullptr;
    counts().heldUsers.fetch_sub(1U);
  }
}

void RegistrationRecord::markDetached() noexcept
{
  if (!detached_.exchange(true))
  {
    counts().detachedHandles.fetch_add(1U);
  }
}

void RegistrationRecord::deliverEvent(const uint8_t* args, size_t len, sen_timestamp_ns time)
{
  if (released_ || onEvent_ == nullptr)
  {
    return;
  }
  delivering_ = true;
  clearLastError();
  const RunnerMark mark(owner().kind() == OwnerKind::pipelineObject);
  onEvent_(user_, object_->handle(), args, len, time);
  delivering_ = false;
}

void RegistrationRecord::deliverChange(const uint8_t* block, size_t len, sen_timestamp_ns time)
{
  if (released_ || onChanged_ == nullptr)
  {
    return;
  }
  delivering_ = true;
  clearLastError();
  const RunnerMark mark(owner().kind() == OwnerKind::pipelineObject);
  onChanged_(user_, object_->handle(), block, len, time);
  delivering_ = false;
}

void RegistrationRecord::release()
{
  if (released_)
  {
    return;
  }
  released_ = true;
  guard_ = sen::ConnectionGuard {};  // Sen removes and invalidates the callback here
  freeUserOnce(userFree_, user_);
  ObjectRecord* object = object_;
  object_ = nullptr;
  object->dropReference();
}

}  // namespace sen::c::impl

//--------------------------------------------------------------------------------------------------------------
// The entries
//--------------------------------------------------------------------------------------------------------------

namespace
{

using sen::c::impl::fail;
using sen::c::impl::guard;
using sen::c::impl::ObjectOwner;
using sen::c::impl::ObjectRecord;
using sen::c::impl::RegistrationRecord;

/// Gives a registration's user back to the binding when the entry fails before the registration is kept (see
/// sen_free_fn in sen.h); a kept registration has been moved out of the pointer it watches.
class DisownOnFailure final
{
public:
  explicit DisownOnFailure(const std::unique_ptr<RegistrationRecord>& made) noexcept: made_(made) {}
  ~DisownOnFailure()
  {
    if (made_ != nullptr)
    {
      made_->disownUser();
    }
  }
  DisownOnFailure(const DisownOnFailure&) = delete;
  DisownOnFailure(DisownOnFailure&&) = delete;
  DisownOnFailure& operator=(const DisownOnFailure&) = delete;
  DisownOnFailure& operator=(DisownOnFailure&&) = delete;

private:
  const std::unique_ptr<RegistrationRecord>& made_;
};

/// Every entry that registers starts the same way: the handle and its out, then the record's and the owner's checks.
[[nodiscard]] sen_status enterRegistration(sen_object obj, const void* out, ObjectRecord** record)
{
  if (obj == nullptr || out == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "obj and out are required");
  }
  *record = sen::c::impl::toObjectRecord(obj);
  if (const sen_status checked = (*record)->checkRunnerEntry(); checked != SEN_OK)
  {
    return checked;
  }
  if (const sen_status made = (*record)->owner().checkMaker(); made != SEN_OK)
  {
    return made;
  }
  if ((*record)->owner().heldHandles().isReleasing())
  {
    return fail(SEN_E_STATE, "the host is releasing what it holds, and registers nothing more");
  }
  if (sen::c::impl::insideAccepts())
  {
    return fail(SEN_E_STATE, "nothing is staged, called, subscribed or published from inside an accepts hook");
  }
  return SEN_OK;
}

using sen::c::impl::GluePath;
using sen::c::impl::LinkedClass;

/// The glue an event's registration goes through, chosen as a call's is (see nearestLinked). nullptr registers by name.
[[nodiscard]] const LinkedClass* typedEventOf(ObjectRecord& record, const sen::Event& event)
{
  return record.owner().linkedPaths().find(record.object().getClass(), event.getId().get(), GluePath::event);
}

/// The same for a property's changes, which Sen's generated interface registers for a dynamic property only.
[[nodiscard]] const LinkedClass* typedChangeOf(ObjectRecord& record, const sen::Property& property)
{
  const auto category = property.getCategory();
  if (category != sen::PropertyCategory::dynamicRW && category != sen::PropertyCategory::dynamicRO)
  {
    return nullptr;
  }
  return record.owner().linkedPaths().find(record.object().getClass(), property.getId().get(), GluePath::change);
}

}  // namespace

extern "C"
{

sen_status sen_object_on_event(sen_object obj,
                               uint32_t event_id,
                               sen_event_fn on_event,
                               void* user,
                               sen_free_fn user_free,
                               sen_registration* out)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectRecord* record = nullptr;
      if (const sen_status checked = enterRegistration(obj, out, &record); checked != SEN_OK)
      {
        return checked;
      }
      *out = nullptr;

      const sen::Event* event = record->object().getClass()->searchEventById(sen::MemberHash {event_id});
      if (event == nullptr)
      {
        return fail(SEN_E_NO_SUCH_MEMBER, "the object's class declares no event with that id");
      }

      ObjectOwner& owner = record->owner();
      auto made = std::make_unique<RegistrationRecord>(owner, *record, user, user_free);
      const DisownOnFailure disown(made);
      RegistrationRecord* registration = made.get();
      registration->setEvent(on_event);

      // The object is const to this library; registering changes nothing of the proxy's state.
      auto& object = const_cast<sen::Object&>(record->object());  // NOLINT(cppcoreguidelines-pro-type-const-cast)
      if (const LinkedClass* linked = typedEventOf(*record, *event); linked != nullptr)
      {
        registration->keepGuard(
          linked->onEvent(object,
                          event_id,
                          owner.kernelApi()->getWorkQueue(),
                          [registration](const uint8_t* bytes, size_t length, sen::TimeStamp time)
                          { registration->deliverEvent(bytes, length, time.sinceEpoch().getNanoseconds()); }));
        *out = owner.heldHandles().addRegistration(std::move(made)).handle();
        sen::c::impl::clearLastError();
        return SEN_OK;
      }

      sen::EventCallback<sen::VarList> callback(
        owner.kernelApi()->getWorkQueue(),
        [registration, event](const sen::EventInfo& info, const sen::VarList& args)
        {
          // Each argument's bare encoding, in declaration order, into the registration's scratch.
          std::vector<uint8_t>& bytes = registration->scratch();
          bytes.clear();
          try
          {
            sen::ResizableBufferWriter writer(bytes);
            sen::OutputStream stream(writer);
            const auto metaArgs = event->getArgs();
            for (size_t at = 0U; at < metaArgs.size() && at < args.size(); ++at)
            {
              sen::impl::writeToStream(args[at], stream, *metaArgs[at].type);
            }
          }
          catch (const std::exception&)
          {
            return;  // nothing is delivered when an argument does not encode
          }
          registration->deliverEvent(bytes.data(), bytes.size(), info.creationTime.sinceEpoch().getNanoseconds());
        });

      registration->keepGuard(object.onEventUntyped(event, std::move(callback)));

      *out = owner.heldHandles().addRegistration(std::move(made)).handle();
      sen::c::impl::counts().byNameUses.fetch_add(1U);
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_object_on_changed(sen_object obj,
                                 uint32_t property_id,
                                 sen_changed_fn on_changed,
                                 void* user,
                                 sen_free_fn user_free,
                                 sen_registration* out)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectRecord* record = nullptr;
      if (const sen_status checked = enterRegistration(obj, out, &record); checked != SEN_OK)
      {
        return checked;
      }
      *out = nullptr;

      const sen::Property* property = record->object().getClass()->searchPropertyById(sen::MemberHash {property_id});
      if (property == nullptr)
      {
        return fail(SEN_E_NO_SUCH_MEMBER, "the object's class declares no property with that id");
      }

      ObjectOwner& owner = record->owner();
      auto made = std::make_unique<RegistrationRecord>(owner, *record, user, user_free);
      const DisownOnFailure disown(made);
      RegistrationRecord* registration = made.get();
      registration->setChanged(on_changed);

      auto& object = const_cast<sen::Object&>(record->object());  // NOLINT(cppcoreguidelines-pro-type-const-cast)
      if (const LinkedClass* linked = typedChangeOf(*record, *property); linked != nullptr)
      {
        registration->keepGuard(linked->onChanged(
          object,
          property_id,
          owner.kernelApi()->getWorkQueue(),
          [registration, property_id](const uint8_t* value, size_t length, sen::TimeStamp time)
          {
            // The same block as by name: the id, the size, the value the generated getter read.
            std::vector<uint8_t>& bytes = registration->scratch();
            bytes.clear();
            try
            {
              sen::ResizableBufferWriter writer(bytes);
              sen::OutputStream stream(writer);
              stream.writeUInt32(property_id);
              stream.writeUInt32(static_cast<uint32_t>(length));
              bytes.insert(
                bytes.end(), value, value + length);  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
            }
            catch (const std::exception&)
            {
              return;
            }
            registration->deliverChange(bytes.data(), bytes.size(), time.sinceEpoch().getNanoseconds());
          }));
        *out = owner.heldHandles().addRegistration(std::move(made)).handle();
        sen::c::impl::clearLastError();
        return SEN_OK;
      }

      sen::EventCallback<sen::VarList> callback(
        owner.kernelApi()->getWorkQueue(),
        [registration, property, property_id](const sen::EventInfo& info, const sen::VarList&)
        {
          // The value as it is at delivery, as one block: the id, the size, the value.
          std::vector<uint8_t>& bytes = registration->scratch();
          bytes.clear();
          try
          {
            sen::ResizableBufferWriter writer(bytes);
            sen::OutputStream stream(writer);
            stream.writeUInt32(property_id);
            stream.writeUInt32(0U);
            const size_t valueStart = bytes.size();
            sen::impl::writeToStream(
              registration->object().object().getPropertyUntyped(property), stream, *property->getType());
            const auto length = static_cast<uint32_t>(bytes.size() - valueStart);
            bytes[4] = static_cast<uint8_t>(length & 0xffU);
            bytes[5] = static_cast<uint8_t>((length >> 8U) & 0xffU);
            bytes[6] = static_cast<uint8_t>((length >> 16U) & 0xffU);
            bytes[7] = static_cast<uint8_t>((length >> 24U) & 0xffU);
          }
          catch (const std::exception&)
          {
            return;
          }
          registration->deliverChange(bytes.data(), bytes.size(), info.creationTime.sinceEpoch().getNanoseconds());
        });

      registration->keepGuard(object.onPropertyChangedUntyped(property, std::move(callback)));

      *out = owner.heldHandles().addRegistration(std::move(made)).handle();
      sen::c::impl::counts().byNameUses.fetch_add(1U);
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_registration_release(sen_registration reg)
{
  return guard(
    [&]() -> sen_status
    {
      if (reg == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "reg is required");
      }
      RegistrationRecord* registration = sen::c::impl::toRegistrationRecord(reg);
      if (registration->isDetached())
      {
        delete registration;  // NOLINT(cppcoreguidelines-owning-memory): the detached handle the release left, once
        sen::c::impl::clearLastError();
        return SEN_OK;
      }
      ObjectOwner& owner = registration->owner();
      if (const sen_status checked = owner.checkRunnerEntry(); checked != SEN_OK)
      {
        return checked;
      }
      if (registration->isDelivering())
      {
        return fail(SEN_E_STATE, "a delivery cannot release the registration it is delivering");
      }
      owner.heldHandles().removeRegistration(registration);  // releases and frees it
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
