// === objects.h =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_OBJECTS_H
#define SEN_C_OBJECTS_H

#include "sen/c/sen.h"

// implementation
#include "handles.h"
#include "last_error.h"

// sen
#include "sen/core/obj/object.h"

// std
#include <atomic>
#include <cstdint>
#include <memory>
#include <utility>

namespace sen::c::impl
{

struct OwnedState;

/// What an object handle names: the object and the owner whose runner may use it. Owned by count: the subscription
/// holds one owner while the object is present and for one cycle step after it left, and every reference the binding
/// or a registration takes holds another. A referenced record stays a live handle after the departure; one with none
/// answers DETACHED for that cycle step and goes with it.
class ObjectRecord final
{
  SEN_NOCOPY_NOMOVE(ObjectRecord)

public:
  ObjectRecord(std::shared_ptr<const sen::Object> object, ObjectOwner& owner) noexcept
    : object_(std::move(object)), owner_(&owner)
  {
  }
  ~ObjectRecord();

public:
  /// The handle is the record, as every handle of this library is.
  [[nodiscard]] sen_object handle() noexcept
  {
    return reinterpret_cast<sen_object>(this);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
  }

  [[nodiscard]] const sen::Object& object() const noexcept { return *object_; }
  [[nodiscard]] const std::shared_ptr<const sen::Object>& objectPtr() const noexcept { return object_; }
  [[nodiscard]] ObjectOwner& owner() const noexcept { return *owner_; }

  /// The check every entry that takes this handle makes: the record not detached, the owner's own check, an owned
  /// object not removed, then the object's presence, which a reference overrides.
  [[nodiscard]] sen_status checkRunnerEntry() const;

  void markGone() noexcept { gone_ = true; }
  [[nodiscard]] bool isGone() const noexcept { return gone_; }

public:  // ownership
  /// One more owner; the last owner's drop frees the record. Any thread.
  void addOwner() noexcept { owners_.fetch_add(1U); }

  /// Drops one owner. The last drop frees the record here when it holds no Sen object or this is the runner,
  /// and hands it to the owner otherwise, so Sen's proxy is destroyed on the runner alone. The record may
  /// be gone when this returns.
  void dropOwner();

  /// A reference the binding or a registration keeps: what makes a departed object's handle live.
  void takeReference() noexcept;
  void dropReference();

  /// Of those, one the binding took with sen_object_take_ref, the only kind sen_object_release drops; false when none
  /// is left. Any thread. The record may be gone when a drop returns true.
  void takeBindingReference() noexcept;
  [[nodiscard]] bool dropBindingReference();

  /// One more owner for the length of a detach, unless the last has gone already, in which case its dropper frees the
  /// record and the caller leaves it alone. Called under the holder's kept lock.
  [[nodiscard]] bool tryHold() noexcept;

  /// The owner's release: the proxy goes, and the record stays as a detached handle the binding releases.
  void detach() noexcept;
  [[nodiscard]] bool isDetached() const noexcept { return detached_; }
  [[nodiscard]] bool holdsObject() const noexcept { return object_ != nullptr; }

  /// Set once the record is in its owner's kept set, under the set's lock, and never cleared: the record leaves the
  /// set only at its end or at the owner's release, which detaches it.
  void markKept() noexcept { kept_.store(true); }
  [[nodiscard]] bool isKept() const noexcept { return kept_.load(); }

public:  // an owned object's record, which its owner holds, not a subscription
  void setOwned(OwnedState* state) noexcept
  {
    owned_ = state;
    wasOwned_ = true;
  }
  [[nodiscard]] OwnedState* owned() const noexcept { return owned_; }
  void clearOwned() noexcept { owned_ = nullptr; }

  /// Still true once the release has detached the record, so the entries that take an owned handle still know it.
  [[nodiscard]] bool wasOwned() const noexcept { return wasOwned_; }

  /// An owned object taken off its source, for good. Set on the runner, read from any thread.
  void markRemoved() noexcept { removed_.store(true); }
  [[nodiscard]] bool isRemoved() const noexcept { return removed_.load(); }

  /// Marks the record of an object a pipeline built, at the export's take: the pipeline lets it go, and it is never
  /// published. The flag is on the record, so reading it touches nothing freed.
  void markPipelineRoot() noexcept { pipelineRoot_ = true; }
  [[nodiscard]] bool isPipelineRoot() const noexcept { return pipelineRoot_; }

private:
  std::shared_ptr<const sen::Object> object_;
  ObjectOwner* owner_;
  std::atomic<uint32_t> owners_ {1U};
  std::atomic<uint32_t> references_ {0U};
  std::atomic<uint32_t> bindingReferences_ {0U};
  std::atomic<bool> detached_ {false};
  std::atomic<bool> removed_ {false};
  std::atomic<bool> kept_ {false};
  bool gone_ = false;
  OwnedState* owned_ = nullptr;
  bool wasOwned_ = false;
  bool pipelineRoot_ = false;
};

[[nodiscard]] inline ObjectRecord* toObjectRecord(sen_object handle) noexcept
{
  return reinterpret_cast<ObjectRecord*>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

}  // namespace sen::c::impl

#endif  // SEN_C_OBJECTS_H
