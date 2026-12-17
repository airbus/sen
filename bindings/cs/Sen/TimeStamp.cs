// === TimeStamp.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Globalization;

namespace Sen
{
    /// <summary>
    /// A point in time on Sen's clock, as C++'s sen::TimeStamp: nanoseconds since 1970-01-01 00:00:00 UTC. Under
    /// virtual time it is the kernel's time and not the clock on the wall.
    /// </summary>
    public readonly struct TimeStamp : IEquatable<TimeStamp>, IComparable<TimeStamp>
    {
        private const long NanosecondsPerSecond = 1000000000L;
        private static readonly DateTime Epoch = new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc);

        /// <summary>A time stamp from nanoseconds since 1970-01-01 00:00:00 UTC.</summary>
        /// <param name="nanosecondsSinceEpoch">The nanoseconds since the epoch; negative before it.</param>
        public TimeStamp(long nanosecondsSinceEpoch)
        {
            NanosecondsSinceEpoch = nanosecondsSinceEpoch;
        }

        /// <summary>A time stamp from the time since the epoch, as C++'s TimeStamp(Duration).</summary>
        /// <param name="sinceEpoch">The time since the epoch; negative before it.</param>
        public TimeStamp(Duration sinceEpoch)
        {
            NanosecondsSinceEpoch = sinceEpoch.Nanoseconds;
        }

        /// <summary>The nanoseconds since 1970-01-01 00:00:00 UTC.</summary>
        public long NanosecondsSinceEpoch { get; }

        /// <summary>The time since the epoch, as C++'s sinceEpoch().</summary>
        public Duration SinceEpoch
        {
            get { return new Duration(NanosecondsSinceEpoch); }
        }

        /// <summary>
        /// Converts the time since the epoch to a TimeSpan, which loses what is below its 100-nanosecond tick.
        /// </summary>
        /// <returns>The time since the epoch as a TimeSpan, truncated toward zero to the tick.</returns>
        public TimeSpan ToTimeSpan()
        {
            return TimeSpan.FromTicks(NanosecondsSinceEpoch / 100L);
        }

        /// <summary>Writes the time in UTC to the microsecond, as C++'s toUtcString().</summary>
        /// <returns>The date and time, as "1970-01-01 00:00:01 000000", the last six digits the microseconds.</returns>
        public string ToUtcString()
        {
            return Format(false, false);
        }

        /// <summary>Writes the time in UTC to the nanosecond, as C++'s toUtcStringNs().</summary>
        /// <returns>The date and time, as "1970-01-01T00:00:01.500000001Z".</returns>
        public string ToUtcStringNs()
        {
            return Format(false, true);
        }

        /// <summary>Writes the time in this machine's time zone, as C++'s toLocalString().</summary>
        /// <returns>The date and time in the form of <see cref="ToUtcString"/>.</returns>
        public string ToLocalString()
        {
            return Format(true, false);
        }

        /// <summary>Compares this time stamp with another.</summary>
        /// <param name="other">The time stamp to compare with.</param>
        /// <returns><see langword="true"/> when the two are the same instant.</returns>
        public bool Equals(TimeStamp other)
        {
            return NanosecondsSinceEpoch == other.NanosecondsSinceEpoch;
        }

        /// <summary>Compares this time stamp with any object.</summary>
        /// <param name="obj">The object to compare with, or null.</param>
        /// <returns><see langword="true"/> when <paramref name="obj"/> is a TimeStamp at the same instant.</returns>
        public override bool Equals(object? obj)
        {
            return obj is TimeStamp other && Equals(other);
        }

        /// <summary>Hashes the time stamp.</summary>
        /// <returns>A hash of the nanoseconds since the epoch.</returns>
        public override int GetHashCode()
        {
            return NanosecondsSinceEpoch.GetHashCode();
        }

        /// <summary>Orders time stamps by instant: the later compares greater.</summary>
        /// <param name="other">The time stamp to compare with.</param>
        /// <returns>
        /// A negative number, zero or a positive number as this time stamp is earlier than, the same as or later than
        /// <paramref name="other"/>.
        /// </returns>
        public int CompareTo(TimeStamp other)
        {
            return NanosecondsSinceEpoch.CompareTo(other.NanosecondsSinceEpoch);
        }

        /// <summary>Writes the time in UTC to the nanosecond.</summary>
        /// <returns>The form of <see cref="ToUtcStringNs"/>, which loses nothing.</returns>
        public override string ToString()
        {
            return ToUtcStringNs();
        }

        /// <summary>Compares two time stamps.</summary>
        /// <param name="left">The first time stamp.</param>
        /// <param name="right">The second time stamp.</param>
        /// <returns><see langword="true"/> when the two are the same instant.</returns>
        public static bool operator ==(TimeStamp left, TimeStamp right)
        {
            return left.Equals(right);
        }

