// === Deadline.cs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen
{
    /// <summary>
    /// A bound on a call, counted from the call on the calling component's clock, which under virtual time is
    /// the kernel's. <see cref="Default"/> leaves the bound to Sen, which sets none.
    /// </summary>
    public readonly struct Deadline : IEquatable<Deadline>
    {
        private readonly long nanoseconds_;

        private Deadline(long nanoseconds)
        {
            nanoseconds_ = nanoseconds;
        }

        /// <summary>Leaves the bound to Sen.</summary>
        public static Deadline Default
        {
            get { return new Deadline(0L); }
        }

        /// <summary>A bound of <paramref name="duration"/> from the call.</summary>
        /// <param name="duration">The bound, above zero.</param>
        /// <returns>The deadline.</returns>
        /// <exception cref="ArgumentOutOfRangeException">
        /// <paramref name="duration"/> is zero or negative: a deadline that has already expired is not a bound, and
        /// <see cref="Default"/> is how to leave the bound to Sen.
        /// </exception>
        public static Deadline Of(Duration duration)
        {
            if (duration.Nanoseconds <= 0L)
            {
                throw new ArgumentOutOfRangeException(
                    nameof(duration), duration.Nanoseconds,
                    "a deadline is a positive duration; Deadline.Default is how to ask for Sen's own");
            }
            return new Deadline(duration.Nanoseconds);
        }

        /// <summary>Whether this leaves Sen its own bound.</summary>
        public bool IsDefault
        {
            get { return nanoseconds_ == 0L; }
        }

        /// <summary>The bound as a duration; zero when this is <see cref="Default"/>.</summary>
        public Duration Timeout
        {
            get { return new Duration(nanoseconds_); }
        }

        internal long Nanoseconds
        {
            get { return nanoseconds_; }
        }

        /// <summary>Compares this deadline with another.</summary>
        /// <param name="other">The deadline to compare with.</param>
        /// <returns><see langword="true"/> when the two are the same bound, or both <see cref="Default"/>.</returns>
        public bool Equals(Deadline other)
        {
            return nanoseconds_ == other.nanoseconds_;
        }

        /// <summary>Compares this deadline with any object.</summary>
        /// <param name="obj">The object to compare with, or null.</param>
        /// <returns><see langword="true"/> when <paramref name="obj"/> is a Deadline equal to this one.</returns>
        public override bool Equals(object? obj)
        {
            return obj is Deadline && Equals((Deadline)obj);
        }

        /// <summary>Hashes the bound.</summary>
        /// <returns>A hash of the bound in nanoseconds.</returns>
        public override int GetHashCode()
        {
            return nanoseconds_.GetHashCode();
        }

        /// <summary>Writes the deadline as the call that builds it.</summary>
        /// <returns>"Deadline.Default", or for a bound a form such as "Deadline.Of(0.1s)".</returns>
        public override string ToString()
        {
            return IsDefault ? "Deadline.Default" : "Deadline.Of(" + Timeout + ")";
        }

        /// <summary>Compares two deadlines.</summary>
        /// <param name="left">The first deadline.</param>
        /// <param name="right">The second deadline.</param>
        /// <returns><see langword="true"/> when the two are the same bound, or both <see cref="Default"/>.</returns>
        public static bool operator ==(Deadline left, Deadline right)
        {
            return left.Equals(right);
        }

        /// <summary>Compares two deadlines.</summary>
        /// <param name="left">The first deadline.</param>
        /// <param name="right">The second deadline.</param>
        /// <returns><see langword="true"/> when the two are different bounds.</returns>
        public static bool operator !=(Deadline left, Deadline right)
        {
            return !left.Equals(right);
        }
    }
}
