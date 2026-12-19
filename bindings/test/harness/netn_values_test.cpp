// === netn_values_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The values the fleet publishes for its NETN aircraft, against the types the FOM declares for them.

#include "src/netn_values.h"

// generated code
#include "netn/netn-base.xml.h"

// sen
#include "sen/core/meta/enum_type.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <set>

/// @test
/// Verifies every activity the fleet publishes is an enumerator of AggregateMissionEnum16, and its cycle of activities
/// reaches each enumerator, so the count it cycles over is the type's.
TEST(NetnValues, theActivitiesCycleThroughEveryEnumeratorOfTheType)
{
  const auto type = sen::MetaTypeTrait<netn::AggregateMissionEnum16>::meta();
  const auto enumerators = type->getEnums();
  ASSERT_FALSE(enumerators.empty());
  std::set<uint32_t> reached;
  for (uint64_t s = 0U; s < 2U * enumerators.size(); ++s)
  {
    const auto key = static_cast<uint32_t>(harness::expectedActivityEnumerator(s));
    EXPECT_NE(type->getEnumFromKey(key), nullptr)
      << "sequence " << s << " gives " << key << ", which no enumerator has";
    reached.insert(key);
  }
  EXPECT_EQ(reached.size(), enumerators.size()) << "the cycle reaches " << reached.size() << " of the enumerators";
}
