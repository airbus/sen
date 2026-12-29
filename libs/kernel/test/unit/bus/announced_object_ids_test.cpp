// === announced_object_ids_test.cpp ===================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "bus/announced_object_ids.h"
#include "sen/core/obj/object.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <random>

using sen::ObjectId;
using sen::kernel::impl::AnnouncedObjectIds;

/// @test
/// Reports every announced id, and none before the first announcement.
TEST(AnnouncedObjectIds, reportsEveryAnnouncedId)
{
  AnnouncedObjectIds ids;
  std::mt19937 generator(1U);  // NOLINT(cert-msc51-cpp): the same ids on every run
  for (std::size_t i = 0U; i < 10000U; ++i)
  {
    EXPECT_FALSE(ids.mayContain(ObjectId(generator())));
  }

  generator.seed(1U);
  for (std::size_t i = 0U; i < 10000U; ++i)
  {
    ids.add(ObjectId(generator()));
  }

  generator.seed(1U);
  for (std::size_t i = 0U; i < 10000U; ++i)
  {
    EXPECT_TRUE(ids.mayContain(ObjectId(generator())));
  }
}

/// @test
/// With 1,250 announced objects, fewer than 3 in 100 of the ids of other participants are reported as announced.
TEST(AnnouncedObjectIds, rulesOutNearlyAllOtherIds)
{
  AnnouncedObjectIds ids;
  std::mt19937 generator(1U);  // NOLINT(cert-msc51-cpp): the same ids on every run
  for (std::size_t i = 0U; i < 1250U; ++i)
  {
    ids.add(ObjectId(generator()));
  }

  std::size_t reported = 0U;
  for (std::size_t i = 0U; i < 10000U; ++i)
  {
    if (ids.mayContain(ObjectId(generator())))
    {
      ++reported;
    }
  }
  EXPECT_LT(reported, 300U);
}
