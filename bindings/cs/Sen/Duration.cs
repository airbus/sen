// === Duration.cs =====================================================================================================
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
    /// A length of time on Sen's clock, as C++'s sen::Duration: a count of nanoseconds. .NET's TimeSpan counts
    /// 100-nanosecond ticks, so it cannot carry a rate like 90 Hz exactly; ToTimeSpan is lossy and says so.
    /// </summary>
    public readonly struct Duration : IEquatable<Duration>, IComparable<Duration>
    {
        private const double NanosecondsPerSecond = 1000000000.0;

        /// <summary>A duration of <paramref name="nanoseconds"/> nanoseconds.</summary>
        /// <param name="nanoseconds">The length in nanoseconds; it may be negative.</param>
        public Duration(long nanoseconds)
        {
            Nanoseconds = nanoseconds;
        }

        /// <summary>The number of nanoseconds, as C++'s getNanoseconds().</summary>
        public long Nanoseconds { get; }

        /// <summary>A duration from a number of seconds, truncated toward zero to the nanosecond.</summary>
        /// <param name="seconds">The seconds, within about 292 years either way of zero.</param>
        /// <returns>The duration.</returns>
        /// <exception cref="ArgumentOutOfRangeException">
        /// <paramref name="seconds"/> is NaN, an infinity, or past about 292 years either way.
        /// </exception>
        public static Duration FromSeconds(double seconds)
        {
            double nanoseconds = seconds * NanosecondsPerSecond;
            // The bounds are -2^63 and 2^63; NaN fails both comparisons.
            if (!(nanoseconds >= -9223372036854775808.0 && nanoseconds < 9223372036854775808.0))
            {
                throw new ArgumentOutOfRangeException(nameof(seconds), seconds,
                                                      "a duration counts nanoseconds in a long, about 292 years either way");
            }
            return new Duration((long)nanoseconds);
        }

        /// <summary>The period of a rate, as C++'s fromHertz.</summary>
        /// <param name="hertz">The rate in hertz, above zero.</param>
        /// <returns>One second divided by the rate, truncated toward zero to the nanosecond.</returns>
        /// <exception cref="ArgumentOutOfRangeException">
        /// <paramref name="hertz"/> is NaN, is not above zero, or is so small that its period is past about 292 years.
        /// </exception>
        public static Duration FromHertz(double hertz)
        {
            if (!(hertz > 0.0))
            {
                throw new ArgumentOutOfRangeException(nameof(hertz), hertz, "a rate has a period only above zero");
            }
            return FromSeconds(1.0 / hertz);
        }

        /// <summary>A duration from a TimeSpan, exact: a TimeSpan tick is 100 nanoseconds.</summary>
        /// <param name="span">The span, within about 292 years either way of zero.</param>
        /// <returns>The duration.</returns>
        /// <exception cref="OverflowException">
        /// <paramref name="span"/> is longer than about 292 years, forward or back.
        /// </exception>
        public static Duration FromTimeSpan(TimeSpan span)
        {
            return new Duration(checked(span.Ticks * 100L));
        }

        /// <summary>The number of seconds, as C++'s toSeconds().</summary>
        /// <returns>The duration in seconds.</returns>
        public double ToSeconds()
        {
            return Nanoseconds / NanosecondsPerSecond;
        }

        /// <summary>Converts to a TimeSpan, which loses what is below its 100-nanosecond tick.</summary>
        /// <returns>The duration as a TimeSpan, truncated toward zero to the tick.</returns>
        public TimeSpan ToTimeSpan()
        {
            return TimeSpan.FromTicks(Nanoseconds / 100L);
        }

        /// <summary>Compares this duration with another.</summary>
        /// <param name="other">The duration to compare with.</param>
        /// <returns><see langword="true"/> when the two are the same number of nanoseconds.</returns>
        public bool Equals(Duration other)
        {
            return Nanoseconds == other.Nanoseconds;
        }

        /// <summary>Compares this duration with any object.</summary>
        /// <param name="obj">The object to compare with, or null.</param>
        /// <returns>
        /// <see langword="true"/> when <paramref name="obj"/> is a Duration of the same number of nanoseconds.
        /// </returns>
        public override bool Equals(object? obj)
        {
            return obj is Duration other && Equals(other);
        }

        /// <summary>Hashes the duration.</summary>
        /// <returns>A hash of the number of nanoseconds.</returns>
        public override int GetHashCode()
        {
            return Nanoseconds.GetHashCode();
        }

        /// <summary>Orders by the number of nanoseconds, sign included.</summary>
        /// <param name="other">The duration to compare with.</param>
        /// <returns>
        /// A negative number, zero or a positive number as this duration is less than, equal to or greater than
        /// <paramref name="other"/>.
        /// </returns>
        public int CompareTo(Duration other)
        {
            return Nanoseconds.CompareTo(other.Nanoseconds);
        }

        /// <summary>Writes the duration in seconds, the same in every culture.</summary>
        /// <returns>The seconds followed by "s", as "0.1s".</returns>
        public override string ToString()
        {
            return ToSeconds().ToString("R", CultureInfo.InvariantCulture) + "s";
        }

        /// <summary>Compares two durations.</summary>
        /// <param name="left">The first duration.</param>
        /// <param name="right">The second duration.</param>
        /// <returns><see langword="true"/> when the two are the same number of nanoseconds.</returns>
        public static bool operator ==(Duration left, Duration right)
        {
            return left.Equals(right);
        }

        /// <summary>Compares two durations.</summary>
        /// <param name="left">The first duration.</param>
        /// <param name="right">The second duration.</param>
        /// <returns><see langword="true"/> when the two differ in nanoseconds.</returns>
        public static bool operator !=(Duration left, Duration right)
        {
            return !left.Equals(right);
        }

        /// <summary>Compares two durations.</summary>
        /// <param name="left">The first duration.</param>
        /// <param name="right">The second duration.</param>
        /// <returns>
        /// <see langword="true"/> when <paramref name="left"/> is less than <paramref name="right"/>.
        /// </returns>
        public static bool operator <(Duration left, Duration right)
        {
            return left.Nanoseconds < right.Nanoseconds;
        }

        /// <summary>Compares two durations.</summary>
        /// <param name="left">The first duration.</param>
        /// <param name="right">The second duration.</param>
        /// <returns>
        /// <see langword="true"/> when <paramref name="left"/> is less than or equal to <paramref name="right"/>.
        /// </returns>
        public static bool operator <=(Duration left, Duration right)
        {
            return left.Nanoseconds <= right.Nanoseconds;
        }

        /// <summary>Compares two durations.</summary>
        /// <param name="left">The first duration.</param>
        /// <param name="right">The second duration.</param>
        /// <returns>
        /// <see langword="true"/> when <paramref name="left"/> is greater than <paramref name="right"/>.
        /// </returns>
        public static bool operator >(Duration left, Duration right)
        {
            return left.Nanoseconds > right.Nanoseconds;
        }

        /// <summary>Compares two durations.</summary>
        /// <param name="left">The first duration.</param>
        /// <param name="right">The second duration.</param>
        /// <returns>
        /// <see langword="true"/> when <paramref name="left"/> is greater than or equal to <paramref name="right"/>.
        /// </returns>
        public static bool operator >=(Duration left, Duration right)
        {
            return left.Nanoseconds >= right.Nanoseconds;
        }

        /// <summary>Adds two durations.</summary>
        /// <param name="left">The first duration.</param>
        /// <param name="right">The second duration.</param>
        /// <returns>The sum of the two.</returns>
        public static Duration operator +(Duration left, Duration right)
        {
            return new Duration(left.Nanoseconds + right.Nanoseconds);
        }

        /// <summary>Subtracts one duration from another.</summary>
        /// <param name="left">The duration to subtract from.</param>
        /// <param name="right">The duration to subtract.</param>
        /// <returns><paramref name="left"/> minus <paramref name="right"/>.</returns>
        public static Duration operator -(Duration left, Duration right)
        {
            return new Duration(left.Nanoseconds - right.Nanoseconds);
        }

        /// <summary>
        /// A TimeSpan wherever a Duration is taken, exact as <see cref="FromTimeSpan(TimeSpan)"/> is.
        /// </summary>
        /// <param name="span">The span, within about 292 years either way of zero.</param>
        /// <returns>The duration.</returns>
        /// <exception cref="OverflowException">As for <see cref="FromTimeSpan(TimeSpan)"/>.</exception>
        public static implicit operator Duration(TimeSpan span)
        {
            return FromTimeSpan(span);
        }
    }
}
