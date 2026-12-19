// === HarnessExpected.cs ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen.Model.Tests
{
    // The harness's expected values in C#: netn_values.cpp and document.cpp's trajectory functions, as functions of the
    // sequence s, the aircraft's index i and the producer p. The C++ fleet publishes the originals, so a copy that
    // drifts reads that fleet's rows as wrong and the checker fails the run.
    internal static class HarnessExpected
    {
        // document.h's acceptedSpeed: the cruise speed the watcher's accepted request asks for.
        internal const double AcceptedSpeed = 250.0;

        private const ulong ActivityEnumerators = 348;

        // Exact in float32, so equality is the check.
        internal static float Psi(ulong sequence)
        {
            return (sequence % 4096UL) / 4096.0F;
        }

        internal static float Theta(ulong sequence)
        {
            return ((sequence * 3UL) % 4096UL) / 4096.0F;
        }

        internal static float Phi(ulong sequence)
        {
            return ((sequence * 7UL) % 4096UL) / 4096.0F;
        }

        internal static float XVelocity(ulong sequence)
        {
            return sequence % 256UL;
        }

        internal static byte[] Uuid(ulong a, ulong b)
        {
            byte[] bytes = new byte[16];
            for (int k = 0; k < 8; k++)
            {
                bytes[k] = unchecked((byte)(a >> (56 - (8 * k))));
                bytes[8 + k] = unchecked((byte)(b >> (56 - (8 * k))));
            }
            return bytes;
        }

        internal static ulong Status(ulong s)
        {
            return s % 3UL;
        }

        // Null where the optional is absent.
        internal static byte[] SourceUnit(ulong s, ulong i)
        {
            return s % 2UL != 0 ? Uuid(s, i) : null;
        }

        internal static byte[][] EmbeddedUnitList(ulong s)
        {
            if (s % 3UL == 0)
            {
                return null;
            }
            byte[][] list = new byte[s % 4UL][];
            for (ulong k = 0; k < s % 4UL; k++)
            {
                list[k] = Uuid(s, k);
            }
            return list;
        }

        internal static string Callsign(ulong p, ulong i)
        {
            return "NETN-" + p + "-" + i;
        }

        internal static ulong ActivityEnumerator(ulong s)
        {
            return s % ActivityEnumerators;
        }

        internal static ulong? Activity(ulong s)
        {
            return s % 5UL != 0 ? ActivityEnumerator(s) : (ulong?)null;
        }

        internal static Alternative Route(ulong s, ulong i)
        {
            if (s % 7UL == 0)
            {
                return null;
            }
            if (s % 2UL == 0)
            {
                double[][] waypoints = new double[(s % 3UL) + 1UL][];
                for (ulong k = 0; k < (s % 3UL) + 1UL; k++)
                {
                    waypoints[k] = Location(s, k, i);
                }
                return new Alternative(0U, waypoints, null);
            }
            return new Alternative(1U, null, Uuid(s, i));
        }

        internal static Alternative Destination(ulong s, ulong i, ulong p)
        {
            if (s % 11UL == 0)
            {
                return null;
            }
            if ((s + 1UL) % 2UL == 0)
            {
                return new Alternative(0U, new[] { Location(s, i, p) }, null);
            }
            return new Alternative(1U, null, Uuid(i, s));
        }

        internal static string SymbolId(ulong s, ulong i)
        {
            return s % 13UL != 0 ? "S" + s + "-" + i : null;
        }

        private static double[] Location(ulong x, ulong y, ulong z)
        {
            return new double[] { x, y, z };
        }
    }

    // One value of a variant: its key, and the locations or the uuid that key holds.
    internal sealed class Alternative
    {
        internal Alternative(uint key, double[][] locations, byte[] uuid)
        {
            Key = key;
            Locations = locations;
            Uuid = uuid;
        }

        internal uint Key { get; }

        internal double[][] Locations { get; }

        internal byte[] Uuid { get; }
    }
}
