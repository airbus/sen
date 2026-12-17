// === Reckon.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using Sen.Interop;

namespace Sen.Util
{
    /// <summary>
    /// Sen's dead reckoning functions over values, as C++'s sen/util/dr/algorithms.h, each one call to Sen's own. Any
    /// thread. The C library, loaded at first use, stays loaded until the process exits.
    /// </summary>
    /// <remarks>
    /// The C library refuses what Sen's functions would take and answer meaninglessly, such as an algorithm outside 0
    /// to 8. Each member's exceptions say what it refuses.
    /// </remarks>
    public static class Reckon
    {
        // Each thread its own blocks, so a call allocates nothing and two threads never share one.
        [ThreadStatic]
        private static Scratch? scratch_;

        /// <summary>
        /// Whether the algorithm takes its velocity and acceleration in the body axes, as C++'s isBodyReferenced.
        /// </summary>
        /// <param name="algorithm">The algorithm; any value.</param>
        /// <returns>
        /// True for <see cref="SpatialAlgorithm.DrFPB"/> to <see cref="SpatialAlgorithm.DrFVB"/>; false for any other
        /// value.
        /// </returns>
        public static bool IsBodyReferenced(SpatialAlgorithm algorithm)
        {
            return algorithm >= SpatialAlgorithm.DrFPB && algorithm <= SpatialAlgorithm.DrFVB;
        }

        /// <summary>A situation extrapolated to an instant under an algorithm, as C++'s extrapolate.</summary>
        /// <param name="algorithm">The algorithm the situation goes with, 0 to 8.</param>
        /// <param name="value">The situation, stamped with the instant it holds at.</param>
        /// <param name="time">
        /// The instant to extrapolate to, on the clock <paramref name="value"/> is stamped on.
        /// </param>
        /// <returns>The situation at <paramref name="time"/>, stamped with it.</returns>
        /// <exception cref="ArgumentException"><paramref name="algorithm"/> is outside 0 to 8.</exception>
        public static Situation Extrapolate(SpatialAlgorithm algorithm, in Situation value, TimeStamp time)
        {
            Scratch scratch = Scratch.Get();
            return scratch.Extrapolate(NativeApi.Get(), algorithm, in value, time);
        }

        /// <summary>
        /// Advances a smoothing state towards an update with Sen's smoothing, in place, as C++'s smooth.
        /// </summary>
        /// <param name="state">The smoothing state the caller keeps between calls; rewritten in place.</param>
        /// <param name="update">The fresh extrapolation to smooth towards.</param>
        /// <param name="config">
        /// The smoothing configuration; not null. Its <see cref="DrConfig.UseCommitTimeAsOrigin"/> is not read.
        /// </param>
        /// <returns>
        /// True when Sen smoothed the state. False when it replaced the state with the update: a frozen update, a gap
        /// past <see cref="DrConfig.MaxDeltaTime"/>, a jump past <see cref="DrConfig.MaxDistance"/>, or a
        /// <see cref="DrConfig.SmoothingInterval"/> of zero or less.
        /// </returns>
        /// <exception cref="ArgumentNullException"><paramref name="config"/> is null.</exception>
        public static bool Smooth(ref Situation state, in Situation update, DrConfig config)
        {
            if (config == null)
            {
                throw new ArgumentNullException(nameof(config));
            }
            Scratch scratch = Scratch.Get();
            // Sen's smooth has no body test, so the C library is handed a world key and never takes its body copy.
            return scratch.Smooth(NativeApi.Get(), SpatialAlgorithm.DrRVW, ref state, in update, config.ToNative());
        }

        /// <summary>
        /// The algorithm a <see cref="SpatialPublisher"/> stages for a situation, by its dynamics, as C++'s classify.
        /// </summary>
        /// <param name="situation">The situation whose velocity, acceleration and angular velocity are read.</param>
        /// <param name="referenceSystem">
        /// The family to choose from, <see cref="ReferenceSystem.World"/> or <see cref="ReferenceSystem.Body"/>.
        /// </param>
        /// <returns>
        /// <see cref="SpatialAlgorithm.DrStatic"/> for a situation that does not move, accelerate or rotate; otherwise
        /// the family's algorithm that carries what the situation has.
        /// </returns>
        /// <exception cref="ArgumentException">
        /// <paramref name="referenceSystem"/> is neither World nor Body.
        /// </exception>
        public static SpatialAlgorithm Classify(in Situation situation, ReferenceSystem referenceSystem)
        {
            Scratch scratch = Scratch.Get();
            return scratch.Classify(NativeApi.Get(), in situation, referenceSystem);
        }

