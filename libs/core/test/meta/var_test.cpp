// === var_test.cpp ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/checked_conversions.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/integer_compare.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/var.h"

// generated code
#include "stl/test_type_traits.stl.h"

// google test
#include <gtest/gtest.h>

// os
#ifdef __linux__
#  include <bits/basic_string.h>
#endif

// std
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

using sen::Duration;
using sen::getCopyAs;
using sen::TimeStamp;
using sen::Var;
using sen::VarList;
using sen::VarMap;

namespace
{
/// \tparam T: the type of the random number to generate
/// \tparam SmallestStorageType: the type into which this number should fit
template <typename T, typename SmallestStorageType>
T randomPositiveNumberAs()
{
  static std::mt19937 rng;

  if constexpr (sizeof(SmallestStorageType) == 1)
  {
    static std::uniform_int_distribution<uint32_t> dist(0, std::numeric_limits<uint8_t>::max());
    return static_cast<T>(dist(rng));
  }
  else
  {
    static std::uniform_int_distribution<SmallestStorageType> dist(0, std::numeric_limits<SmallestStorageType>::max());
    return static_cast<T>(dist(rng));
  }
}

template <typename T>
void checkEmptyVar()
{
  Var var;

  EXPECT_TRUE(var.isEmpty());
  ASSERT_NO_THROW(std::ignore = getCopyAs<std::monostate>(var));

  // T from an empty variant shall return T{}
  EXPECT_EQ(getCopyAs<T>(var), T {});
}

template <typename TargetType, typename T>
void checkNonOverflowingConversion(Var var, T value)  // NOLINT(readability-function-size)
{

  // Wrapper needed to prevent errors from gtest macro expansion
  auto copyAsWrapper = [](Var var) { return getCopyAs<TargetType, /*checkedConversion=*/true>(var); };

  if (sen::std_util::cmp_less(value, std::numeric_limits<TargetType>::lowest()))
  {
    EXPECT_THROW(std::ignore = copyAsWrapper(var), std::exception);
  }
  else if (sen::std_util::cmp_greater(value, std::numeric_limits<TargetType>::max()))
  {
    EXPECT_THROW(std::ignore = copyAsWrapper(var), std::exception);
  }
  else
  {
    EXPECT_EQ(copyAsWrapper(var), TargetType(value));
  }
}

template <typename TargetType, typename T>
void checkNonOverflowingConversionFloat(Var var, T value)  // NOLINT(readability-function-size)
{
  // Wrapper needed to prevent errors from gtest macro expansion
  auto copyAsWrapper = [](Var var) { return getCopyAs<TargetType, /*checkedConversion=*/true>(var); };

  if (sen::std_util::ignoredLossyConversion<float64_t>(value) <
      sen::std_util::ignoredLossyConversion<float64_t>(std::numeric_limits<TargetType>::lowest()))
  {
    EXPECT_THROW(std::ignore = copyAsWrapper(var), std::exception);
  }
  else if (sen::std_util::ignoredLossyConversion<float64_t>(value) >
           sen::std_util::ignoredLossyConversion<float64_t>(std::numeric_limits<TargetType>::max()))
  {
    EXPECT_THROW(std::ignore = copyAsWrapper(var), std::exception);
  }
  else
  {
    EXPECT_EQ(copyAsWrapper(var), TargetType(value));
  }
}

template <typename T>
void checkNumber(T value)  // NOLINT(readability-function-size)
{
  Var var(value);

  EXPECT_EQ(value, getCopyAs<T>(var));

  if constexpr (std::is_integral_v<T>)
  {
    checkNonOverflowingConversion<uint8_t>(var, value);
    checkNonOverflowingConversion<int16_t>(var, value);
    checkNonOverflowingConversion<uint16_t>(var, value);
    checkNonOverflowingConversion<int32_t>(var, value);
    checkNonOverflowingConversion<uint32_t>(var, value);
    checkNonOverflowingConversion<int64_t>(var, value);
    checkNonOverflowingConversion<uint64_t>(var, value);
  }
  else if constexpr (std::is_floating_point_v<T>)
  {
    checkNonOverflowingConversionFloat<float32_t>(var, value);
    checkNonOverflowingConversionFloat<float64_t>(var, value);
  }
  else
  {
    EXPECT_EQ(getCopyAs<uint8_t>(var), uint8_t(value));
    EXPECT_EQ(getCopyAs<int16_t>(var), int16_t(value));
    EXPECT_EQ(getCopyAs<uint16_t>(var), uint16_t(value));
    EXPECT_EQ(getCopyAs<int32_t>(var), int32_t(value));
    EXPECT_EQ(getCopyAs<uint32_t>(var), uint32_t(value));
    EXPECT_EQ(getCopyAs<int64_t>(var), int64_t(value));
    EXPECT_EQ(getCopyAs<uint64_t>(var), uint64_t(value));

    EXPECT_EQ(getCopyAs<float32_t>(var), float32_t(value));
    EXPECT_EQ(getCopyAs<float64_t>(var), float64_t(value));
  }

  EXPECT_EQ(getCopyAs<bool>(var), value != T {0});
  EXPECT_EQ(getCopyAs<std::string>(var), std::to_string(value));
}

template <typename T>
void checkNumberValues()
{
  checkNumber<T>(std::numeric_limits<T>::min());
  checkNumber<T>(std::numeric_limits<T>::max());
  checkNumber<T>(std::numeric_limits<T>::lowest());
  checkNumber<T>({});
  checkNumber<T>(randomPositiveNumberAs<T, uint8_t>());
}

template <typename T>
void checkString(T value)  // NOLINT(readability-function-size)
{
  const auto valueStr = std::to_string(value);
  Var var(valueStr);

  EXPECT_EQ(getCopyAs<uint8_t>(var), uint8_t(value));
  EXPECT_EQ(getCopyAs<int16_t>(var), int16_t(value));
  EXPECT_EQ(getCopyAs<uint16_t>(var), uint16_t(value));
  EXPECT_EQ(getCopyAs<int32_t>(var), int32_t(value));
  EXPECT_EQ(getCopyAs<uint32_t>(var), uint32_t(value));
  EXPECT_EQ(getCopyAs<int64_t>(var), int64_t(value));
  EXPECT_EQ(getCopyAs<uint64_t>(var), uint64_t(value));
  EXPECT_EQ(getCopyAs<float32_t>(var), float32_t(value));
  EXPECT_EQ(getCopyAs<float64_t>(var), float64_t(value));

  EXPECT_EQ(getCopyAs<bool>(var), value != T {0});
  EXPECT_EQ(getCopyAs<std::string>(var), valueStr);
}

template <typename T>
void checkStringValues()
{
  checkString<T>({});
  for (std::size_t i = 0U; i < 100; ++i)
  {
    checkString<T>(randomPositiveNumberAs<T, uint8_t>());
  }
}

}  // namespace

