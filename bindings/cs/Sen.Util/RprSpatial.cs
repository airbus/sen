// === RprSpatial.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Util
{
    /// <summary>
    /// The RPR spatial's bytes to a <see cref="Situation"/> and back, as C++'s DeadReckoner&lt;T&gt;::toSituation and
    /// SettableDeadReckoner&lt;T&gt;::toSpatialVariant do, over bytes so that no generated type is named. Any thread.
    /// </summary>
    /// <remarks>
    /// The bytes are the property's value in Sen's encoding: a u32 key, the <see cref="SpatialAlgorithm"/>, then its
    /// alternative. Every alternative holds location, frozen and orientation, and Static nothing more; FP adds
    /// velocity, RP velocity and angular velocity, RV velocity, acceleration and angular velocity, and FV velocity and
    /// acceleration. Keys 5 to 8 repeat the alternatives of 1 to 4.
    /// </remarks>
    public static class RprSpatial
    {
        /// <summary>The widest alternative's length in bytes, RV's: a buffer this long holds any spatial.</summary>
        public const int MaxBytes = 77;

        private const int Static = 0;
        private const int Fp = 1;
        private const int Rp = 2;
        private const int Rv = 3;
        private const int Fv = 4;

        /// <summary>The length in bytes of the spatial whose key is the algorithm, the key included.</summary>
        /// <param name="algorithm">The key, 0 to 8.</param>
        /// <returns>
        /// The length, from 41 for <see cref="SpatialAlgorithm.DrStatic"/> to <see cref="MaxBytes"/> for RV.
        /// </returns>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="algorithm"/> is outside 0 to 8.</exception>
        public static int BytesOf(SpatialAlgorithm algorithm)
        {
            switch (Shape(Checked(algorithm)))
            {
                case Static:
                    return 41;
                case Fp:
                    return 53;
                case Rv:
                    return 77;
                default:
                    return 65;
            }
        }

        /// <summary>
        /// Reads an RPR spatial into a <see cref="Situation"/>, as C++'s DeadReckoner&lt;T&gt;::toSituation.
        /// </summary>
        /// <param name="spatial">The spatial's bytes, exactly its alternative's length.</param>
        /// <param name="origin">The instant the situation is stamped with, since the spatial carries none.</param>
        /// <param name="algorithm">Receives the spatial's key.</param>
        /// <returns>The situation, every member the alternative lacks zero.</returns>
        /// <exception cref="ArgumentException">
        /// The bytes hold no key, the key is outside 0 to 8, or the length is not the key's alternative's.
        /// </exception>
        public static Situation ToSituation(ReadOnlySpan<byte> spatial, TimeStamp origin, out SpatialAlgorithm algorithm)
        {
            return Read(spatial, origin, true, true, out algorithm);
        }

        /// <summary>Writes a <see cref="Situation"/> as the RPR spatial whose key is the algorithm.</summary>
        /// <param name="situation">
        /// The situation. Its time stamp, its angular acceleration and every member the alternative does not carry are
        /// dropped.
        /// </param>
        /// <param name="algorithm">The key, 0 to 8, as <see cref="Reckon.Classify"/> chooses it.</param>
        /// <param name="spatial">Where the bytes go, at least <see cref="BytesOf"/> long for the algorithm.</param>
        /// <returns>The number of bytes written, <see cref="BytesOf"/> for the algorithm.</returns>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="algorithm"/> is outside 0 to 8.</exception>
        /// <exception cref="ArgumentException"><paramref name="spatial"/> is shorter than the alternative.</exception>
        public static int Write(in Situation situation, SpatialAlgorithm algorithm, Span<byte> spatial)
        {
            int length = BytesOf(algorithm);
            if (spatial.Length < length)
            {
                throw new ArgumentException("the " + algorithm + " alternative takes " + length + " bytes; the span holds "
                                            + spatial.Length, nameof(spatial));
            }
            SpanWriter writer = new SpanWriter(spatial);
            writer.UInt32((uint)algorithm);
            writer.Float64(situation.WorldLocation.X);
            writer.Float64(situation.WorldLocation.Y);
            writer.Float64(situation.WorldLocation.Z);
            writer.UInt8(situation.IsFrozen ? (byte)1 : (byte)0);
            writer.Float32(situation.Orientation.Psi);
            writer.Float32(situation.Orientation.Theta);
            writer.Float32(situation.Orientation.Phi);
            int shape = Shape(algorithm);
            if (shape == Static)
            {
                return writer.Written;
            }
            writer.Float32(situation.VelocityVector.X);
            writer.Float32(situation.VelocityVector.Y);
            writer.Float32(situation.VelocityVector.Z);
            if (shape == Rv || shape == Fv)
            {
                writer.Float32(situation.AccelerationVector.X);
                writer.Float32(situation.AccelerationVector.Y);
                writer.Float32(situation.AccelerationVector.Z);
            }
            if (shape == Rp || shape == Rv)
            {
                writer.Float32(situation.AngularVelocity.X);
                writer.Float32(situation.AngularVelocity.Y);
                writer.Float32(situation.AngularVelocity.Z);
            }
            return writer.Written;
        }

        /// <summary>
        /// The same read over a store cell, which is the widest alternative's width and zero past the value, so the key
        /// is checked and the length only as at least the alternative's; a key out of range throws InvalidOperationException.
        /// </summary>
        internal static Situation ReadCell(ReadOnlySpan<byte> cell, TimeStamp origin, out SpatialAlgorithm algorithm)
        {
            return Read(cell, origin, false, false, out algorithm);
        }

        /// <summary>The exact read over an owned object's value, which is no argument, so a mismatch is InvalidOperationException.</summary>
        internal static Situation ReadOwned(ReadOnlySpan<byte> value, TimeStamp origin, out SpatialAlgorithm algorithm)
        {
            return Read(value, origin, true, false, out algorithm);
        }

        private static Situation Read(ReadOnlySpan<byte> bytes, TimeStamp origin, bool exact, bool argument,
                                      out SpatialAlgorithm algorithm)
        {
            if (bytes.Length < 4)
            {
                throw Mismatch(argument, "a spatial of " + bytes.Length + " bytes holds no key");
            }
            WireCursor wire = new WireCursor(bytes);
            uint key = wire.ReadUInt32();
            if (key > (uint)SpatialAlgorithm.DrFVB)
            {
                throw Mismatch(argument, "a spatial's key is 0 to 8; this one is " + key);
            }
            algorithm = (SpatialAlgorithm)key;
            int length = BytesOf(algorithm);
            if (exact ? bytes.Length != length : bytes.Length < length)
            {
                throw Mismatch(argument, "the " + algorithm + " alternative is " + length + " bytes; this one is " + bytes.Length);
            }
            Situation value = default;
            value.TimeStamp = origin;
            value.WorldLocation = new Location(wire.ReadFloat64(), wire.ReadFloat64(), wire.ReadFloat64());
            value.IsFrozen = wire.ReadBool();
            value.Orientation = new Orientation(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            int shape = Shape(algorithm);
            if (shape == Static)
            {
                return value;
            }
            value.VelocityVector = new Velocity(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            if (shape == Rv || shape == Fv)
            {
                value.AccelerationVector = new Acceleration(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            }
            if (shape == Rp || shape == Rv)
            {
                value.AngularVelocity = new AngularVelocity(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            }
            return value;
        }

        private static SpatialAlgorithm Checked(SpatialAlgorithm algorithm)
        {
            if (algorithm < SpatialAlgorithm.DrStatic || algorithm > SpatialAlgorithm.DrFVB)
            {
                throw new ArgumentOutOfRangeException(nameof(algorithm), algorithm, "a spatial algorithm is 0 to 8");
            }
            return algorithm;
        }

        // Static, then FP, RP, RV and FV for both families.
        private static int Shape(SpatialAlgorithm algorithm)
        {
            int key = (int)algorithm;
            return key == 0 ? Static : ((key - 1) % 4) + 1;
        }

        private static Exception Mismatch(bool argument, string text)
        {
            return argument ? new ArgumentException(text) : (Exception)new InvalidOperationException(text);
        }
    }
}
