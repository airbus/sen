// === ObjectId.cs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen
{
    /// <summary>
    /// An object's identity inside one running session and nothing more: the same object republished, and the
    /// same name in a later life, carry different ids. The name is the key that survives a producer's restart.
    /// </summary>
    public readonly struct ObjectId : IEquatable<ObjectId>
    {
        /// <summary>An id from its number, as C++'s <c>sen::ObjectId</c> holds it.</summary>
        /// <param name="value">The id's number.</param>
        public ObjectId(uint value)
        {
            Value = value;
        }

        /// <summary>The id's number.</summary>
        public uint Value { get; }

        /// <summary>Compares this id with another.</summary>
        /// <param name="other">The id to compare with.</param>
        /// <returns><see langword="true"/> when the two carry the same number.</returns>
        public bool Equals(ObjectId other)
        {
            return Value == other.Value;
        }

        /// <summary>Compares this id with any object.</summary>
        /// <param name="obj">The object to compare with, or null.</param>
        /// <returns><see langword="true"/> when <paramref name="obj"/> is an ObjectId with the same number.</returns>
        public override bool Equals(object? obj)
        {
            return obj is ObjectId other && Equals(other);
        }

        /// <summary>Hashes the id.</summary>
        /// <returns>The number, as an int.</returns>
        public override int GetHashCode()
        {
            return (int)Value;
        }

        /// <summary>Writes the id.</summary>
        /// <returns>The number in decimal.</returns>
        public override string ToString()
        {
            return Value.ToString();
        }

        /// <summary>Compares two ids.</summary>
        /// <param name="left">The first id.</param>
        /// <param name="right">The second id.</param>
        /// <returns><see langword="true"/> when the two carry the same number.</returns>
        public static bool operator ==(ObjectId left, ObjectId right)
        {
            return left.Equals(right);
        }

        /// <summary>Compares two ids.</summary>
        /// <param name="left">The first id.</param>
        /// <param name="right">The second id.</param>
        /// <returns><see langword="true"/> when the two carry different numbers.</returns>
        public static bool operator !=(ObjectId left, ObjectId right)
        {
            return !left.Equals(right);
        }
    }
}
