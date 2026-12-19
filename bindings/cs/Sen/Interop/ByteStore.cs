// === ByteStore.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen.Interop
{
    /// <summary>
    /// Where a row's strings and sequences live. Bytes once written are never rewritten: a value that moves is
    /// appended and the old bytes are abandoned, so a row copied out keeps reading the bytes it was copied with.
    /// </summary>
    internal sealed class ByteStore
    {
        private const int InitialCapacity = 1024;

        private byte[] bytes_ = new byte[InitialCapacity];
        private int used_;

        internal byte[] Array
        {
            get { return bytes_; }
        }

        internal int Used
        {
            get { return used_; }
        }

        internal int Capacity
        {
            get { return bytes_.Length; }
        }

        internal bool Fits(int length)
        {
            return used_ + length <= bytes_.Length;
        }

        /// <summary>Copies the bytes in and answers where they landed. The caller has already checked they fit.</summary>
        internal int Append(ReadOnlySpan<byte> value)
        {
            if (!Fits(value.Length))
            {
                throw new InvalidOperationException("the byte store was not grown before a value that does not fit");
            }
            int at = used_;
            value.CopyTo(new Span<byte>(bytes_, at, value.Length));
            used_ += value.Length;
            return at;
        }

        /// <summary>
        /// A fresh array for the live values to be written into. The old one is left to whatever still points at
        /// it, which is what keeps a copied row readable; the caller re-reads every live value into the new one.
        /// </summary>
        internal void Rehome(int liveBytes, int wanted)
        {
            long capacity = (long)liveBytes + wanted;
            capacity = capacity < InitialCapacity ? InitialCapacity : capacity * 2L;
            if (capacity > int.MaxValue)
            {
                throw new InvalidOperationException("the byte store cannot hold this subscription's values");
            }
            bytes_ = new byte[(int)capacity];
            used_ = 0;
        }
    }
}
