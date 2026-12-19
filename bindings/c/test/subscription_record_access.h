// === subscription_record_access.h ====================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_TEST_SUBSCRIPTION_RECORD_ACCESS_H
#define SEN_C_TEST_SUBSCRIPTION_RECORD_ACCESS_H

#include "subscriptions.h"

// std
#include <cstddef>
#include <cstdint>
#include <memory>

namespace sen::c::impl
{

/// What the tests make happen to a subscription's record, or read of it, that no entry can.
class SubscriptionRecordTestAccess
{
public:
  /// The record's next release does all its work, then throws.
  static void failAfterRelease(SubscriptionRecord& record) noexcept { record.failAfterRelease_ = true; }

  /// The bytes the record's own buffers hold past what empty ones hold: its id lists, its selection, its scratch and
  /// its map of present objects. The store's are counted by the view.
  static std::size_t heldBufferBytes(const SubscriptionRecord& record)
  {
    const std::size_t emptyBuckets = decltype(record.located_) {}.bucket_count();
    const std::size_t buckets = record.located_.bucket_count();
    return record.pendingAdded_.capacity() * sizeof(std::shared_ptr<sen::Object>) +
           record.pendingRemoved_.capacity() * sizeof(sen_object_id) +
           record.goneRecords_.capacity() * sizeof(ObjectRecord*) +
           (record.added_.capacity() + record.removed_.capacity()) * sizeof(sen_store_slot) +
           record.selection_.capacity() * sizeof(uint32_t) + record.scratch_.capacity() +
           (buckets > emptyBuckets ? (buckets - emptyBuckets) * sizeof(void*) : 0U);
  }
};

}  // namespace sen::c::impl

#endif  // SEN_C_TEST_SUBSCRIPTION_RECORD_ACCESS_H