/// @test
/// Reports a default-constructed Var as empty, and getCopyAs of every supported type sampled,
/// from monostate to VarMap, returns that type's default value.
/// @requirements(SEN-1053)
TEST(Var, empty)
{
  checkEmptyVar<std::monostate>();
  checkEmptyVar<uint8_t>();
  checkEmptyVar<int16_t>();
  checkEmptyVar<uint16_t>();
  checkEmptyVar<int32_t>();
  checkEmptyVar<uint32_t>();
  checkEmptyVar<int64_t>();
  checkEmptyVar<uint64_t>();
  checkEmptyVar<float32_t>();
  checkEmptyVar<float64_t>();
  checkEmptyVar<bool>();
  checkEmptyVar<std::string>();
  checkEmptyVar<Duration>();
  checkEmptyVar<TimeStamp>();
  checkEmptyVar<VarList>();
  checkEmptyVar<VarMap>();
}

/// @test
/// Copies a boolean Var to integers as zero for false and non-zero for true, and to the
/// strings false and true. Conversions to Duration, TimeStamp, VarList, and VarMap throw.
/// @requirements(SEN-1053)
TEST(Var, boolean)
{
  // false
  {
    constexpr bool boolValue = false;
    Var var(boolValue);
    EXPECT_EQ(boolValue, getCopyAs<bool>(var));

    EXPECT_EQ(getCopyAs<uint8_t>(var), 0);
    EXPECT_EQ(getCopyAs<int16_t>(var), 0);
    EXPECT_EQ(getCopyAs<uint16_t>(var), 0);
    EXPECT_EQ(getCopyAs<int32_t>(var), 0);
    EXPECT_EQ(getCopyAs<uint32_t>(var), 0);
    EXPECT_EQ(getCopyAs<int64_t>(var), 0);
    EXPECT_EQ(getCopyAs<uint64_t>(var), 0);
    EXPECT_EQ(getCopyAs<std::string>(var), "false");

    // conversion from boolean to the following types is not supported
    EXPECT_ANY_THROW(std::ignore = getCopyAs<Duration>(var));
    EXPECT_ANY_THROW(std::ignore = getCopyAs<TimeStamp>(var));
    EXPECT_ANY_THROW(std::ignore = getCopyAs<VarList>(var));
    EXPECT_ANY_THROW(std::ignore = getCopyAs<VarMap>(var));
  }

  // true
  {
    constexpr bool boolValue = true;
    Var var(boolValue);
    EXPECT_EQ(boolValue, getCopyAs<bool>(var));

    EXPECT_NE(getCopyAs<uint8_t>(var), 0);
    EXPECT_NE(getCopyAs<int16_t>(var), 0);
    EXPECT_NE(getCopyAs<uint16_t>(var), 0);
    EXPECT_NE(getCopyAs<int32_t>(var), 0);
    EXPECT_NE(getCopyAs<uint32_t>(var), 0);
    EXPECT_NE(getCopyAs<int64_t>(var), 0);
    EXPECT_NE(getCopyAs<uint64_t>(var), 0);
    EXPECT_EQ(getCopyAs<std::string>(var), "true");

    // conversion from boolean to the following types is not supported
    EXPECT_ANY_THROW(std::ignore = getCopyAs<Duration>(var));
    EXPECT_ANY_THROW(std::ignore = getCopyAs<TimeStamp>(var));
    EXPECT_ANY_THROW(std::ignore = getCopyAs<VarList>(var));
    EXPECT_ANY_THROW(std::ignore = getCopyAs<VarMap>(var));
  }
}

