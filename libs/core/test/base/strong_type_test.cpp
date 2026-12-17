// === strong_type_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/base/strong_type.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <type_traits>
#include <unordered_set>

namespace
{

enum class Colour : uint8_t
{
  red,
  green
};

SEN_STRONG_TYPE(Count, uint32_t)
SEN_STRONG_TYPE(OtherCount, uint32_t)
SEN_STRONG_TYPE(Flag, bool)
SEN_STRONG_TYPE(Name, std::string)
SEN_STRONG_TYPE(Paint, Colour)

}  // namespace

SEN_STRONG_TYPE_HASHABLE(Name)
SEN_STRONG_TYPE_HASHABLE(Paint)

namespace
{

// strong: no mixing, no implicit unwrap
static_assert(!std::is_convertible_v<OtherCount, Count>);
static_assert(!std::is_convertible_v<Count, uint32_t>);
static_assert(std::is_convertible_v<uint32_t, Count>);

// what a type offers follows what it wraps, instead of failing to compile
static_assert(sen::HasOperator<Count>::inc && sen::HasOperator<Count>::lt);
static_assert(!sen::HasOperator<Name>::inc && sen::HasOperator<Name>::lt);
static_assert(!sen::HasOperator<Paint>::inc && sen::HasOperator<Paint>::lt);
static_assert(!sen::HasOperator<Flag>::inc && sen::HasOperator<Flag>::eq);

}  // namespace

/// @test
/// Wraps a string: holds, compares and hashes the text.
/// @requirements(SEN-1055)
TEST(StrongType, wrapsAString)
{
  Name name {"zipi"};
  EXPECT_EQ(name.get(), "zipi");
  EXPECT_TRUE(name == Name {"zipi"});
  EXPECT_TRUE(name != Name {"zape"});
  EXPECT_TRUE(Name {"a"} < Name {"b"});

  name.set(std::string("zape"));
  EXPECT_EQ(name.get(), "zape");

  const std::unordered_set<Name> names {Name {"a"}, Name {"b"}};
  EXPECT_EQ(names.count(Name {"a"}), 1U);
}

/// @test
/// Wraps a bool and an enum, which have comparisons but no increment.
/// @requirements(SEN-1055)
TEST(StrongType, wrapsABoolAndAnEnum)
{
  EXPECT_TRUE(Flag {true} == Flag {true});
  EXPECT_TRUE(Flag {true} != Flag {false});
  EXPECT_FALSE(Flag {}.get());

  EXPECT_TRUE(Paint {Colour::red} < Paint {Colour::green});
  EXPECT_EQ(Paint {}.get(), Colour::red);
  EXPECT_EQ(std::hash<Paint> {}(Paint {Colour::green}), std::hash<Colour> {}(Colour::green));
}

/// @test
/// Keeps the arithmetic a number has.
/// @requirements(SEN-1055)
TEST(StrongType, keepsNumericOperators)
{
  Count count {1U};
  ++count;
  count += Count {2U};
  EXPECT_EQ(count.get(), 4U);
  EXPECT_TRUE(Count {1U} < Count {2U});
  EXPECT_EQ((Count {2U} * Count {3U}).get(), 6U);
}
