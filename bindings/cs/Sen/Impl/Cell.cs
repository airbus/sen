// === Cell.cs =========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Sen.Interop;

namespace Sen.Impl
{
    /// <summary>
    /// One property's value as the store holds it, handed to the code that writes it into a row's field: a cursor over
    /// the bytes where they lie, or over a copy the runtime's byte store keeps.
    /// </summary>
    [EditorBrowsable(EditorBrowsableState.Never)]
    public readonly struct Cell
    {
        private readonly ByteStore store_;
        private readonly IntPtr address_;
        private readonly int length_;

        internal Cell(ByteStore store, IntPtr address, int length)
        {
            store_ = store;
            address_ = address;
            length_ = length;
        }

        /// <summary>The value's wire bytes, where the store holds them. Every multi-byte read of them is unaligned.</summary>
        internal ReadOnlySpan<byte> Wire
        {
            get { return Memory.Span<byte>(address_, length_); }
        }

        /// <summary>For tests only: a fixed-width value, read unaligned because the encoding pads nothing.</summary>
        internal T Read<T>()
            where T : unmanaged
        {
            ReadOnlySpan<byte> wire = Wire;
            if (wire.Length < Unsafe.SizeOf<T>())
            {
                throw new SenException(SenErrorKind.Internal,
                                       "a cell of " + wire.Length + " bytes cannot hold a " + typeof(T).Name);
            }
            return Unsafe.ReadUnaligned<T>(ref MemoryMarshal.GetReference(wire));
        }

        /// <summary>A cursor over the bytes where the store holds them, for a value that points into none of them.</summary>
        /// <returns>A cursor that reads no string or sequence.</returns>
        public WireCursor Cursor()
        {
            return new WireCursor(Wire);
        }

        /// <summary>
        /// The bytes copied into the runtime's byte store and a cursor over the copy, for a value holding a string or
        /// a sequence, which points into the copy and so outlives the cycle.
        /// </summary>
        /// <returns>A cursor over the copy.</returns>
        public WireCursor Keep()
        {
            int at = store_.Append(Wire);
            return new WireCursor(store_.Array, at, length_);
        }

        /// <summary>For tests only: a string, a byte count then the bytes, copied into the runtime's byte store.</summary>
        internal Utf8Ref AsUtf8()
        {
            ReadOnlySpan<byte> wire = Wire;
            int count = (int)Unsafe.ReadUnaligned<uint>(ref MemoryMarshal.GetReference(wire));
            int at = store_.Append(wire.Slice(sizeof(uint), count));
            return new Utf8Ref(store_.Array, at, count);
        }

        /// <summary>For tests only: a sequence of fixed-width elements, a count then the elements, copied into the byte store.</summary>
        internal Slice<T> AsSlice<T>()
            where T : unmanaged
        {
            ReadOnlySpan<byte> wire = Wire;
            int count = (int)Unsafe.ReadUnaligned<uint>(ref MemoryMarshal.GetReference(wire));
            int bytes = count * Unsafe.SizeOf<T>();
            int at = store_.Append(wire.Slice(sizeof(uint), bytes));
            return new Slice<T>(store_.Array, at, count);
        }
    }
}
