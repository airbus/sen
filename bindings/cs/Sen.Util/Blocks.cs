// === Blocks.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Buffers.Binary;
using System.Threading;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Util
{
    // The C library's 93-byte situation block, field by field: the frozen flag, the instant, three f64 and fifteen
    // f32, in Sen's order, little-endian and unaligned, as its dead reckoning entries read it. A geodetic block is the
    // same over latitude, longitude and altitude.
    internal static class Blocks
    {
        internal const int Bytes = 93;

        internal static void Write(in Situation value, byte[] block)
        {
            SpanWriter writer = new SpanWriter(block);
            writer.Head(value.IsFrozen, value.TimeStamp);
            writer.Float64(value.WorldLocation.X);
            writer.Float64(value.WorldLocation.Y);
            writer.Float64(value.WorldLocation.Z);
            writer.Common(value.Orientation, value.VelocityVector, value.AngularVelocity, value.AccelerationVector,
                          value.AngularAcceleration);
        }

        internal static void Write(in GeodeticSituation value, byte[] block)
        {
            SpanWriter writer = new SpanWriter(block);
            writer.Head(value.IsFrozen, value.TimeStamp);
            writer.Float64(value.WorldLocation.Latitude);
            writer.Float64(value.WorldLocation.Longitude);
            writer.Float64(value.WorldLocation.Altitude);
            writer.Common(value.Orientation, value.VelocityVector, value.AngularVelocity, value.AccelerationVector,
                          value.AngularAcceleration);
        }

        internal static Situation Read(byte[] block)
        {
            WireCursor wire = new WireCursor(new ReadOnlySpan<byte>(block, 0, Bytes));
            Situation value = default;
            value.IsFrozen = wire.ReadUInt8() != 0;
            value.TimeStamp = wire.ReadTimeStamp();
            value.WorldLocation = new Location(wire.ReadFloat64(), wire.ReadFloat64(), wire.ReadFloat64());
            value.Orientation = new Orientation(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            value.VelocityVector = new Velocity(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            value.AngularVelocity = new AngularVelocity(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            value.AccelerationVector = new Acceleration(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            value.AngularAcceleration = new AngularAcceleration(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            return value;
        }

        internal static GeodeticSituation ReadGeodetic(byte[] block)
        {
            WireCursor wire = new WireCursor(new ReadOnlySpan<byte>(block, 0, Bytes));
            GeodeticSituation value = default;
            value.IsFrozen = wire.ReadUInt8() != 0;
            value.TimeStamp = wire.ReadTimeStamp();
            value.WorldLocation = new GeodeticWorldLocation(wire.ReadFloat64(), wire.ReadFloat64(), wire.ReadFloat64());
            value.Orientation = new Orientation(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            value.VelocityVector = new Velocity(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            value.AngularVelocity = new AngularVelocity(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            value.AccelerationVector = new Acceleration(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            value.AngularAcceleration = new AngularAcceleration(wire.ReadFloat32(), wire.ReadFloat32(), wire.ReadFloat32());
            return value;
        }
    }

    // Little-endian writes into a span the caller owns, as the runtime's WireWriter writes into its own array.
    internal ref struct SpanWriter
    {
        private readonly Span<byte> bytes_;
        private int at_;

        internal SpanWriter(Span<byte> bytes)
        {
            bytes_ = bytes;
            at_ = 0;
        }

        internal int Written
        {
            get { return at_; }
        }

        internal void UInt8(byte value)
        {
            bytes_[at_++] = value;
        }

        internal void UInt32(uint value)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(bytes_.Slice(at_), value);
            at_ += 4;
        }

        internal void Int64(long value)
        {
            BinaryPrimitives.WriteInt64LittleEndian(bytes_.Slice(at_), value);
            at_ += 8;
        }

        internal void Float64(double value)
        {
            Int64(BitConverter.DoubleToInt64Bits(value));
        }

        internal unsafe void Float32(float value)
        {
            BinaryPrimitives.WriteInt32LittleEndian(bytes_.Slice(at_), *(int*)&value);
            at_ += 4;
        }

        internal void Head(bool frozen, TimeStamp at)
        {
            UInt8(frozen ? (byte)1 : (byte)0);
            Int64(at.NanosecondsSinceEpoch);
        }

        internal void Common(in Orientation orientation, in Velocity velocity, in AngularVelocity angular,
                             in Acceleration acceleration, in AngularAcceleration angularAcceleration)
        {
            Float32(orientation.Psi);
            Float32(orientation.Theta);
            Float32(orientation.Phi);
            Float32(velocity.X);
            Float32(velocity.Y);
            Float32(velocity.Z);
            Float32(angular.X);
            Float32(angular.Y);
            Float32(angular.Z);
            Float32(acceleration.X);
            Float32(acceleration.Y);
            Float32(acceleration.Z);
            Float32(angularAcceleration.X);
            Float32(angularAcceleration.Y);
            Float32(angularAcceleration.Z);
        }
    }

    // The C library's dead reckoning statuses and enums, and the process's hold on the library.
    internal static class Dr
    {
        // The C library's reference system: SEN_DR_WORLD 1, SEN_DR_BODY 2, numbered from 1 so zero is refused, as
        // anything that is neither is here.
        internal static int ToNative(ReferenceSystem frame)
        {
            switch (frame)
            {
                case ReferenceSystem.World:
                    return 1;
                case ReferenceSystem.Body:
                    return 2;
                default:
                    return 0;
            }
        }

        internal static ReferenceSystem FromNative(int frame)
        {
            return frame == 2 ? ReferenceSystem.Body : ReferenceSystem.World;
        }

        /// <summary>
        /// Throws what a refused dead reckoning entry means. InvalidArgument is the caller's own argument here, which
        /// .NET names with ArgumentException.
        /// </summary>
        internal static void Check(NativeApi api, Status status, string what)
        {
            if (status == Status.InvalidArgument)
            {
                throw new ArgumentException(what + ": " + api.LastError());
            }
            Errors.Check(api, status, what);
        }
    }
}