// One case per type rather than all nine in one. checkNumberValues forks a death test for every
// value that cannot fit a narrower width, so the combined case ran 13.81 seconds on main and
// 15.17 under `ctest --parallel 4` [run 38096353194]: the slowest test that can share a machine,
// and therefore a floor no parallel count could go below. Apart, each is under two seconds, and
// a failure names the type that broke.

/// @test
/// Round-trips uint8_t through Var at min, max, lowest, zero and a random sample, as
/// checkNumberValues above describes.
/// @requirements(SEN-1053)
TEST(Var, numbers_uint8) { checkNumberValues<uint8_t>(); }

/// @test
/// Round-trips int16_t through Var at min, max, lowest, zero and a random sample, as
/// checkNumberValues above describes.
/// @requirements(SEN-1053)
TEST(Var, numbers_int16) { checkNumberValues<int16_t>(); }

/// @test
/// Round-trips uint16_t through Var at min, max, lowest, zero and a random sample, as
/// checkNumberValues above describes.
/// @requirements(SEN-1053)
TEST(Var, numbers_uint16) { checkNumberValues<uint16_t>(); }

/// @test
/// Round-trips int32_t through Var at min, max, lowest, zero and a random sample, as
/// checkNumberValues above describes.
/// @requirements(SEN-1053)
TEST(Var, numbers_int32) { checkNumberValues<int32_t>(); }

/// @test
/// Round-trips uint32_t through Var at min, max, lowest, zero and a random sample, as
/// checkNumberValues above describes.
/// @requirements(SEN-1053)
TEST(Var, numbers_uint32) { checkNumberValues<uint32_t>(); }

/// @test
/// Round-trips int64_t through Var at min, max, lowest, zero and a random sample, as
/// checkNumberValues above describes.
/// @requirements(SEN-1053)
TEST(Var, numbers_int64) { checkNumberValues<int64_t>(); }

/// @test
/// Round-trips uint64_t through Var at min, max, lowest, zero and a random sample, as
/// checkNumberValues above describes.
/// @requirements(SEN-1053)
TEST(Var, numbers_uint64) { checkNumberValues<uint64_t>(); }

/// @test
/// Round-trips float32_t through Var at min, max, lowest, zero and a random sample, as
/// checkNumberValues above describes.
/// @requirements(SEN-1053)
TEST(Var, numbers_float32) { checkNumberValues<float32_t>(); }

/// @test
/// Round-trips float64_t through Var at min, max, lowest, zero and a random sample, as
/// checkNumberValues above describes.
/// @requirements(SEN-1053)
TEST(Var, numbers_float64) { checkNumberValues<float64_t>(); }

