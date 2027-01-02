// === timestamp_test.cpp ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/timestamp.h"

// google test
#include <gtest/gtest.h>

// extra cstd
// NOLINTNEXTLINE(hicpp-deprecated-headers,modernize-deprecated-headers)
#include "time.h"  // tzset is not part of <ctime>

// std
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>

using sen::Duration;
using sen::TimeStamp;

namespace
{

constexpr Duration::ValueType oneSecond = 1000000000;
constexpr Duration::ValueType halfSecond = 500000000;

/// Sets the time zone of this process; at its end the one from before stands again.
class TimeZone final
{
public:
  explicit TimeZone(const std::string& zone) { set(zone); }

  TimeZone(const TimeZone&) = delete;
  TimeZone(TimeZone&&) = delete;
  TimeZone& operator=(const TimeZone&) = delete;
  TimeZone& operator=(TimeZone&&) = delete;
  ~TimeZone() { set(before_); }

private:
  [[nodiscard]] static std::string zoneNow()
  {
    const char* zone = std::getenv("TZ");
    return zone == nullptr ? "" : zone;
  }

  /// An empty zone takes the computer's own.
  static void set(const std::string& zone)
  {
#ifdef _WIN32
    _putenv_s("TZ", zone.c_str());
    _tzset();
#else
    if (zone.empty())
    {
      unsetenv("TZ");  // NOLINT(misc-include-cleaner)
    }
    else
    {
      setenv("TZ", zone.c_str(), 1);  // NOLINT(misc-include-cleaner)
    }
    tzset();
#endif
  }

  std::string before_ = zoneNow();
};

}  // namespace

/// @test
/// Default-constructs at the epoch, reporting zero nanoseconds since epoch and equality with another
/// default-constructed TimeStamp.
/// @requirements(SEN-1050)
TEST(Timestamp, basics)
{
  const TimeStamp ts;
  EXPECT_EQ(ts.sinceEpoch().getNanoseconds(), 0);
  EXPECT_EQ(ts, TimeStamp {});
}

/// @test
/// Returns through sinceEpoch the exact Duration the timestamp was constructed from.
/// @requirements(SEN-1050)
TEST(Timestamp, get_time_since_epoch)
{
  const Duration tse(std::chrono::seconds(1));
  const TimeStamp ts(tse);
  EXPECT_EQ(ts.sinceEpoch(), tse);
}

/// @test
/// Compares timestamps by their duration since the epoch: equal durations are equal and satisfy both
/// inclusive orderings, a later timestamp is strictly greater, and an earlier one strictly less.
/// @requirements(SEN-1050)
TEST(Timestamp, comparisons)
{
  TimeStamp timestamp1(Duration(std::chrono::seconds(1)));
  TimeStamp timestamp2(Duration(std::chrono::seconds(1)));
  TimeStamp timestamp3(Duration(std::chrono::milliseconds(500)));
  TimeStamp timestamp4(Duration(std::chrono::milliseconds(500)));

  EXPECT_TRUE(timestamp1 == timestamp2);
  EXPECT_FALSE(timestamp1 != timestamp2);

  EXPECT_TRUE(timestamp1 != timestamp3);
  EXPECT_FALSE(timestamp1 == timestamp3);

  EXPECT_TRUE(timestamp1 > timestamp3);
  EXPECT_TRUE(timestamp1 >= timestamp3);
  EXPECT_TRUE(timestamp1 >= timestamp2);

  EXPECT_TRUE(timestamp3 < timestamp1);
  EXPECT_TRUE(timestamp3 <= timestamp1);
  EXPECT_TRUE(timestamp3 <= timestamp4);

  EXPECT_EQ(timestamp1, timestamp2);
  EXPECT_NE(timestamp1, timestamp3);
  EXPECT_GT(timestamp1, timestamp3);
  EXPECT_GE(timestamp1, timestamp3);
  EXPECT_GE(timestamp1, timestamp2);

  EXPECT_NE(timestamp2, timestamp3);
  EXPECT_NE(timestamp2, timestamp4);
  EXPECT_EQ(timestamp2, timestamp1);
  EXPECT_GT(timestamp2, timestamp3);
  EXPECT_GE(timestamp2, timestamp3);

  EXPECT_LT(timestamp3, timestamp1);
  EXPECT_LE(timestamp3, timestamp1);
  EXPECT_LE(timestamp3, timestamp4);
  EXPECT_GE(timestamp3, timestamp4);
  EXPECT_EQ(timestamp3, timestamp4);
}

