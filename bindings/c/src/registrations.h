// === registrations.h =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_REGISTRATIONS_H
#define SEN_C_REGISTRATIONS_H

#include "sen/c/sen.h"

// implementation
#include "handles.h"
#include "intrusive_list.h"
#include "objects.h"

// sen
#include "sen/core/obj/connection_guard.h"

// std
#include <atomic>
#include <cstdint>
#include <vector>

namespace sen::c::impl
{

/// What a registration handle names: Sen's connection guard, the object it was made on, kept by a reference for the
/// registration's life, and the binding's function. The owner's list owns it until sen_registration_release frees it
/// or the owner's release hands it to the binding as a detached handle; it leaves the list in constant time.
class RegistrationRecord final: public IntrusiveListNode<RegistrationRecord>
{
  SEN_NOCOPY_NOMOVE(RegistrationRecord)

public:
  RegistrationRecord(ObjectOwner& owner, ObjectRecord& object, void* user, sen_free_fn userFree) noexcept;
  ~RegistrationRecord();

public:
  [[nodiscard]] sen_registration handle() noexcept
  {
    return reinterpret_cast<sen_registration>(this);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
  }

  [[nodiscard]] ObjectOwner& owner() const noexcept { return *owner_; }
  [[nodiscard]] ObjectRecord& object() const noexcept { return *object_; }
  [[nodiscard]] void* user() const noexcept { return user_; }
  [[nodiscard]] bool isDelivering() const noexcept { return delivering_; }

  void setEvent(sen_event_fn fn) noexcept { onEvent_ = fn; }
  void setChanged(sen_changed_fn fn) noexcept { onChanged_ = fn; }
  void keepGuard(sen::ConnectionGuard&& guard) { guard_ = std::move(guard); }

  /// A delivery: the binding's function, bracketed so a release from inside it is refused.
  void deliverEvent(const uint8_t* args, size_t len, sen_timestamp_ns time);
  void deliverChange(const uint8_t* block, size_t len, sen_timestamp_ns time);

  /// Scratch for the bytes of one delivery, reused.
  [[nodiscard]] std::vector<uint8_t>& scratch() noexcept { return scratch_; }

  /// Ends the registration: the guard goes, so a queued delivery is a no-op; user_free runs; the object's
  /// reference is dropped.
  void release();
  [[nodiscard]] bool isReleased() const noexcept { return released_; }

  /// Gives the user back to the binding, for a failing entry (see sen_free_fn in sen.h).
  void disownUser() noexcept;

  /// The owner's release hands it over: released already, the record is the binding's to free, once, from any thread.
  void markDetached() noexcept;
  [[nodiscard]] bool isDetached() const noexcept { return detached_.load(); }

private:
  ObjectOwner* owner_;
  ObjectRecord* object_;
  sen::ConnectionGuard guard_;
  sen_event_fn onEvent_ = nullptr;
  sen_changed_fn onChanged_ = nullptr;
  void* user_;
  sen_free_fn userFree_;
  std::vector<uint8_t> scratch_;
  bool delivering_ = false;
  bool released_ = false;
  std::atomic<bool> detached_ {false};
};

[[nodiscard]] inline RegistrationRecord* toRegistrationRecord(sen_registration handle) noexcept
{
  return reinterpret_cast<RegistrationRecord*>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

}  // namespace sen::c::impl

#endif  // SEN_C_REGISTRATIONS_H
