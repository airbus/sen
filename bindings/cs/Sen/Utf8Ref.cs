// === Utf8Ref.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Text;

namespace Sen
{
    /// <summary>
    /// A string as a row, a struct or a sequence holds it: Sen's bytes, in a byte store the runtime owns, or the
    /// UTF-8 of a string the author gave. Span hands the bytes over unchanged and is the preserving read; ToString
    /// decodes them as UTF-8 and is lossy for bytes that are not.
    /// </summary>
    public readonly struct Utf8Ref : IEquatable<Utf8Ref>
    {
        private readonly byte[]? store_;
        private readonly int at_;
        private readonly int length_;

        internal Utf8Ref(byte[] store, int at, int length)
        {
            store_ = store;
            at_ = at;
            length_ = length;
        }

        /// <summary>
        /// A string's UTF-8 bytes, for a value the author builds: a struct's field, a sequence's element. A lone
        /// surrogate becomes U+FFFD, as Encoding.UTF8 encodes it.
        /// </summary>
        /// <param name="text">The string to encode; not null.</param>
        /// <exception cref="ArgumentNullException"><paramref name="text"/> is null.</exception>
        public Utf8Ref(string text)
        {
            if (text == null)
            {
                throw new ArgumentNullException(nameof(text));
            }
            store_ = Encoding.UTF8.GetBytes(text);
            at_ = 0;
            length_ = store_.Length;
        }

        /// <summary>
        /// Encodes the string, so a C# string can be given wherever one Utf8Ref is taken: a struct's field, an element
        /// of a Utf8Ref[]. A sequence of strings takes a Utf8Ref[]; a string[] does not convert.
        /// </summary>
        /// <param name="text">
        /// The string to encode; null gives the default Utf8Ref, which Sen writes as an empty string.
        /// </param>
        /// <returns>The string's UTF-8 bytes.</returns>
        public static implicit operator Utf8Ref(string? text)
        {
            return text == null ? default : new Utf8Ref(text);
        }

        /// <summary>The number of bytes, not of characters.</summary>
        public int Length
        {
            get { return length_; }
        }

        /// <summary>The bytes, undecoded; empty for a default Utf8Ref.</summary>
        public ReadOnlySpan<byte> Span
        {
            get { return store_ == null ? default : new ReadOnlySpan<byte>(store_, at_, length_); }
        }

        /// <summary>
        /// Decodes the bytes as UTF-8. Lossy: a sequence that is not valid UTF-8 decodes to U+FFFD.
        /// <see cref="Span"/> is the preserving read.
        /// </summary>
        /// <returns>The decoded string; empty for a default Utf8Ref.</returns>
        public override string ToString()
        {
            return store_ == null || length_ == 0 ? string.Empty : Encoding.UTF8.GetString(store_, at_, length_);
        }

        /// <summary>Whether the two hold the same bytes; decodes nothing.</summary>
        /// <param name="other">The value to compare with.</param>
        /// <returns>True when both hold the same bytes.</returns>
        public bool Equals(Utf8Ref other)
        {
            return Span.SequenceEqual(other.Span);
        }

        /// <summary>
        /// Whether the bytes are the string's UTF-8, as Encoding.UTF8 encodes it. Decodes nothing and allocates
        /// nothing.
        /// </summary>
        /// <param name="text">The string to compare with; null equals only the default Utf8Ref.</param>
        /// <returns>True when the bytes are the string's UTF-8.</returns>
        public bool Equals(string? text)
        {
            if (text == null)
            {
                return store_ == null;
            }
            ReadOnlySpan<byte> mine = Span;
            int at = 0;
            for (int i = 0; i < text.Length; i++)
            {
                int code = text[i];
                if (char.IsHighSurrogate(text[i]) && i + 1 < text.Length && char.IsLowSurrogate(text[i + 1]))
                {
                    code = char.ConvertToUtf32(text[i], text[i + 1]);
                    i++;
                }
                else if (char.IsSurrogate(text[i]))
                {
                    code = 0xFFFD;  // a lone surrogate, which Encoding.UTF8 replaces
                }
                if (!MatchesUtf8Of(mine, ref at, code))
                {
                    return false;
                }
            }
            return at == mine.Length;
        }

        // Whether the bytes at 'at' are the UTF-8 of one code point, stepping past them when they are.
        private static bool MatchesUtf8Of(ReadOnlySpan<byte> bytes, ref int at, int code)
        {
            int count = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
            if (bytes.Length - at < count)
            {
                return false;
            }
            int lead = count == 1 ? code : count == 2 ? 0xC0 | (code >> 6) : count == 3 ? 0xE0 | (code >> 12) : 0xF0 | (code >> 18);
            if (bytes[at] != lead)
            {
                return false;
            }
            for (int i = 1; i < count; i++)
            {
                if (bytes[at + i] != (0x80 | ((code >> (6 * (count - 1 - i))) & 0x3F)))
                {
                    return false;
                }
            }
            at += count;
            return true;
        }

        /// <summary>
        /// Whether <paramref name="obj"/> is a Utf8Ref with the same bytes. A string is never equal here: string.Equals
        /// is false for a Utf8Ref, and equality must be symmetric. To compare with a string, use
        /// <see cref="Equals(string)"/> or <c>==</c>.
        /// </summary>
        /// <param name="obj">The value to compare with.</param>
        /// <returns><see langword="true"/> for a Utf8Ref holding the same bytes.</returns>
        public override bool Equals(object? obj)
        {
            return obj is Utf8Ref other && Equals(other);
        }

        /// <summary>A hash of the bytes, equal for equal bytes.</summary>
        /// <returns>The hash.</returns>
        public override int GetHashCode()
        {
            ReadOnlySpan<byte> bytes = Span;
            int hash = 17;
            for (int i = 0; i < bytes.Length; i++)
            {
                hash = (hash * 31) + bytes[i];
            }
            return hash;
        }

        /// <summary>Whether the two hold the same bytes.</summary>
        /// <param name="left">The first value.</param>
        /// <param name="right">The second value.</param>
        /// <returns>True when both hold the same bytes.</returns>
        public static bool operator ==(Utf8Ref left, Utf8Ref right)
        {
            return left.Equals(right);
        }

        /// <summary>Whether the two hold different bytes.</summary>
        /// <param name="left">The first value.</param>
        /// <param name="right">The second value.</param>
        /// <returns>True when the bytes differ.</returns>
        public static bool operator !=(Utf8Ref left, Utf8Ref right)
        {
            return !left.Equals(right);
        }

        /// <summary>Whether the bytes are the string's UTF-8, as <see cref="Equals(string)"/> decides.</summary>
        /// <param name="left">The bytes.</param>
        /// <param name="right">The string, or null.</param>
        /// <returns>True when the bytes are the string's UTF-8.</returns>
        public static bool operator ==(Utf8Ref left, string? right)
        {
            return left.Equals(right);
        }

        /// <summary>Whether the bytes are not the string's UTF-8, as <see cref="Equals(string)"/> decides.</summary>
        /// <param name="left">The bytes.</param>
        /// <param name="right">The string, or null.</param>
        /// <returns>True when the bytes are not the string's UTF-8.</returns>
        public static bool operator !=(Utf8Ref left, string? right)
        {
            return !left.Equals(right);
        }

        // Without these, a string on the left would be encoded into a new Utf8Ref by the implicit conversion first.
        /// <summary>Whether the bytes are the string's UTF-8, as <see cref="Equals(string)"/> decides.</summary>
        /// <param name="left">The string, or null.</param>
        /// <param name="right">The bytes.</param>
        /// <returns>True when the bytes are the string's UTF-8.</returns>
        public static bool operator ==(string? left, Utf8Ref right)
        {
            return right.Equals(left);
        }

        /// <summary>Whether the bytes are not the string's UTF-8, as <see cref="Equals(string)"/> decides.</summary>
        /// <param name="left">The string, or null.</param>
        /// <param name="right">The bytes.</param>
        /// <returns>True when the bytes are not the string's UTF-8.</returns>
        public static bool operator !=(string? left, Utf8Ref right)
        {
            return !right.Equals(left);
        }
    }
}