/// @test
/// Converts a Var holding a numeric string to every integer and floating-point type, to bool,
/// and back to the same string. An empty string converts to false and 0.0, and toJson keeps a
/// numeric string quoted as a JSON string.
/// @requirements(SEN-1053)
TEST(Var, string)
{
  {
    checkStringValues<uint8_t>();
    checkStringValues<int16_t>();
    checkStringValues<uint16_t>();
    checkStringValues<int32_t>();
    checkStringValues<uint32_t>();
    checkStringValues<int64_t>();
    checkStringValues<uint64_t>();
    checkStringValues<float32_t>();
    checkStringValues<float64_t>();
  }

  // Empty string conversion edge cases
  {
    const Var var {""};
    EXPECT_EQ(getCopyAs<bool>(var), false);
    EXPECT_EQ(getCopyAs<float32_t>(var), 0.0);
    EXPECT_EQ(getCopyAs<float64_t>(var), 0.0);
  }

  // String numeric conversion for JSON
  {
    Var stringVar {"1000"};
    EXPECT_EQ(sen::toJson(stringVar), "\"1000\"");
  }
}

/// @test
/// Copies a 100 nanosecond duration Var to every integer width as 100, to the string 100, and
/// to Duration and TimeStamp intact, with toJson rendering the bare count. stringToDuration
/// parses 1000ns and throws on a non-duration string.
/// @requirements(SEN-1053)
TEST(Var, duration)
{
  auto t = std::chrono::nanoseconds(100);
  const Duration dur {t};
  const Var var(dur);

  EXPECT_EQ(getCopyAs<uint8_t>(var), t.count());
  EXPECT_EQ(getCopyAs<uint16_t>(var), t.count());
  EXPECT_EQ(getCopyAs<int16_t>(var), t.count());
  EXPECT_EQ(getCopyAs<uint32_t>(var), t.count());
  EXPECT_EQ(getCopyAs<int32_t>(var), t.count());
  EXPECT_EQ(getCopyAs<uint64_t>(var), t.count());
  EXPECT_EQ(getCopyAs<int64_t>(var), t.count());
  EXPECT_EQ(getCopyAs<std::string>(var), std::to_string(t.count()));
  EXPECT_EQ(getCopyAs<Duration>(var), dur);
  EXPECT_EQ(getCopyAs<TimeStamp>(var), TimeStamp(dur));
  EXPECT_EQ(sen::toJson(var), "100");
  EXPECT_EQ(sen::stringToDuration("1000ns").getNanoseconds(), 1000);
  EXPECT_ANY_THROW(std::ignore = sen::stringToDuration("invalid"));
}

/// @test
/// Copies a timestamp Var to every integer width as its epoch nanoseconds, to Duration as
/// sinceEpoch, and to TimeStamp intact, with toJson quoting the string form. getCopyAs of
/// TimeStamp from an out-of-range or malformed string Var throws.
/// @requirements(SEN-1053)
TEST(Var, timestamp)
{
  auto t = std::chrono::nanoseconds(150);
  const TimeStamp time {Duration(t)};
  const Var var(time);

  EXPECT_EQ(getCopyAs<uint8_t>(var), t.count());
  EXPECT_EQ(getCopyAs<uint16_t>(var), t.count());
  EXPECT_EQ(getCopyAs<int16_t>(var), t.count());
  EXPECT_EQ(getCopyAs<uint32_t>(var), t.count());
  EXPECT_EQ(getCopyAs<int32_t>(var), t.count());
  EXPECT_EQ(getCopyAs<uint64_t>(var), t.count());
  EXPECT_EQ(getCopyAs<int64_t>(var), t.count());
  EXPECT_EQ(getCopyAs<Duration>(var), time.sinceEpoch());
  EXPECT_EQ(getCopyAs<TimeStamp>(var), time);
  EXPECT_EQ(sen::toJson(var), '\"' + getCopyAs<std::string>(var) + '\"');

  const Var invalidVar1(std::string {"1783661760000000000"});
  const Var invalidVar2(std::string {"invalid_timestamp_format"});

  EXPECT_ANY_THROW(std::ignore = getCopyAs<TimeStamp>(invalidVar1));
  EXPECT_ANY_THROW(std::ignore = getCopyAs<TimeStamp>(invalidVar2));
}

/// @test
/// Preserves a TimeStamp's microsecond value across a toJson/fromJson round-trip (the value
/// arrives as a string Var and is converted back with getCopyAs).
/// @requirements(SEN-1053)
TEST(Var, timestamp_json_round_trip_keeps_microseconds)
{
  const TimeStamp original {Duration(std::chrono::nanoseconds(int64_t {1796898382013353000}))};
  const Var var(original);

  const std::string json = sen::toJson(var);
  const Var parsed = sen::fromJson(json);

  ASSERT_TRUE(parsed.holds<std::string>());
  EXPECT_EQ(parsed.getCopyAs<TimeStamp>(), original);
}

