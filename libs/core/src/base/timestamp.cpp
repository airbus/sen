// === timestamp.cpp ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/base/timestamp.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/result.h"

// extra cstd
// NOLINTNEXTLINE(hicpp-deprecated-headers,modernize-deprecated-headers)
#include "time.h"  // gmtime_r, localtime_r and timegm are not part of <ctime>

// std
#include <cctype>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <iomanip>
#include <ratio>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>

namespace
{

constexpr std::size_t microsecondsZeroes = 6U;
constexpr std::size_t nanosecondsZeroes = 9U;
constexpr auto format = "%Y-%m-%d %H:%M:%S";
constexpr auto rfc3339Format = "%Y-%m-%dT%H:%M:%S";
constexpr int64_t nanosPerSecond = 1000000000;

/// Floor-divides the total ns count into a (wholeSeconds, subSecondFraction) pair so the
/// sub-second part is always in [0, fractionDen). Plain `%` would yield a negative remainder
/// for pre-epoch timestamps, and `Clock::to_time_t` truncates toward zero rather than toward
/// -infinity; either alone misaligns the printed second from the printed fraction.
struct DecomposedTimestamp
{
  std::time_t wholeSeconds;
  int64_t fraction;  // 0 <= fraction < fractionDen
};

[[nodiscard]] DecomposedTimestamp decompose(sen::Duration timeSinceEpoch, int64_t fractionDen) noexcept
{
  const int64_t totalNanos = std::chrono::duration_cast<std::chrono::nanoseconds>(timeSinceEpoch.toChrono()).count();
  int64_t seconds = totalNanos / nanosPerSecond;
  int64_t remainderNanos = totalNanos % nanosPerSecond;
  if (remainderNanos < 0)
  {
    seconds -= 1;
    remainderNanos += nanosPerSecond;
  }
  const int64_t nanosPerFraction = nanosPerSecond / fractionDen;
  return {static_cast<std::time_t>(seconds), remainderNanos / nanosPerFraction};
}

enum class TimeZoneKind
{
  utc,
  local,
};

[[nodiscard]] std::string formatTimestamp(sen::Duration timeSinceEpoch,
                                          const char* timeFormat,
                                          int fractionalWidth,
                                          int64_t fractionDen,
                                          char fractionSeparator,
                                          std::string_view trailingSuffix,
                                          TimeZoneKind zone) noexcept
{
  const auto [wholeSeconds, fraction] = decompose(timeSinceEpoch, fractionDen);
  tm timeBuffer {};
#ifdef WIN32
  if (zone == TimeZoneKind::utc)
  {
    gmtime_s(&timeBuffer, &wholeSeconds);
  }
  else
  {
    localtime_s(&timeBuffer, &wholeSeconds);
  }
#else
  if (zone == TimeZoneKind::utc)
  {
    std::ignore = gmtime_r(&wholeSeconds, &timeBuffer);
  }
  else
  {
    std::ignore = localtime_r(&wholeSeconds, &timeBuffer);
  }
#endif
  std::stringstream ss;
  ss << std::put_time(&timeBuffer, timeFormat);
  ss << fractionSeparator << std::setw(fractionalWidth) << std::setfill('0') << fraction;
  if (!trailingSuffix.empty())
  {
    ss << trailingSuffix;
  }
  return ss.str();
}

}  // namespace

namespace sen
{

std::string TimeStamp::toUtcString() const
{
  return formatTimestamp(
    timeSinceEpoch_, format, static_cast<int>(microsecondsZeroes), std::micro::den, ' ', {}, TimeZoneKind::utc);
}

std::string TimeStamp::toUtcStringNs() const
{
  return formatTimestamp(
    timeSinceEpoch_, rfc3339Format, static_cast<int>(nanosecondsZeroes), std::nano::den, '.', "Z", TimeZoneKind::utc);
}

std::string TimeStamp::toLocalString() const
{
  return formatTimestamp(
    timeSinceEpoch_, format, static_cast<int>(microsecondsZeroes), std::micro::den, ' ', {}, TimeZoneKind::local);
}

Result<TimeStamp, std::string> TimeStamp::make(const std::string_view iso8601Time)
{
  const auto makeError = [iso8601Time]()
  {
    std::string reason;
    reason.append("error parsing the timestamp '");
    reason.append(iso8601Time);
    reason.append("'. Use the following format '");
    reason.append(format);
    reason.append(" uuuuuu' (the microseconds are optional)");
    return Err(reason);
  };

  // copy: a string_view need not be null-terminated
  std::istringstream ss {std::string(iso8601Time)};

  std::tm t = {};
  ss >> std::get_time(&t, format);
  if (ss.fail())
  {
    return makeError();
  }

  // toUtcString writes the microseconds after the seconds ("YYYY-MM-DD HH:MM:SS uuuuuu"), and
  // get_time stops at the seconds, so read them here: 1-6 digits, as a decimal fraction of a second
  int64_t micros = 0;
  if (ss.peek() == ' ')
  {
    ss.get();
    std::size_t digits = 0;
    for (; digits < microsecondsZeroes && std::isdigit(ss.peek()) != 0; ++digits)
    {
      micros = micros * 10 + (ss.get() - '0');
    }
    if (digits == 0)
    {
      return makeError();
    }
    for (; digits < microsecondsZeroes; ++digits)
    {
      micros *= 10;
    }
  }

  // nothing may follow (e.g. a 7th digit or other trailing text)
  if (ss.peek() != std::char_traits<char>::eof())
  {
    return makeError();
  }

  // the fields are UTC, so the computer's time zone has no part in this
#ifdef _WIN32
  const auto wholeSeconds = _mkgmtime(&t);
  if (wholeSeconds == -1)  // elsewhere -1 is a time, the second before 1970
  {
    return Err("the timestamp '" + std::string(iso8601Time) + "' is outside the times that Windows can convert");
  }
#else
  const auto wholeSeconds = timegm(&t);
#endif

  const auto whole = Duration(std::chrono::system_clock::from_time_t(wholeSeconds).time_since_epoch());
  return Ok(TimeStamp(whole + Duration(std::chrono::microseconds(micros))));
}

}  // namespace sen