/// @test
/// Advances in place through operator+= by a chrono-based and then a raw-nanosecond Duration,
/// accumulating both into the nanoseconds since epoch.
/// @requirements(SEN-1050)
TEST(Timestamp, operator_plus_equal)
{
  TimeStamp timestamp(Duration(std::chrono::seconds(1)));

  timestamp += Duration(std::chrono::milliseconds(500));
  EXPECT_EQ(timestamp.sinceEpoch().getNanoseconds(), oneSecond + halfSecond);

  timestamp += Duration(500);

  EXPECT_EQ(timestamp.sinceEpoch().getNanoseconds(), oneSecond + halfSecond + 500);
}

/// @test
/// Rewinds in place through operator-= by a chrono-based and then a raw-nanosecond Duration,
/// subtracting both from the nanoseconds since epoch.
/// @requirements(SEN-1050)
TEST(Timestamp, operator_minus_equal)
{
  TimeStamp timestamp(Duration(std::chrono::seconds(1)));

  timestamp -= Duration(std::chrono::milliseconds(500));
  EXPECT_EQ(timestamp.sinceEpoch().getNanoseconds(), oneSecond - halfSecond);

  timestamp -= Duration(500);

  EXPECT_EQ(timestamp.sinceEpoch().getNanoseconds(), oneSecond - halfSecond - 500);
}

/// @test
/// Adds a Duration through operator+, yielding a timestamp whose nanoseconds since epoch are the sum.
/// @requirements(SEN-1050)
TEST(Timestamp, operator_plus)
{
  const auto lhs = TimeStamp(Duration(std::chrono::seconds(1)));
  const auto result = lhs + Duration(std::chrono::milliseconds(500));
  EXPECT_EQ(result.sinceEpoch().getNanoseconds(), oneSecond + halfSecond);
}

/// @test
/// Subtracts a Duration through operator-, yielding a timestamp whose nanoseconds since epoch are the
/// difference.
/// @requirements(SEN-1050)
TEST(Timestamp, operator_minus)
{
  const auto lhs = TimeStamp(Duration(std::chrono::seconds(1)));
  const auto result = lhs - Duration(std::chrono::milliseconds(500));
  EXPECT_EQ(result.sinceEpoch().getNanoseconds(), oneSecond - halfSecond);
}

/// @test
/// Subtracts one timestamp from another, yielding the Duration between the two.
/// @requirements(SEN-1050)
TEST(Timestamp, operator_minus_timestamp)
{
  const auto lhs = TimeStamp(Duration(std::chrono::seconds(1)));
  const auto result = lhs - TimeStamp(Duration(std::chrono::milliseconds(500)));
  EXPECT_EQ(result.getNanoseconds(), oneSecond - halfSecond);
}

/// @test
/// Formats as a UTC date-time string with a trailing microsecond field, the epoch printing as
/// 1970-01-01 00:00:00 000000 and one second later as 1970-01-01 00:00:01 000000.
/// @requirements(SEN-1050)
TEST(Timestamp, to_utc_string)
{
  const TimeStamp ts;
  EXPECT_EQ(ts.toUtcString(), "1970-01-01 00:00:00 000000");

  const TimeStamp ts2(Duration(std::chrono::seconds(1)));
  EXPECT_EQ(ts2.toUtcString(), "1970-01-01 00:00:01 000000");
}

/// @test
/// Formats the epoch as a 26-character local-time string whose last seven characters are the
/// space-prefixed zero microsecond field.
/// @requirements(SEN-1050)
TEST(Timestamp, to_local_string)
{
  const TimeStamp ts;
  const std::string localStr = ts.toLocalString();

  EXPECT_EQ(localStr.length(), 26);
  EXPECT_EQ(localStr.substr(19, 7), " 000000");
}

