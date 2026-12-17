// === RecordedValues.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using Sen.Impl;

namespace Sen.Interop
{
    /// <summary>
    /// A value the library read by name, in sen.h's sen_value_kind encoding, as the values <see cref="Recording"/> lists.
    /// </summary>
    internal static class RecordedValues
    {
        private const byte Empty = 0;
        private const byte Bool = 1;
        private const byte U8 = 2;
        private const byte I16 = 3;
        private const byte U16 = 4;
        private const byte I32 = 5;
        private const byte U32 = 6;
        private const byte I64 = 7;
        private const byte U64 = 8;
        private const byte F32 = 9;
        private const byte F64 = 10;
        private const byte DurationKind = 11;
        private const byte TimeStampKind = 12;
        private const byte StringKind = 13;
        private const byte List = 14;
        private const byte Map = 15;

        // The library's Var nests no deeper than a type does; this bounds a walk over bytes that went wrong.
        private const int MaxDepth = 256;

        private static readonly IReadOnlyList<object?> NoElements = new ReadOnlyCollection<object?>(new object?[0]);

        /// <summary>The whole buffer as one value, refused when bytes are left over.</summary>
        internal static object? Decode(byte[] bytes)
        {
            WireCursor wire = new WireCursor(bytes, 0, bytes.Length);
            object? value = Read(ref wire, 0);
            if (wire.Remaining != 0)
            {
                throw new SenException(SenErrorKind.Internal,
                                       wire.Remaining + " byte(s) are left over after a value read by name");
            }
            return value;
        }

        private static object? Read(ref WireCursor wire, int depth)
        {
            if (depth > MaxDepth)
            {
                throw new SenException(SenErrorKind.Internal, "a value read by name nests deeper than " + MaxDepth);
            }
            byte kind = wire.ReadUInt8();
            switch (kind)
            {
                case Empty:
                    return null;
                case Bool:
                    return wire.ReadBool();
                case U8:
                    return wire.ReadUInt8();
                case I16:
                    return wire.ReadInt16();
                case U16:
                    return wire.ReadUInt16();
                case I32:
                    return wire.ReadInt32();
                case U32:
                    return wire.ReadUInt32();
                case I64:
                    return wire.ReadInt64();
                case U64:
                    return wire.ReadUInt64();
                case F32:
                    return wire.ReadFloat32();
                case F64:
                    return wire.ReadFloat64();
                case DurationKind:
                    return wire.ReadDuration();
                case TimeStampKind:
                    return wire.ReadTimeStamp();
                case StringKind:
                    return wire.ReadUtf8().ToString();
                case List:
                {
                    // An element takes at least its kind byte.
                    int count = wire.ReadCount(1);
                    if (count == 0)
                    {
                        return NoElements;
                    }
                    object?[] elements = new object?[count];
                    for (int i = 0; i < count; i++)
                    {
                        elements[i] = Read(ref wire, depth + 1);
                    }
                    return new ReadOnlyCollection<object?>(elements);
                }
                case Map:
                {
                    // A pair takes at least a key's count and a value's kind byte.
                    int count = wire.ReadCount(5);
                    Dictionary<string, object?> fields = new Dictionary<string, object?>(count, StringComparer.Ordinal);
                    for (int i = 0; i < count; i++)
                    {
                        string key = wire.ReadUtf8().ToString();
                        fields[key] = Read(ref wire, depth + 1);
                    }
                    return new ReadOnlyDictionary<string, object?>(fields);
                }
                default:
                    throw new SenException(SenErrorKind.Internal, "a value read by name has an unknown kind " + kind);
            }
        }

        /// <summary>A map's field, refused when it is missing or of another type.</summary>
        internal static T Field<T>(object? map, string key)
        {
            if (map is IReadOnlyDictionary<string, object?> fields && fields.TryGetValue(key, out object? value) && value is T typed)
            {
                return typed;
            }
            throw new SenException(SenErrorKind.Internal,
                                   "a value the library read lacks its " + key + " field, or holds another type there");
        }

        /// <summary>A list's elements, refused when it is not a list.</summary>
        internal static IReadOnlyList<object?> Elements(object? list)
        {
            if (list is IReadOnlyList<object?> elements)
            {
                return elements;
            }
            throw new SenException(SenErrorKind.Internal, "a value the library read is not the list it should be");
        }
    }
}
