// === WireCursor.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Buffers.Binary;
using System.ComponentModel;
using System.Diagnostics.CodeAnalysis;

namespace Sen.Impl
{
    /// <summary>
    /// Reads Sen's wire encoding for the generated decoders, checked against what is left and little-endian whatever
    /// the host. Only a cursor over kept bytes can hand out strings and sequences, which point into them.
    /// </summary>
    [EditorBrowsable(EditorBrowsableState.Never)]
    public ref struct WireCursor
    {
        private readonly ReadOnlySpan<byte> bytes_;
        private readonly byte[]? kept_;
        private readonly int base_;
        private int at_;

        /// <summary>A cursor over bytes the runtime kept: a value read here may point into them.</summary>
        /// <param name="kept">The array that holds the bytes; not null.</param>
        /// <param name="offset">Where the bytes start in <paramref name="kept"/>.</param>
        /// <param name="length">How many bytes the cursor reads.</param>
        /// <exception cref="ArgumentNullException"><paramref name="kept"/> is null.</exception>
        /// <exception cref="ArgumentOutOfRangeException">The range is outside <paramref name="kept"/>.</exception>
        public WireCursor(byte[] kept, int offset, int length)
        {
            if (kept == null)
            {
                throw new ArgumentNullException(nameof(kept));
            }
            bytes_ = new ReadOnlySpan<byte>(kept, offset, length);
            kept_ = kept;
            base_ = offset;
            at_ = 0;
        }

        internal WireCursor(ReadOnlySpan<byte> inPlace)
        {
            bytes_ = inPlace;
            kept_ = null;
            base_ = 0;
            at_ = 0;
        }

        /// <summary>The bytes not yet read.</summary>
        public int Remaining
        {
            get { return bytes_.Length - at_; }
        }

        /// <summary>Reads one byte.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 1 byte is left.</exception>
        public byte ReadUInt8()
        {
            Need(1);
            return bytes_[at_++];
        }

        /// <summary>Reads one byte, non-zero true.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 1 byte is left.</exception>
        public bool ReadBool()
        {
            return ReadUInt8() != 0;
        }

        /// <summary>Reads a signed 16-bit integer, little-endian.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 2 bytes are left.</exception>
        public short ReadInt16()
        {
            Need(2);
            short value = BinaryPrimitives.ReadInt16LittleEndian(bytes_.Slice(at_));
            at_ += 2;
            return value;
        }

        /// <summary>Reads an unsigned 16-bit integer, little-endian.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 2 bytes are left.</exception>
        public ushort ReadUInt16()
        {
            Need(2);
            ushort value = BinaryPrimitives.ReadUInt16LittleEndian(bytes_.Slice(at_));
            at_ += 2;
            return value;
        }

        /// <summary>Reads a signed 32-bit integer, little-endian.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 4 bytes are left.</exception>
        public int ReadInt32()
        {
            Need(4);
            int value = BinaryPrimitives.ReadInt32LittleEndian(bytes_.Slice(at_));
            at_ += 4;
            return value;
        }

        /// <summary>Reads an unsigned 32-bit integer, little-endian.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 4 bytes are left.</exception>
        public uint ReadUInt32()
        {
            Need(4);
            uint value = BinaryPrimitives.ReadUInt32LittleEndian(bytes_.Slice(at_));
            at_ += 4;
            return value;
        }

        /// <summary>Reads a signed 64-bit integer, little-endian.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 8 bytes are left.</exception>
        public long ReadInt64()
        {
            Need(8);
            long value = BinaryPrimitives.ReadInt64LittleEndian(bytes_.Slice(at_));
            at_ += 8;
            return value;
        }

        /// <summary>Reads an unsigned 64-bit integer, little-endian.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 8 bytes are left.</exception>
        public ulong ReadUInt64()
        {
            Need(8);
            ulong value = BinaryPrimitives.ReadUInt64LittleEndian(bytes_.Slice(at_));
            at_ += 8;
            return value;
        }

        /// <summary>Reads a 32-bit float from its bits as a little-endian integer.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 4 bytes are left.</exception>
        public unsafe float ReadFloat32()
        {
            int bits = ReadInt32();
            return *(float*)&bits;
        }

        /// <summary>Reads a 64-bit float from its bits as a little-endian integer.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 8 bytes are left.</exception>
        public double ReadFloat64()
        {
            return BitConverter.Int64BitsToDouble(ReadInt64());
        }

        /// <summary>Reads a Duration, as its nanoseconds in a signed 64-bit integer.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 8 bytes are left.</exception>
        public Duration ReadDuration()
        {
            return new Duration(ReadInt64());
        }

        /// <summary>Reads a TimeStamp, as its nanoseconds since the epoch in a signed 64-bit integer.</summary>
        /// <returns>The value read.</returns>
        /// <exception cref="SenException">Internal when fewer than 8 bytes are left.</exception>
        public TimeStamp ReadTimeStamp()
        {
            return new TimeStamp(ReadInt64());
        }

        /// <summary>
        /// Reads a string: a byte count, then the bytes, which the result points into and does not copy.
        /// </summary>
        /// <returns>The string's bytes, in the kept array.</returns>
        /// <exception cref="InvalidOperationException">The cursor is not over kept bytes.</exception>
        /// <exception cref="SenException">Internal when the bytes run out before the string ends.</exception>
        public Utf8Ref ReadUtf8()
        {
            int length = ReadCount(1);
            int at = Take(length);
            return new Utf8Ref(kept_, at, length);
        }

        /// <summary>
        /// Reads a sequence's element count, refused when fewer bytes are left than that many elements of the given
        /// smallest size would take, so a count the writer got wrong cannot start a long walk.
        /// </summary>
        /// <param name="smallestElementBytes">The fewest bytes one element takes; 0 or less checks nothing.</param>
        /// <returns>The count.</returns>
        /// <exception cref="SenException">Internal when the count cannot fit in the bytes left.</exception>
        public int ReadCount(int smallestElementBytes)
        {
            uint count = ReadUInt32();
            if (count > int.MaxValue || (smallestElementBytes > 0 && count > (uint)(Remaining / smallestElementBytes)))
            {
                throw new SenException(SenErrorKind.Internal,
                                       "a count of " + count + " cannot fit in the " + Remaining + " byte(s) left");
            }
            return (int)count;
        }

        /// <summary>
        /// The kept bytes a value points into; a view keeps this and the offset <see cref="Take"/> answered.
        /// </summary>
        /// <exception cref="InvalidOperationException">The cursor is not over kept bytes.</exception>
        public byte[] Kept
        {
            get
            {
                RequireKept();
                return kept_;
            }
        }

        /// <summary>Steps over the next bytes and answers where they begin in the kept array.</summary>
        /// <param name="length">How many bytes to step over.</param>
        /// <returns>Where the bytes begin in <see cref="Kept"/>.</returns>
        /// <exception cref="InvalidOperationException">The cursor is not over kept bytes.</exception>
        /// <exception cref="SenException">Internal when fewer bytes are left, or the length is negative.</exception>
        [MemberNotNull(nameof(kept_))]
        public int Take(int length)
        {
            RequireKept();
            Need(length);
            int at = base_ + at_;
            at_ += length;
            return at;
        }

        /// <summary>The refusal of a variant key the type does not declare, for the caller to throw.</summary>
        /// <param name="typeName">The variant type's name.</param>
        /// <param name="key">The key read.</param>
        /// <returns>A <see cref="SenException"/> of kind Internal that names the type and the key.</returns>
        public SenException UnknownKey(string typeName, uint key)
        {
            return new SenException(SenErrorKind.Internal,
                                    typeName + " has no alternative with key " + key);
        }

        private void Need(int count)
        {
            if (count < 0 || Remaining < count)
            {
                throw new SenException(SenErrorKind.Internal,
                                       "the value ran past the end of its bytes: " + count + " byte(s) wanted with "
                                       + Remaining + " left");
            }
        }

        [MemberNotNull(nameof(kept_))]
        private void RequireKept()
        {
            if (kept_ == null)
            {
                throw new InvalidOperationException(
                    "a value that points into its bytes was read from a cell in place; it needs Cell.Keep()");
            }
        }
    }
}