/// @test
/// Renders a list Var to a string as JSON-style brackets, an empty list prints [] and numeric
/// or string elements print one per line, strings quoted.
/// @requirements(SEN-1053)
TEST(Var, list)
{
  using namespace std::string_literals;

  {
    Var var(VarList {});
    EXPECT_EQ(getCopyAs<std::string>(var), "[]");
  }

  {
    Var var(VarList {1, 2, 3});
    EXPECT_EQ(getCopyAs<std::string>(var), "[\n  1,\n  2,\n  3\n]");
  }

  {
    Var var(VarList({"lorem"s, "ipsum"s}));
    EXPECT_EQ(getCopyAs<std::string>(var), "[\n  \"lorem\",\n  \"ipsum\"\n]");
  }
}

/// @test
/// Renders a map Var to a string as JSON-style braces with quoted keys, an empty map prints
/// {}, and copying a map to a number yields zero.
/// @requirements(SEN-1053)
TEST(Var, map)
{
  using namespace std::string_literals;
  {
    VarMap theMap = {};
    Var var(theMap);
    EXPECT_EQ(getCopyAs<std::string>(var), "{}");
  }

  {
    VarMap theMap = {{"hello"s, "world"s}};
    Var var(theMap);
    EXPECT_EQ(getCopyAs<std::string>(var), "{\n  \"hello\": \"world\"\n}");
  }

  {
    VarMap theMap = {{"a", 1}, {"b", 2}, {"c", 3}};
    EXPECT_EQ(getCopyAs<std::string>(theMap), "{\n  \"a\": 1,\n  \"b\": 2,\n  \"c\": 3\n}");
    EXPECT_EQ(getCopyAs<uint8_t>(theMap), 0);
  }
}

/// @test
/// Renders a KeyedVar holding key 1 to a string that contains the key field with value 1.
/// @requirements(SEN-1053)
TEST(Var, keyedVar)
{
  const sen::KeyedVar keyedVar {1, std::make_shared<Var>(2)};
  const Var var {keyedVar};

  const auto result = getCopyAs<std::string>(var);
  EXPECT_TRUE(result.find("\"key\": 1") != std::string::npos);
}

/// @test
/// Renders a KeyedVar whose payload is null, by both of the routes that render one.
/// @requirements(SEN-1053)
TEST(Var, keyedVarWithNoPayload)
{
  const sen::KeyedVar keyedVar {1, nullptr};
  const Var var {keyedVar};

  const auto asJson = sen::toJson(var);
  EXPECT_NE(asJson.find("\"type\""), std::string::npos) << asJson;
  EXPECT_NE(asJson.find("null"), std::string::npos) << asJson;

  const auto asString = getCopyAs<std::string>(var);
  EXPECT_NE(asString.find("\"key\""), std::string::npos) << asString;
}

/// @test
/// Refuses json nested deeper than the conversion can recurse, in both directions.
/// @requirements(SEN-1053)
TEST(Var, nestingDeeperThanTheLimitIsRefused)
{
  constexpr std::size_t tooDeep = 300U;

  const std::string nested = std::string(tooDeep, '[') + std::string(tooDeep, ']');
  EXPECT_THROW(std::ignore = sen::fromJson(nested), std::exception);

  // shallow enough to convert, as the control
  const std::string shallow = std::string(8U, '[') + std::string(8U, ']');
  EXPECT_NO_THROW(std::ignore = sen::fromJson(shallow));

  Var deep {VarList {}};
  for (std::size_t level = 0U; level < tooDeep; ++level)
  {
    VarList wrapper;
    wrapper.push_back(std::move(deep));
    deep = Var {std::move(wrapper)};
  }
  EXPECT_THROW(std::ignore = sen::toJson(deep), std::exception);
}