        /// <summary>
        /// Sen's staging test, as C++'s exceedsThreshold: whether the truth has drifted past either threshold.
        /// </summary>
        /// <param name="location">The true position in ECEF, metres.</param>
        /// <param name="orientation">The true orientation against ECEF.</param>
        /// <param name="extrapolatedLocation">The extrapolated position in ECEF, metres.</param>
        /// <param name="extrapolatedOrientation">The extrapolated orientation against ECEF.</param>
        /// <param name="distanceThreshold">The distance on any one ECEF axis, metres; zero or more.</param>
        /// <param name="orientationThresholdCos">
        /// The cosine of half the angle threshold, which the caller computes once; -1 to 1.
        /// </param>
        /// <returns>
        /// True when the positions are the distance or more apart on any ECEF axis, or the orientations' quaternion dot
        /// product is below the cosine.
        /// </returns>
        /// <exception cref="ArgumentException">
        /// <paramref name="distanceThreshold"/> is negative, or <paramref name="orientationThresholdCos"/> is NaN or
        /// outside [-1, 1].
        /// </exception>
        public static bool ExceedsThreshold(in Location location, in Orientation orientation, in Location extrapolatedLocation,
                                            in Orientation extrapolatedOrientation, double distanceThreshold,
                                            double orientationThresholdCos)
        {
            Situation truth = default;
            truth.WorldLocation = location;
            truth.Orientation = orientation;
            Situation extrapolated = default;
            extrapolated.WorldLocation = extrapolatedLocation;
            extrapolated.Orientation = extrapolatedOrientation;
            Scratch scratch = Scratch.Get();
            return scratch.Exceeds(NativeApi.Get(), in truth, in extrapolated, distanceThreshold, orientationThresholdCos);
        }

        /// <summary>A situation converted from ECEF to geodetic coordinates, as C++'s toGeodeticSituation.</summary>
        /// <param name="algorithm">
        /// The algorithm the situation goes with, 0 to 8, which names the frame of its velocity and acceleration.
        /// </param>
        /// <param name="value">The situation in ECEF.</param>
        /// <returns>
        /// The geodetic situation, its velocity and acceleration rotated to North-East-Down from ECEF under a
        /// world-referenced algorithm and from the body axes under a body-referenced one.
        /// </returns>
        /// <exception cref="ArgumentException"><paramref name="algorithm"/> is outside 0 to 8.</exception>
        public static GeodeticSituation ToGeodeticSituation(SpatialAlgorithm algorithm, in Situation value)
        {
            Scratch scratch = Scratch.Get();
            return scratch.ToGeodetic(NativeApi.Get(), algorithm, in value);
        }

        /// <summary>A geodetic situation converted to ECEF, as C++'s toSituation.</summary>
        /// <param name="value">The geodetic situation: latitude -90 to 90 and longitude -180 to 180, degrees.</param>
        /// <param name="referenceSystem">
        /// The frame its velocity and acceleration are rotated into from North-East-Down: ECEF for
        /// <see cref="ReferenceSystem.World"/>, the body axes for <see cref="ReferenceSystem.Body"/>.
        /// </param>
        /// <returns>
        /// The situation in ECEF, its velocity and acceleration in the frame the reference system names.
        /// </returns>
        /// <exception cref="ArgumentOutOfRangeException">
        /// <paramref name="referenceSystem"/> is neither World nor Body, or the latitude or the longitude of
        /// <paramref name="value"/> is out of range.
        /// </exception>
        public static Situation ToSituation(in GeodeticSituation value, ReferenceSystem referenceSystem)
        {
            Scratch scratch = Scratch.Get();
            return scratch.FromGeodetic(NativeApi.Get(), in value, referenceSystem);
        }

        // The blocks one call passes to the C library, kept per caller: a thread's for Reckon, an object's for the
        // reckoner and the publisher, so that nothing is allocated per call.
        internal sealed class Scratch
        {
            private static readonly UIntPtr BlockLength = (UIntPtr)(ulong)Blocks.Bytes;
            private static readonly UIntPtr One = (UIntPtr)1UL;