/// @test
/// Formats epoch and post-epoch timestamps as RFC-3339 UTC strings with nine nanosecond digits,
/// 1.500000001 seconds printing as 1970-01-01T00:00:01.500000001Z.
TEST(Timestamp, to_utc_string_ns_epoch_and_post_epoch)
{
  const TimeStamp ts;
  EXPECT_EQ(ts.toUtcStringNs(), "1970-01-01T00:00:00.000000000Z");

  const TimeStamp ts2(Duration(std::chrono::nanoseconds(int64_t {1500000001})));
  EXPECT_EQ(ts2.toUtcStringNs(), "1970-01-01T00:00:01.500000001Z");
}

/// @test
/// Formats pre-epoch timestamps with a floor-divided whole second and a non-negative sub-second field,
/// minus 1.5 seconds printing as 1969-12-31T23:59:58.500000000Z and minus one nanosecond as
/// 1969-12-31T23:59:59.999999999Z.
TEST(Timestamp, to_utc_string_ns_pre_epoch_floor_divides_correctly)
{
  // -1.5s from epoch = 1969-12-31T23:59:58.500000000Z
  const TimeStamp ts(Duration(std::chrono::nanoseconds(int64_t {-1500000000})));
  EXPECT_EQ(ts.toUtcStringNs(), "1969-12-31T23:59:58.500000000Z");

  // -1ns from epoch = 1969-12-31T23:59:59.999999999Z
  const TimeStamp ts2(Duration(std::chrono::nanoseconds(int64_t {-1})));
  EXPECT_EQ(ts2.toUtcStringNs(), "1969-12-31T23:59:59.999999999Z");
}

/// @test
/// Keeps sub-microsecond digits in toUtcStringNs, 123 nanoseconds past the epoch printing as
/// 1970-01-01T00:00:00.000000123Z.
TEST(Timestamp, to_utc_string_ns_sub_microsecond_precision)
{
  // 123 ns past epoch.
  const TimeStamp ts(Duration(std::chrono::nanoseconds(int64_t {123})));
  EXPECT_EQ(ts.toUtcStringNs(), "1970-01-01T00:00:00.000000123Z");
}

/// @test
/// Formats a pre-epoch timestamp in toUtcString as a whole second with a non-negative fraction, minus
/// 1.5 seconds printing as 1969-12-31 23:59:58 500000.
TEST(Timestamp, to_utc_string_pre_epoch)
{
  // -1.5s -> 1969-12-31 23:59:58 500000
  const TimeStamp ts(Duration(std::chrono::microseconds(int64_t {-1500000})));
  EXPECT_EQ(ts.toUtcString(), "1969-12-31 23:59:58 500000");
}

/// @test
/// Rejects a malformed date string in TimeStamp::make, returning a non-ok result.
/// @requirements(SEN-1050)
TEST(Timestamp, make_invalid)
{
  const auto res = TimeStamp::make("invalid-date-format");
  EXPECT_FALSE(res.isOk());
}

/// @test
/// Parses the epoch string 1970-01-01 00:00:00 in TimeStamp::make, yielding a timestamp of zero
/// nanoseconds since epoch.
/// @requirements(SEN-1050)
TEST(Timestamp, make_valid)
{
  const auto res = TimeStamp::make("1970-01-01 00:00:00");
  EXPECT_TRUE(res.isOk());

  if (res.isOk())
  {
    EXPECT_EQ(res.getValue<>().sinceEpoch().getNanoseconds(), 0);
  }
}

/// @test
/// Reads a text as UTC in any time zone, the first hours of 1970 and a summer day included.
/// @requirements(SEN-1050)
TEST(Timestamp, make_reads_utc_in_any_time_zone)
{
  for (const auto* name: {"UTC0", "CET-1", "EST5EDT", "Europe/London"})
  {
    const TimeZone zone(name);
    for (const auto& [text, seconds]: {std::pair {"1970-01-01 00:00:00", int64_t {0}},
                                       std::pair {"1970-01-01 00:04:00", int64_t {240}},
                                       std::pair {"2024-07-01 12:00:00", int64_t {1719835200}}})
    {
      const auto read = TimeStamp::make(text);
      ASSERT_TRUE(read.isOk()) << text << " in " << name;
      EXPECT_EQ(read.getValue().sinceEpoch().getNanoseconds(), seconds * oneSecond) << text << " in " << name;
    }
  }
}