/// @test
/// Equates Vars holding the same type and value, including empty Vars however constructed,
/// and distinguishes Vars whose value matches but whose type differs, such as signedness,
/// width, bool against integer, or TimeStamp against Duration.
/// @requirements(SEN-1053)
TEST(Var, comparison)
{
  // same types and values
  {
    EXPECT_EQ(Var(uint8_t {2}), Var(uint8_t {2}));
    EXPECT_EQ(Var(int8_t {20}), Var(int8_t {20}));
    EXPECT_EQ(Var(uint16_t {}), Var(uint16_t {}));
    EXPECT_EQ(Var(int16_t {10}), Var(int16_t {10}));
    EXPECT_EQ(Var(uint32_t {3}), Var(uint32_t {3}));
    EXPECT_EQ(Var(int32_t {30}), Var(int32_t {30}));
    EXPECT_EQ(Var(uint64_t {}), Var(uint64_t {}));
    EXPECT_EQ(Var(int64_t {70}), Var(int64_t {70}));
    EXPECT_EQ(Var(float32_t {22}), Var(float32_t {22}));
    EXPECT_EQ(Var(float64_t {33}), Var(float64_t {33}));
    EXPECT_EQ(Var(TimeStamp {15}), Var(TimeStamp {15}));
    EXPECT_EQ(Var(Duration {33}), Var(Duration {33}));
    EXPECT_EQ(Var(std::string {"hello world"}), Var(std::string {"hello world"}));
    EXPECT_EQ(Var(std::string {"hello world"}), Var(std::string {"hello world"}));
    EXPECT_EQ(Var(bool {true}), Var(bool {true}));
    EXPECT_EQ(Var(bool {}), Var(bool {}));
    EXPECT_EQ(Var(), Var());
    EXPECT_EQ(Var(), Var({}));
    EXPECT_EQ(Var({}), Var({}));
    EXPECT_EQ(Var(std::monostate {}), Var(std::monostate {}));
    EXPECT_EQ(Var(std::monostate {}), Var({}));
    EXPECT_EQ(Var(std::monostate {}), Var());
  }

  // same values but different types
  {
    EXPECT_NE(Var(uint8_t {2}), Var(int8_t {2}));
    EXPECT_NE(Var(uint16_t {1}), Var(int16_t {1}));
    EXPECT_NE(Var(uint32_t {3}), Var(int32_t {3}));
    EXPECT_NE(Var(int64_t {70}), Var(uint64_t {70}));
    EXPECT_NE(Var(float32_t {22}), Var(float64_t {22}));
    EXPECT_NE(Var(TimeStamp {15}), Var(Duration {15}));
    EXPECT_NE(Var(bool {true}), Var(uint8_t {1}));
    EXPECT_NE(Var(bool {false}), Var(uint8_t {0}));
  }
}

/// @test
/// Equates Vars holding a variant when both the key and the value are equal, at any depth.
/// @requirements(SEN-1053)
TEST(Var, comparisonOfKeyedVars)
{
  const auto keyed = [](uint32_t key, Var value)
  { return Var(sen::KeyedVar {key, std::make_shared<Var>(std::move(value))}); };

  EXPECT_EQ(keyed(1, 2), keyed(1, 2));
  EXPECT_NE(keyed(1, 2), keyed(2, 2));
  EXPECT_NE(keyed(1, 2), keyed(1, 3));
  EXPECT_NE(keyed(1, 2), Var(2));

  // nested in another variant, in a list and in a map
  EXPECT_EQ(keyed(1, keyed(2, 3)), keyed(1, keyed(2, 3)));
  EXPECT_NE(keyed(1, keyed(2, 3)), keyed(1, keyed(2, 4)));
  EXPECT_EQ(Var(VarList {keyed(1, 2)}), Var(VarList {keyed(1, 2)}));
  EXPECT_NE(Var(VarList {keyed(1, 2)}), Var(VarList {keyed(1, 3)}));
  EXPECT_EQ(Var(VarMap {{"field", keyed(1, 2)}}), Var(VarMap {{"field", keyed(1, 2)}}));
  EXPECT_NE(Var(VarMap {{"field", keyed(1, 2)}}), Var(VarMap {{"field", keyed(1, 3)}}));

  // a variant with no value equals only another one with the same key
  const Var withNoValue(sen::KeyedVar {1, nullptr});
  EXPECT_EQ(withNoValue, Var(sen::KeyedVar {1, nullptr}));
  EXPECT_NE(withNoValue, Var(sen::KeyedVar {2, nullptr}));
  EXPECT_NE(withNoValue, keyed(1, {}));
  EXPECT_NE(keyed(1, {}), withNoValue);

  // a copy shares the value
  const auto notANumber = keyed(1, std::numeric_limits<float64_t>::quiet_NaN());
  EXPECT_EQ(notANumber, Var(notANumber));
}

