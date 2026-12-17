// === counts.h ========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_COUNTS_H
#define SEN_C_COUNTS_H

#include "sen/c/sen.h"

// std
#include <atomic>
#include <cstdint>

namespace sen::c::impl
{

/// What this library holds, counted for the whole process. Every record moves the counts where it takes and where it
/// lets go, so sen_counts_read reads atomics and never a runner's table from another thread.
struct Counts
{
  std::atomic<uint64_t> heldUsers {0U};
  std::atomic<uint64_t> ownedObjects {0U};
  std::atomic<uint64_t> subscriptions {0U};
  std::atomic<uint64_t> registrations {0U};
  std::atomic<uint64_t> pendingCalls {0U};
  std::atomic<uint64_t> mappedBytes {0U};
  std::atomic<uint64_t> detachedHandles {0U};
  std::atomic<uint64_t> heldAnswers {0U};
  std::atomic<uint64_t> byNameUses {0U};
};

[[nodiscard]] Counts& counts() noexcept;

/// A binding's object held with a free function counts; a user with no user_free is a borrow the binding owns.
inline void holdUser(sen_free_fn userFree) noexcept
{
  if (userFree != nullptr)
  {
    counts().heldUsers.fetch_add(1U);
  }
}

/// Runs user_free once and forgets it, so a free reached by two paths runs on the first; lowers heldUsers.
/// For its length every component-scoped entry on this thread answers DETACHED: a free reaches nothing.
void freeUserOnce(sen_free_fn& userFree, void* user) noexcept;

/// A user_free taken out of a release made under locks that a user_free may need, run once they are released.
struct PendingFree
{
  sen_free_fn fn = nullptr;  // NOLINT(misc-non-private-member-variables-in-classes)
  void* user = nullptr;      // NOLINT(misc-non-private-member-variables-in-classes)

  void run() noexcept { freeUserOnce(fn, user); }
};

/// True while this thread is inside a user_free, which every entry check asks first.
[[nodiscard]] bool insideUserFree() noexcept;

}  // namespace sen::c::impl

#endif  // SEN_C_COUNTS_H