            private readonly int[] algorithm_ = new int[1];
            private readonly byte[] in_ = new byte[Blocks.Bytes];
            private readonly byte[] other_ = new byte[Blocks.Bytes];
            private readonly byte[] out_ = new byte[Blocks.Bytes];
            private readonly byte[] answer_ = new byte[1];

            internal static Scratch Get()
            {
                return scratch_ ?? (scratch_ = new Scratch());
            }

            internal Situation Extrapolate(NativeApi api, SpatialAlgorithm algorithm, in Situation value, TimeStamp time)
            {
                Blocks.Write(in value, in_);
                return ExtrapolateWritten(api, algorithm, time);
            }

            /// <summary>The same over a value already written into the input block, as the reckoner holds it.</summary>
            internal Situation ExtrapolateWritten(NativeApi api, SpatialAlgorithm algorithm, TimeStamp time)
            {
                algorithm_[0] = (int)algorithm;
                UIntPtr needed;
                Dr.Check(api, api.DrExtrapolate(algorithm_, in_, BlockLength, One, time.NanosecondsSinceEpoch,
                                                  out_, BlockLength, out needed),
                         "extrapolating");
                return Blocks.Read(out_);
            }

            internal byte[] Input
            {
                get { return in_; }
            }

            internal bool Smooth(NativeApi api, SpatialAlgorithm algorithm, ref Situation state, in Situation update,
                                 Sen.Interop.DrConfig config)
            {
                Blocks.Write(in state, other_);
                bool smoothed = SmoothWritten(api, algorithm, other_, in update, ref config);
                state = Blocks.Read(other_);
                return smoothed;
            }

            /// <summary>Smooths into a state block the caller keeps between calls.</summary>
            internal bool SmoothWritten(NativeApi api, SpatialAlgorithm algorithm, byte[] state, in Situation update,
                                        ref Sen.Interop.DrConfig config)
            {
                algorithm_[0] = (int)algorithm;
                Blocks.Write(in update, out_);
                Dr.Check(api, api.DrSmooth(algorithm_, state, BlockLength, One, out_, BlockLength,
                                             ref config, answer_),
                         "smoothing");
                return answer_[0] != 0;
            }

            internal SpatialAlgorithm Classify(NativeApi api, in Situation situation, ReferenceSystem referenceSystem)
            {
                Blocks.Write(in situation, out_);
                int algorithm;
                Dr.Check(api, api.DrClassify(out_, BlockLength, Dr.ToNative(referenceSystem), out algorithm),
                         "classifying");
                return (SpatialAlgorithm)algorithm;
            }

            internal bool Exceeds(NativeApi api, in Situation truth, in Situation extrapolated, double distance, double cosine)
            {
                Blocks.Write(in truth, other_);
                Blocks.Write(in extrapolated, out_);
                byte exceeds;
                Dr.Check(api, api.DrExceeds(other_, BlockLength, out_, BlockLength, distance, cosine,
                                              out exceeds),
                         "testing the threshold");
                return exceeds != 0;
            }

            internal GeodeticSituation ToGeodetic(NativeApi api, SpatialAlgorithm algorithm, in Situation value)
            {
                Blocks.Write(in value, other_);
                UIntPtr needed;
                Dr.Check(api, api.DrToGeodetic((int)algorithm, other_, BlockLength, out_, BlockLength,
                                                 out needed),
                         "converting to geodetic");
                return Blocks.ReadGeodetic(out_);
            }

            internal Situation FromGeodetic(NativeApi api, in GeodeticSituation value, ReferenceSystem referenceSystem)
            {
                if (referenceSystem != ReferenceSystem.World && referenceSystem != ReferenceSystem.Body)
                {
                    throw new ArgumentOutOfRangeException(nameof(referenceSystem), referenceSystem, "a frame is World or Body");
                }
                Blocks.Write(in value, other_);
                UIntPtr needed;
                Status status = api.DrFromGeodetic(other_, BlockLength, Dr.ToNative(referenceSystem), out_,
                                                    BlockLength, out needed);
                if (status == Status.InvalidArgument)
                {
                    // Sen's quantities refuse the latitude or the longitude; the C library's message says which.
                    throw new ArgumentOutOfRangeException(nameof(value), "converting from geodetic: " + api.LastError());
                }
                Dr.Check(api, status, "converting from geodetic");
                return Blocks.Read(out_);
            }
        }
    }
}
