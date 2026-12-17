// === kernel_record_access.h ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_TEST_KERNEL_RECORD_ACCESS_H
#define SEN_C_TEST_KERNEL_RECORD_ACCESS_H

#include "handles.h"

// std
#include <mutex>

namespace sen::c::impl
{

/// What the tests make happen to a kernel's record, or read of it, that no entry can.
class KernelRecordTestAccess
{
public:
  /// The record's start finds that its thread cannot be created.
  static void failThreadCreation(KernelRecord& record) noexcept { record.failThreadCreation_ = true; }

  /// The kernel's record taken from this configuration throws once it has taken the components and the hooks' user.
  static void failConstruction(ConfigRecord& taken) noexcept { taken.failKernelRecord = true; }

  /// Whether a component came up after Sen recorded a failed start-up; the start then waits for the thread to end.
  [[nodiscard]] static bool cameUpAfterAFailedStartUp(KernelRecord& record)
  {
    const std::scoped_lock lock(record.mutex_);
    return record.cameUpAfterAFailedStartUp_;
  }
};

}  // namespace sen::c::impl

#endif  // SEN_C_TEST_KERNEL_RECORD_ACCESS_H