/// @test
/// Finds a map entry by key through findElement and findElementAs, and throws when the key is
/// absent or differs in case.
/// @requirements(SEN-1053)
TEST(Var, findElement)
{
  VarMap theMap = {{"a", 1}, {"b", 2}, {"c", 3}, {"e", "hello"}};

  // find element as Var
  {
    EXPECT_NO_THROW(std::ignore = sen::findElement(theMap, "a", "could not find a in map!"));
    EXPECT_THROW(std::ignore = sen::findElement(theMap, "d", "could not find d in map!"), std::exception);
  }

  // find element as type T
  {
    EXPECT_NO_THROW(std::ignore = sen::findElementAs<int32_t>(theMap, "c", "could not find c in map!"));
    EXPECT_THROW(std::ignore = sen::findElementAs<int32_t>(theMap, "C", "could not find C in map!"), std::exception);
  }
}

/// @test
/// Exchanges the contents of two Vars through swap, across same types, different types, and
/// an empty Var, each side afterwards holds exactly what the other held.
/// @requirements(SEN-1053)
TEST(Var, swap)
{
  // simple
  {
    Var var1(int8_t {1});
    Var var2(int8_t {2});

    var1.swap(var2);
    EXPECT_EQ(var1, Var(int8_t {2}));
    EXPECT_EQ(var2, Var(int8_t {1}));
  }

  // different type
  {
    Var var1(uint8_t {1});
    Var var2(std::string {"hello world"});

    EXPECT_TRUE(var1.holds<uint8_t>());
    EXPECT_FALSE(var1.holds<std::string>());

    var1.swap(var2);

    EXPECT_FALSE(var1.holds<uint8_t>());
    EXPECT_TRUE(var1.holds<std::string>());

    EXPECT_EQ(var1, Var(std::string {"hello world"}));
    EXPECT_EQ(var2, Var(uint8_t {1}));
  }

  // empty type
  {
    Var var1({});
    Var var2(TimeStamp {256});

    EXPECT_TRUE(var1.isEmpty());
    EXPECT_FALSE(var1.holds<TimeStamp>());

    var1.swap(var2);

    EXPECT_FALSE(var1.isEmpty());
    EXPECT_TRUE(var1.holds<TimeStamp>());

    EXPECT_EQ(var1, Var(TimeStamp {256}));
    EXPECT_EQ(var2, Var());
    EXPECT_TRUE(var2.isEmpty());
  }
}

/// @test
/// Reports holdsIntegralValue only for a Var holding an integer and holdsFloatingPointValue
/// only for one holding a floating-point value.
/// @requirements(SEN-1053)
TEST(Var, metaHoldsType)
{
  Var varInt {10};
  EXPECT_TRUE(varInt.holdsIntegralValue());
  EXPECT_FALSE(varInt.holdsFloatingPointValue());

  Var varFloat {10.5};
  EXPECT_FALSE(varFloat.holdsIntegralValue());
  EXPECT_TRUE(varFloat.holdsFloatingPointValue());
}

/// @test
/// Round-trips a generated struct through toVariant, toJson, fromJson, and toValue back to an
/// equal struct.
/// @requirements(SEN-1053)
TEST(Var, jsonStructConversion)
{
  test_type_traits::MyStruct2 myStruct2Original {};

  const auto json = sen::toJson(sen::toVariant(myStruct2Original));

  auto myStruct2Parsed = sen::toValue<test_type_traits::MyStruct2>(sen::fromJson(json));

  EXPECT_EQ(myStruct2Original, myStruct2Parsed);
}

/// @test
/// Round-trips a generated struct through JSON at indentation levels 0, 2, and 4, parsing
/// back to an equal struct at each level.
/// @requirements(SEN-1053)
TEST(Var, jsonIndentation)
{
  test_type_traits::MyStruct2 myStruct2Original {};

  for (int indent = 0; indent <= 4; indent += 2)
  {
    const auto json = sen::toJson(sen::toVariant(myStruct2Original), indent);
    auto myStruct2Parsed = sen::toValue<test_type_traits::MyStruct2>(sen::fromJson(json));
    EXPECT_EQ(myStruct2Original, myStruct2Parsed);
  }
}

