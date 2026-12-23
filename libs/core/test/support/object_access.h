// === object_access.h =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_CORE_TEST_SUPPORT_OBJECT_ACCESS_H
#define SEN_LIBS_CORE_TEST_SUPPORT_OBJECT_ACCESS_H

// sen
#include "sen/core/obj/native_object.h"

namespace sen
{

/// Reaches sealed object internals on behalf of tests.
class NativeObjectTestAccess
{
public:
  /// Sets the object's id, so that a test can make two ids clash.
  static void setId(NativeObject& object, ObjectId id) noexcept { object.id_ = id; }
};

}  // namespace sen

#endif  // SEN_LIBS_CORE_TEST_SUPPORT_OBJECT_ACCESS_H
