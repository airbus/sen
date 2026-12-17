// === Seeded.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Text;

namespace Sen.Tests
{
    /// <summary>
    /// What every cell of every column is seeded with, computed from the object and the cycle alone. A test
    /// compares what the runtime read with what was seeded, per object and per property.
    /// </summary>
    internal static class Seeded
    {
        /// <summary>A producer's instant for an object, distinct per object and per cycle.</summary>
        internal static long CommitTime(int seed, int cycle)
        {
            return (1000000L * cycle) + seed;
        }

        internal static double Altitude(int seed)
        {
            return 1000.5 + (seed * 7.25);
        }

        internal static float Speed(int seed)
        {
            return 12.5f + (seed * 0.75f);
        }

        internal static int Code(int seed)
        {
            return 70000 + (seed * 13);
        }

        internal static bool Flag(int seed)
        {
            return (seed % 2) == 1;
        }

        internal static string Name(int seed)
        {
            return "obj-" + seed.ToString() + "-µ";
        }

        internal static int[] Marks(int seed)
        {
            int[] marks = new int[(seed % 3) + 1];
            for (int i = 0; i < marks.Length; i++)
            {
                marks[i] = (seed * 100) + i;
            }
            return marks;
        }

        /// <summary>Seeds every column of one object, so no column is left holding a zero that would read as correct.</summary>
        internal static void All(StoreFixture store, uint position, int seed)
        {
            store.Seed(position, 0, BitConverter.GetBytes(Altitude(seed)));
            store.Seed(position, 1, BitConverter.GetBytes(Speed(seed)));
            store.Seed(position, 2, BitConverter.GetBytes(Code(seed)));
            store.Seed(position, 3, new[] { Flag(seed) ? (byte)1 : (byte)0 });
            store.Seed(position, 4, Text(Name(seed)));
            store.Seed(position, 5, Sequence(Marks(seed)));
        }

        /// <summary>A string as it crosses: a byte count, then the bytes.</summary>
        internal static byte[] Text(string value)
        {
            byte[] bytes = Encoding.UTF8.GetBytes(value);
            byte[] wire = new byte[sizeof(uint) + bytes.Length];
            Array.Copy(BitConverter.GetBytes((uint)bytes.Length), wire, sizeof(uint));
            Array.Copy(bytes, 0, wire, sizeof(uint), bytes.Length);
            return wire;
        }

        /// <summary>A sequence as it crosses: a count, then the elements.</summary>
        internal static byte[] Sequence(int[] values)
        {
            byte[] wire = new byte[sizeof(uint) + (values.Length * sizeof(int))];
            Array.Copy(BitConverter.GetBytes((uint)values.Length), wire, sizeof(uint));
            for (int i = 0; i < values.Length; i++)
            {
                Array.Copy(BitConverter.GetBytes(values[i]), 0, wire, sizeof(uint) + (i * sizeof(int)), sizeof(int));
            }
            return wire;
        }
    }
}