        /// <summary>Compares two time stamps.</summary>
        /// <param name="left">The first time stamp.</param>
        /// <param name="right">The second time stamp.</param>
        /// <returns><see langword="true"/> when the two are different instants.</returns>
        public static bool operator !=(TimeStamp left, TimeStamp right)
        {
            return !left.Equals(right);
        }

        /// <summary>Compares two time stamps.</summary>
        /// <param name="left">The first time stamp.</param>
        /// <param name="right">The second time stamp.</param>
        /// <returns>
        /// <see langword="true"/> when <paramref name="left"/> is earlier than <paramref name="right"/>.
        /// </returns>
        public static bool operator <(TimeStamp left, TimeStamp right)
        {
            return left.NanosecondsSinceEpoch < right.NanosecondsSinceEpoch;
        }

        /// <summary>Compares two time stamps.</summary>
        /// <param name="left">The first time stamp.</param>
        /// <param name="right">The second time stamp.</param>
        /// <returns>
        /// <see langword="true"/> when <paramref name="left"/> is not later than <paramref name="right"/>.
        /// </returns>
        public static bool operator <=(TimeStamp left, TimeStamp right)
        {
            return left.NanosecondsSinceEpoch <= right.NanosecondsSinceEpoch;
        }

        /// <summary>Compares two time stamps.</summary>
        /// <param name="left">The first time stamp.</param>
        /// <param name="right">The second time stamp.</param>
        /// <returns>
        /// <see langword="true"/> when <paramref name="left"/> is later than <paramref name="right"/>.
        /// </returns>
        public static bool operator >(TimeStamp left, TimeStamp right)
        {
            return left.NanosecondsSinceEpoch > right.NanosecondsSinceEpoch;
        }

        /// <summary>Compares two time stamps.</summary>
        /// <param name="left">The first time stamp.</param>
        /// <param name="right">The second time stamp.</param>
        /// <returns>
        /// <see langword="true"/> when <paramref name="left"/> is not earlier than <paramref name="right"/>.
        /// </returns>
        public static bool operator >=(TimeStamp left, TimeStamp right)
        {
            return left.NanosecondsSinceEpoch >= right.NanosecondsSinceEpoch;
        }

        /// <summary>Adds a duration to a time stamp.</summary>
        /// <param name="time">The time stamp.</param>
        /// <param name="duration">The duration to add; a negative one gives an earlier time.</param>
        /// <returns>The time stamp plus the duration.</returns>
        public static TimeStamp operator +(TimeStamp time, Duration duration)
        {
            return new TimeStamp(time.NanosecondsSinceEpoch + duration.Nanoseconds);
        }

        /// <summary>Subtracts a duration from a time stamp.</summary>
        /// <param name="time">The time stamp.</param>
        /// <param name="duration">The duration to subtract; a negative one gives a later time.</param>
        /// <returns>The time stamp minus the duration.</returns>
        public static TimeStamp operator -(TimeStamp time, Duration duration)
        {
            return new TimeStamp(time.NanosecondsSinceEpoch - duration.Nanoseconds);
        }

        /// <summary>The duration between two time stamps.</summary>
        /// <param name="later">The time stamp to measure to.</param>
        /// <param name="earlier">The time stamp to measure from.</param>
        /// <returns>
        /// The duration from <paramref name="earlier"/> to <paramref name="later"/>, negative when
        /// <paramref name="later"/> is before <paramref name="earlier"/>.
        /// </returns>
        public static Duration operator -(TimeStamp later, TimeStamp earlier)
        {
            return new Duration(later.NanosecondsSinceEpoch - earlier.NanosecondsSinceEpoch);
        }

        // The seconds are floored, so the part below a second is never negative before the epoch, as in C++.
        private string Format(bool local, bool toTheNanosecond)
        {
            long seconds = NanosecondsSinceEpoch / NanosecondsPerSecond;
            long rest = NanosecondsSinceEpoch % NanosecondsPerSecond;
            if (rest < 0L)
            {
                seconds -= 1L;
                rest += NanosecondsPerSecond;
            }
            DateTime whole = Epoch.AddTicks(seconds * TimeSpan.TicksPerSecond);
            if (local)
            {
                whole = whole.ToLocalTime();
            }
            if (toTheNanosecond)
            {
                return whole.ToString("yyyy-MM-dd'T'HH:mm:ss", CultureInfo.InvariantCulture) + "."
                       + rest.ToString("D9", CultureInfo.InvariantCulture) + "Z";
            }
            return whole.ToString("yyyy-MM-dd HH:mm:ss", CultureInfo.InvariantCulture) + " "
                   + (rest / 1000L).ToString("D6", CultureInfo.InvariantCulture);
        }
    }
}