/// @test
/// Parses JSON primitives into typed Vars, true to bool, -12345 to int64_t, an array into a
/// VarList with unsigned and signed elements, and null to an empty Var that serializes back to
/// null. BSON input with an unsupported binary type throws.
/// @requirements(SEN-1053)
TEST(Var, jsonPrimitivesAndEdges)
{
  // Bool
  {
    Var var = sen::fromJson("true");
    ASSERT_TRUE(var.holds<bool>());
    EXPECT_EQ(var.get<bool>(), true);
  }

  // Signed Int
  {
    Var var = sen::fromJson("-12345");
    ASSERT_TRUE(var.holds<int64_t>());
    EXPECT_EQ(var.get<int64_t>(), -12345);
  }

  // Array
  {
    Var var = sen::fromJson("[1, -2]");
    ASSERT_TRUE(var.holds<VarList>());
    const auto& list = var.get<VarList>();
    ASSERT_EQ(list.size(), 2U);
    EXPECT_EQ(list[0].get<uint64_t>(), 1);
    EXPECT_EQ(list[1].get<int64_t>(), -2);
  }

  // Null
  {
    Var var = sen::fromJson("null");
    EXPECT_TRUE(var.isEmpty());
    EXPECT_EQ(sen::toJson(var), "null");
  }

  // Unsupported Type
  {
    std::vector<uint8_t> bsonWithBinary = {
      0x12, 0x00, 0x00, 0x00, 0x05, 'x', 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00};
    EXPECT_ANY_THROW(std::ignore = sen::fromBson(bsonWithBinary));
  }
}

/// @test
/// Round-trips a map Var through BSON, CBOR, MsgPack, and UBJSON, each encoding is non-empty
/// and decodes back to an equal Var.
/// @requirements(SEN-1053)
TEST(Var, binaryFormats)
{
  VarMap map;
  map["float"] = Var {float64_t {123.456}};
  map["bool"] = Var {true};
  map["str"] = Var {std::string {"test"}};
  Var var {map};

  // BSON
  {
    auto bin = sen::toBson(var);
    EXPECT_FALSE(bin.empty());
    EXPECT_EQ(var, sen::fromBson(bin));
  }
  // CBOR
  {
    auto bin = sen::toCbor(var);
    EXPECT_FALSE(bin.empty());
    EXPECT_EQ(var, sen::fromCbor(bin));
  }
  // MsgPack
  {
    auto bin = sen::toMsgpack(var);
    EXPECT_FALSE(bin.empty());
    EXPECT_EQ(var, sen::fromMsgpack(bin));
  }
  // UBJson
  {
    auto bin = sen::toUbjson(var);
    EXPECT_FALSE(bin.empty());
    EXPECT_EQ(var, sen::fromUbjson(bin));
  }
}

/// @test
/// Converts an integer Var through checked getCopyAs to bool, string, Duration, and
/// TimeStamp, while VarList, VarMap, and KeyedVar targets throw and monostate stays allowed.
/// In debug builds a checked conversion that would truncate, 300 into uint8_t, dies with the
/// truncation message.
/// @requirements(SEN-1053)
TEST(Var, checkedConversions)
{
  // Unchecked Conversion: Impossible cases
  {
    Var var(10);
    EXPECT_NO_THROW(std::ignore = getCopyAs<std::monostate>(var));
    EXPECT_ANY_THROW(std::ignore = getCopyAs<sen::KeyedVar>(var));
  }

  // Checked Conversions: Safe Cases
  {
    Var var {1};
    EXPECT_EQ((getCopyAs<bool, true>(var)), true);
    EXPECT_EQ((getCopyAs<std::string, true>(var)), "1");
    EXPECT_EQ((getCopyAs<Duration, true>(var).getNanoseconds()), 1);
    EXPECT_EQ((getCopyAs<TimeStamp, true>(var).sinceEpoch().getNanoseconds()), 1);
  }

  // Checked Conversions: Impossible Cases
  {
    const Var var {1};

    EXPECT_ANY_THROW(std::ignore = (getCopyAs<VarList, true>(var)));
    EXPECT_ANY_THROW(std::ignore = (getCopyAs<VarMap, true>(var)));
    EXPECT_ANY_THROW(std::ignore = (getCopyAs<sen::KeyedVar, true>(var)));
    EXPECT_NO_THROW(std::ignore = (getCopyAs<std::monostate, true>(var)));
  }

  // Checked Conversions: Overflow
  {
    const Var var {300};
    EXPECT_THROW(std::ignore = (getCopyAs<uint8_t, true>(var)), std::exception);
  }
}

/// @test
/// The member overload passes its own checkedConversion argument to the free function. It used to
/// drop it, so a caller asking the Var for a checked conversion got an unchecked one.
TEST(Var, theMemberOverloadForwardsTheCheckedArgument)
{
  const Var var {300};

  EXPECT_THROW(std::ignore = (var.getCopyAs<uint8_t, true>()), std::exception);
  EXPECT_EQ((var.getCopyAs<uint8_t, false>()), std::numeric_limits<uint8_t>::max());
}
