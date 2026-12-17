// === Memory.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Diagnostics.CodeAnalysis;
using System.Runtime.InteropServices;
using System.Text;

namespace Sen.Interop
{
    // The store is C memory the C library owns, and the netstandard2.0 build has no
    // MemoryMarshal.CreateReadOnlySpan, so a span over an address is built here.
    internal static unsafe class Memory
    {
        internal static ReadOnlySpan<T> Span<T>(IntPtr address, int count)
            where T : unmanaged
        {
            return new ReadOnlySpan<T>((void*)address, count);
        }

        /// <summary>
        /// A copy of the bytes a callback was handed. The pointer is the C library's and is valid only while the
        /// callback runs, so what outlives the call is a copy.
        /// </summary>
        internal static byte[] Bytes(IntPtr address, UIntPtr length)
        {
            ulong count = (ulong)length;
            if (address == IntPtr.Zero || count == 0UL)
            {
                return EmptyBytes;
            }
            byte[] copy = new byte[count];
            Marshal.Copy(address, copy, 0, (int)count);
            return copy;
        }

        private static readonly byte[] EmptyBytes = new byte[0];

        /// <summary>The UTF-8 text at a NUL-terminated pointer; an empty string for a null one.</summary>
        internal static string Utf8FromNulTerminated(IntPtr address)
        {
            if (address == IntPtr.Zero)
            {
                return string.Empty;
            }
            byte* start = (byte*)address;
            int length = 0;
            while (start[length] != 0)
            {
                length++;
            }
            if (length == 0)
            {
                return string.Empty;
            }
            byte[] copy = new byte[length];
            Marshal.Copy(address, copy, 0, length);
            return Encoding.UTF8.GetString(copy, 0, length);
        }

        /// <summary>A string in native memory as NUL-terminated UTF-8. Free it with FreeUtf8.</summary>
        internal static IntPtr AllocUtf8(string? text)
        {
            if (text == null)
            {
                return IntPtr.Zero;
            }
            byte[] bytes = NulTerminatedUtf8(text);
            IntPtr block = Marshal.AllocHGlobal(bytes.Length);
            Marshal.Copy(bytes, 0, block, bytes.Length);
            return block;
        }

        internal static void FreeUtf8(IntPtr block)
        {
            if (block != IntPtr.Zero)
            {
                Marshal.FreeHGlobal(block);
            }
        }

        /// <summary>A string as NUL-terminated UTF-8, the form every const char* of the C library takes.</summary>
        [return: NotNullIfNotNull("text")]
        internal static byte[]? NulTerminatedUtf8(string? text)
        {
            if (text == null)
            {
                return null;
            }
            int length = Encoding.UTF8.GetByteCount(text);
            byte[] bytes = new byte[length + 1];
            Encoding.UTF8.GetBytes(text, 0, text.Length, bytes, 0);
            return bytes;
        }
    }
}
