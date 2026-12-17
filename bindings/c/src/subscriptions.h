// === subscriptions.h =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_SUBSCRIPTIONS_H
#define SEN_C_SUBSCRIPTIONS_H

#include "sen/c/sen.h"

// implementation
#include "handles.h"
#include "intrusive_list.h"
#include "objects.h"
#include "store.h"

// sen
#include "sen/core/meta/class_type.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_source.h"
#include "sen/core/obj/subscription.h"

// std
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace sen::c::impl
{

/// What a subscription handle names: Sen's subscription, the store it feeds, and the records of the objects
/// present. Sen's callbacks only note arrivals and departures here; the cycle step, on the runner between the drain
/// and the commit, moves the store. The Sen subscription, the store and every buffer are freed together at release.
class SubscriptionRecord final: public IntrusiveListNode<SubscriptionRecord>
{
  SEN_NOCOPY_NOMOVE(SubscriptionRecord)

public:
  SubscriptionRecord(ObjectOwner& owner,
                     std::shared_ptr<sen::ObjectSource> source,
                     std::vector<uint32_t> selection,
                     std::optional<uint32_t> namedClassId);
  ~SubscriptionRecord();

public:
  [[nodiscard]] sen_subscription handle() noexcept
  {
    return reinterpret_cast<sen_subscription>(this);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
  }

  [[nodiscard]] ObjectOwner& owner() const noexcept { return *owner_; }

  /// The only set of a subscription that names its class, laid out from that class before anything arrives.
  void layOutTypedSet(const sen::ClassType& klass);

  /// Installs the callbacks and attaches. Existing matches may reach the callbacks inline, which only note them.
  void attach(std::shared_ptr<sen::Interest> interest);

  /// The cycle step: what the last cycle retired is freed, departures are applied, every object still present
  /// is patched with what its proxy's last drain found changed, arrivals are written whole, the areas
  /// compacted, the cycle's lists and counts published.
  void advance();

  /// Sen's subscription released, then the store freed with it. A second call does nothing.
  void release();
  [[nodiscard]] bool isReleased() const noexcept { return released_; }

  [[nodiscard]] const sen_store_view* view() const noexcept { return store_.view(); }
  [[nodiscard]] std::size_t count() const noexcept { return store_.count(); }
  [[nodiscard]] uint64_t mappedBytes() const noexcept { return store_.mappedBytes(); }

  [[nodiscard]] sen_status borrow(sen_object_id id, sen_object* out);
  [[nodiscard]] sen_status borrowByName(const char* name, sen_object* out);
  [[nodiscard]] sen_status at(uint32_t set, uint32_t index, uint32_t generation, sen_object* out);

private:
  struct Located
  {
    uint32_t set = 0U;
    uint32_t index = 0U;
    uint32_t generation = 0U;
    ObjectRecord* record = nullptr;  ///< owned by count; the subscription lets go a cycle after the departure
  };

  [[nodiscard]] std::vector<ColumnShape> shapesFor(const sen::ClassType& klass) const;
  [[nodiscard]] uint32_t setFor(const sen::Object& object);
  void writeWhole(uint32_t set, uint32_t position, const sen::Object& object);
  void writeChanged(uint32_t set, uint32_t position, const sen::Object& object);
  void writeBlocks(uint32_t set, uint32_t position, bool initial);

private:
  ObjectOwner* owner_;
  std::shared_ptr<sen::ObjectSource> source_;
  std::vector<uint32_t> selection_;
  std::optional<uint32_t> namedClassId_;
  sen::Subscription<sen::Object> subscription_;
  Store store_;
  std::vector<std::shared_ptr<sen::Object>> pendingAdded_;
  std::vector<sen_object_id> pendingRemoved_;
  std::unordered_map<uint32_t, Located> located_;
  std::vector<ObjectRecord*> goneRecords_;
  std::vector<sen_store_slot> added_;
  std::vector<sen_store_slot> removed_;
  std::vector<uint8_t> scratch_;
  bool released_ = false;
  /// For tests only, set through SubscriptionRecordTestAccess: release() throws once its work is done.
  bool failAfterRelease_ = false;

  friend class SubscriptionRecordTestAccess;
};

[[nodiscard]] inline SubscriptionRecord* toSubscriptionRecord(sen_subscription handle) noexcept
{
  return reinterpret_cast<SubscriptionRecord*>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

}  // namespace sen::c::impl

#endif  // SEN_C_SUBSCRIPTIONS_H
