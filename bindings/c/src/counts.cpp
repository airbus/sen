// === counts.cpp ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "counts.h"

#include "sen/c/sen.h"

// implementation
#include "last_error.h"

namespace sen::c::impl
{

Counts& counts() noexcept
{
  static Counts value;
  return value;
}

namespace
{
// Raised for the length of a user_free on this thread, so the entry checks answer DETACHED from inside one.
thread_local unsigned userFreeDepth = 0U;
}  // namespace

bool insideUserFree() noexcept { return userFreeDepth != 0U; }

void freeUserOnce(sen_free_fn& userFree, void* user) noexcept
{
  if (userFree == nullptr)
  {
    return;
  }
  const sen_free_fn fn = userFree;
  userFree = nullptr;
  counts().heldUsers.fetch_sub(1U);
  ++userFreeDepth;
  fn(user);
  --userFreeDepth;
}

}  // namespace sen::c::impl

extern "C"
{

sen_status sen_counts_read(sen_counts* out)
{
  return sen::c::impl::guard(
    [&]() -> sen_status
    {
      if (out == nullptr)
      {
        return sen::c::impl::fail(SEN_E_INVALID_ARGUMENT, "out is required");
      }
      if (out->size != sizeof(sen_counts))
      {
        return sen::c::impl::fail(SEN_E_INVALID_ARGUMENT, "out.size is not this library's sizeof(sen_counts)");
      }

      const sen::c::impl::Counts& held = sen::c::impl::counts();
      out->reserved0 = 0U;
      out->held_users = held.heldUsers.load();
      out->owned_objects = held.ownedObjects.load();
      out->subscriptions = held.subscriptions.load();
      out->registrations = held.registrations.load();
      out->pending_calls = held.pendingCalls.load();
      out->mapped_bytes = held.mappedBytes.load();
      out->detached_handles = held.detachedHandles.load();
      out->held_answers = held.heldAnswers.load();
      out->by_name_uses = held.byNameUses.load();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