/// @test
/// A time before 1970 is an error on Windows, which cannot convert it, and is read on every other system.
/// @requirements(SEN-1050)
TEST(Timestamp, make_reads_a_time_before_1970_where_the_system_can)
{
  const auto read = TimeStamp::make("1969-12-31 00:00:00");
#ifdef _WIN32
  EXPECT_TRUE(read.isError());
#else
  ASSERT_TRUE(read.isOk());
  EXPECT_EQ(read.getValue().sinceEpoch().getNanoseconds(), -86400 * oneSecond);
#endif
}

/// @test
/// Parses the space-separated microsecond fraction emitted by toUtcString, keeping the fraction
/// instead of dropping it (013353 microseconds is 13353000 nanoseconds).
/// @requirements(SEN-1050)
TEST(Timestamp, make_parses_microsecond_fraction)
{
  const auto withoutFraction = TimeStamp::make("2026-12-10 10:26:22");
  const auto withFraction = TimeStamp::make("2026-12-10 10:26:22 013353");
  ASSERT_TRUE(withoutFraction.isOk());
  ASSERT_TRUE(withFraction.isOk());

  EXPECT_EQ(withFraction.getValue<>().sinceEpoch().getNanoseconds() % oneSecond, 13353000);
  EXPECT_EQ(withFraction.getValue<>() - withoutFraction.getValue<>(),
            Duration(std::chrono::nanoseconds(int64_t {13353000})));
}

/// @test
/// Rejects a microsecond field that is empty, longer than six digits or not numeric, and any text
/// after it, in TimeStamp::make.
/// @requirements(SEN-1050)
TEST(Timestamp, make_rejects_malformed_microsecond_fraction)
{
  for (const char* text: {"2026-12-10 10:26:22 ",
                          "2026-12-10 10:26:22 0133531",
                          "2026-12-10 10:26:22 abc",
                          "2026-12-10 10:26:22 013353 junk",
                          "2026-12-10 10:26:22junk"})
  {
    EXPECT_FALSE(TimeStamp::make(text).isOk()) << text;
  }
}

/// @test
/// Reads only the characters inside the string_view given to TimeStamp::make, not up to the next
/// null: a view that ends before more digits or a fraction in its buffer parses as if they were absent.
/// @requirements(SEN-1050)
TEST(Timestamp, make_stops_at_the_end_of_a_non_null_terminated_view)
{
  constexpr std::string_view withMicrosecondsAndTrailingDigits = "2026-12-10 10:26:22 013353999";  // Null terminated
  constexpr std::string_view withMicroseconds =
    withMicrosecondsAndTrailingDigits.substr(0, 26);  // "2026-12-10 10:26:22 013353" - Not null terminated
  constexpr std::string_view secondsOnly =
    withMicrosecondsAndTrailingDigits.substr(0, 19);  // "2026-12-10 10:26:22" - Not null terminated

  // a valid timestamp followed by more digits: reading past the view would see a 9-digit fraction
  const auto withMicrosecondsTimeStamp = TimeStamp::make(withMicroseconds);
  ASSERT_TRUE(withMicrosecondsTimeStamp.isOk());
  EXPECT_EQ(withMicrosecondsTimeStamp.getValue<>(), TimeStamp::make("2026-12-10 10:26:22 013353").getValue<>());

  // a view that ends at the seconds: reading past it would pick up the fraction
  const auto secondsOnlyTimestamp = TimeStamp::make(secondsOnly);
  ASSERT_TRUE(secondsOnlyTimestamp.isOk());
  EXPECT_EQ(secondsOnlyTimestamp.getValue<>(), TimeStamp::make("2026-12-10 10:26:22").getValue<>());
}
