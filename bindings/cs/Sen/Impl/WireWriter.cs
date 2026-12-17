// === WireWriter.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Buffers.Binary;
using System.ComponentModel;
using System.Text;

namespace Sen.Impl
{
    /// <summary>
    /// Writes Sen's wire encoding for the generated code, little-endian whatever the host: the numbers, bools, times
    /// and strings that every generated writer ends in.
    /// </summary>
    [EditorBrowsable(EditorBrowsableState.Never)]
    public ref struct WireWriter
    {
        private byte[] bytes_;
        private int at_;

        /// <summary>Starts with room for that many bytes, at least one; it grows as writes need more.</summary>
        /// <param name="capacity">The bytes to make room for at the start.</param>
        public WireWriter(int capacity)
        {
            bytes_ = new byte[Math.Max(capacity, 1)];
            at_ = 0;
        }

        /// <summary>Writes one byte.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteUInt8(byte value)
        {
            Need(1);
            bytes_[at_++] = value;
        }

        /// <summary>Writes one byte, 1 or 0.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteBool(bool value)
        {
            WriteUInt8(value ? (byte)1 : (byte)0);
        }

        /// <summary>Writes a signed 16-bit integer, little-endian.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteInt16(short value)
        {
            BinaryPrimitives.WriteInt16LittleEndian(Next(2), value);
        }

        /// <summary>Writes an unsigned 16-bit integer, little-endian.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteUInt16(ushort value)
        {
            BinaryPrimitives.WriteUInt16LittleEndian(Next(2), value);
        }

        /// <summary>Writes a signed 32-bit integer, little-endian.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteInt32(int value)
        {
            BinaryPrimitives.WriteInt32LittleEndian(Next(4), value);
        }

        /// <summary>Writes an unsigned 32-bit integer, little-endian.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteUInt32(uint value)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(Next(4), value);
        }

        /// <summary>Writes a signed 64-bit integer, little-endian.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteInt64(long value)
        {
            BinaryPrimitives.WriteInt64LittleEndian(Next(8), value);
        }

        /// <summary>Writes an unsigned 64-bit integer, little-endian.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteUInt64(ulong value)
        {
            BinaryPrimitives.WriteUInt64LittleEndian(Next(8), value);
        }

        /// <summary>Writes a 32-bit float as its bits in a little-endian integer.</summary>
        /// <param name="value">The value to write.</param>
        public unsafe void WriteFloat32(float value)
        {
            WriteInt32(*(int*)&value);
        }

        /// <summary>Writes a 64-bit float as its bits in a little-endian integer.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteFloat64(double value)
        {
            WriteInt64(BitConverter.DoubleToInt64Bits(value));
        }

        /// <summary>Writes a Duration, as its nanoseconds in a signed 64-bit integer.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteDuration(Duration value)
        {
            WriteInt64(value.Nanoseconds);
        }

        /// <summary>Writes a TimeStamp, as its nanoseconds since the epoch in a signed 64-bit integer.</summary>
        /// <param name="value">The value to write.</param>
        public void WriteTimeStamp(TimeStamp value)
        {
            WriteInt64(value.NanosecondsSinceEpoch);
        }

        /// <summary>Writes a string: its UTF-8 byte count, then the bytes, with no terminator.</summary>
        /// <param name="value">The string to write; not null.</param>
        /// <exception cref="ArgumentNullException"><paramref name="value"/> is null.</exception>
        public void WriteUtf8(string value)
        {
            if (value == null)
            {
                throw new ArgumentNullException(nameof(value));
            }
            int length = Encoding.UTF8.GetByteCount(value);
            WriteUInt32((uint)length);
            Need(length);
            at_ += Encoding.UTF8.GetBytes(value, 0, value.Length, bytes_, at_);
        }

        /// <summary>
        /// Writes a string already in UTF-8, as a struct's field or a sequence's element holds it; a default value
        /// writes an empty string.
        /// </summary>
        /// <param name="value">The string's bytes.</param>
        public void WriteUtf8(Utf8Ref value)
        {
            ReadOnlySpan<byte> text = value.Span;
            WriteUInt32((uint)text.Length);
            text.CopyTo(Next(text.Length));
        }

        /// <summary>
        /// Writes bytes already in Sen's encoding, copied as they stand: a sequence's elements as it holds them.
        /// </summary>
        /// <param name="bytes">The array that holds them; null only when <paramref name="count"/> is 0.</param>
        /// <param name="offset">Where they start in <paramref name="bytes"/>.</param>
        /// <param name="count">How many to write.</param>
        /// <exception cref="ArgumentNullException">
        /// <paramref name="bytes"/> is null and <paramref name="count"/> is not 0.
        /// </exception>
        /// <exception cref="ArgumentOutOfRangeException">The range is outside <paramref name="bytes"/>.</exception>
        public void WriteBytes(byte[]? bytes, int offset, int count)
        {
            if (count == 0)
            {
                return;
            }
            if (bytes == null)
            {
                throw new ArgumentNullException(nameof(bytes));
            }
            new ReadOnlySpan<byte>(bytes, offset, count).CopyTo(Next(count));
        }

        /// <summary>The bytes written, exactly.</summary>
        /// <returns>A new array holding them.</returns>
        public byte[] ToArray()
        {
            byte[] result = new byte[at_];
            Array.Copy(bytes_, result, at_);
            return result;
        }

        private Span<byte> Next(int count)
        {
            Need(count);
            Span<byte> slot = new Span<byte>(bytes_, at_, count);
            at_ += count;
            return slot;
        }

        private void Need(int count)
        {
            if (bytes_.Length - at_ >= count)
            {
                return;
            }
            byte[] grown = new byte[Math.Max(bytes_.Length * 2, at_ + count)];
            Array.Copy(bytes_, grown, at_);
            bytes_ = grown;
        }
    }
}
