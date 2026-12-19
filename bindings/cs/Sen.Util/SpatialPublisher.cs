// === SpatialPublisher.cs =============================================================================================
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
    /// Sen's SettableDeadReckoner&lt;T&gt; over an object this component publishes: <c>SetSpatial</c> stages the RPR
    /// spatial only when the published one, extrapolated, has drifted past the
    /// <see cref="SpatialPublisher.Threshold"/>, choosing the alternative by the truth's dynamics. On the owner's
    /// component runner only, and not inside a checked hook, as every stage is.
    /// </summary>
    public sealed class SpatialPublisher
    {
        private readonly NativeObject owner_;
        private readonly NativeApi api_;
        private readonly uint propertyId_;
        private readonly DrThreshold threshold_;
        private readonly double orientationThresholdCos_;
        private readonly Reckon.Scratch scratch_ = new Reckon.Scratch();
        private readonly byte[] value_ = new byte[RprSpatial.MaxBytes];
        private readonly byte[] stage_ = new byte[RprSpatial.MaxBytes];

        // The instant of the last stage, which the published value is extrapolated from; zero until one, as in C++.
        private long lastTimeStamp_;

        /// <summary>
        /// Builds the publisher of the owner's RPR spatial property with Sen's default threshold, as
        /// <see cref="SpatialPublisher(NativeObject, DrThreshold, string)"/> does.
        /// </summary>
        /// <param name="owner">The object this component publishes; not null.</param>
        /// <param name="property">The name of the owner's RPR spatial property; not null.</param>
        /// <exception cref="ArgumentNullException">
        /// <paramref name="owner"/> or <paramref name="property"/> is null.
        /// </exception>
        /// <exception cref="ArgumentException">
        /// <paramref name="property"/> names no property of the owner's class.
        /// </exception>
        /// <exception cref="InvalidOperationException">The property's value is not an RPR spatial.</exception>
        /// <exception cref="WrongThreadException">Called off the owner's component runner.</exception>
        /// <exception cref="ObjectDisposedException">
        /// The owner is released: disposed and off its bus, or its component has stopped.
        /// </exception>
        /// <exception cref="SenException">
        /// State when the component is not running; Detached once the owner is removed from its source.
        /// </exception>
        public SpatialPublisher(NativeObject owner, string property = "spatial")
            : this(owner, new DrThreshold(), property)
        {
        }

        /// <summary>
        /// Builds the publisher of the owner's RPR spatial property, reading its published value once to check that it
        /// is one.
        /// </summary>
        /// <param name="owner">The object this component publishes; not null.</param>
        /// <param name="threshold">How far the extrapolation may drift before a stage; not null, and copied.</param>
        /// <param name="property">The name of the owner's RPR spatial property; not null.</param>
        /// <exception cref="ArgumentNullException">
        /// <paramref name="owner"/>, <paramref name="threshold"/> or <paramref name="property"/> is null.
        /// </exception>
        /// <exception cref="ArgumentOutOfRangeException">
        /// The threshold's distance is negative or NaN, its angle is not finite, or its reference system is neither
        /// World nor Body.
        /// </exception>
        /// <exception cref="ArgumentException">
        /// <paramref name="property"/> names no property of the owner's class.
        /// </exception>
        /// <exception cref="InvalidOperationException">The property's value is not an RPR spatial.</exception>
        /// <exception cref="WrongThreadException">Called off the owner's component runner.</exception>
        /// <exception cref="ObjectDisposedException">
        /// The owner is released: disposed and off its bus, or its component has stopped.
        /// </exception>
        /// <exception cref="SenException">
        /// State when the component is not running; Detached once the owner is removed from its source.
        /// </exception>
        public SpatialPublisher(NativeObject owner, DrThreshold threshold, string property = "spatial")
        {
            if (owner == null)
            {
                throw new ArgumentNullException(nameof(owner));
            }
            if (threshold == null)
            {
                throw new ArgumentNullException(nameof(threshold));
            }
            if (!(threshold.DistanceThreshold >= 0.0) || float.IsNaN(threshold.OrientationThreshold)
                || float.IsInfinity(threshold.OrientationThreshold)
                || (threshold.ReferenceSystem != ReferenceSystem.World && threshold.ReferenceSystem != ReferenceSystem.Body))
            {
                throw new ArgumentOutOfRangeException(nameof(threshold), "a distance of zero or more, a finite angle, and a"
                                                                         + " frame World or Body");
            }
            owner_ = owner;
            api_ = owner.Owner.NativeApi;
            propertyId_ = Properties.Id(api_, property);
            threshold_ = threshold.Copy();
            // As SettableDeadReckoner's constructor computes it, once.
            orientationThresholdCos_ = Math.Cos((double)threshold.OrientationThreshold * 0.5);

            int length;
            Status status = owner.ReadCurrent(propertyId_, value_, out length);
            switch (status)
            {
                case Status.Ok:
                    RprSpatial.ReadOwned(new ReadOnlySpan<byte>(value_, 0, length), default, out _);
                    return;
                case Status.NoSuchMember:
                    throw new ArgumentException(owner.Name + "'s class has no property '" + property + "'", nameof(property));
                case Status.BufferTooSmall:
                    throw new InvalidOperationException("'" + property + "' is " + length + " bytes, wider than any RPR spatial ("
                                                        + RprSpatial.MaxBytes + ")");
                default:
                    throw Errors.For(api_, status, "reading " + property + " of " + owner.Name);
            }
        }

        /// <summary>
        /// A copy of the threshold, fixed at construction as C++'s is; build another publisher to change it.
        /// </summary>
        public DrThreshold Threshold
        {
            get { return threshold_.Copy(); }
        }

        /// <summary>
        /// Stages the situation when it is past either threshold from the published value extrapolated to its instant,
        /// as C++'s setSpatial. The alternative is the one <see cref="Reckon.Classify"/> chooses under the threshold's
        /// reference system.
        /// </summary>
        /// <param name="situation">
        /// The truth, stamped with the instant it holds at: position and orientation in ECEF, velocity and acceleration
        /// in ECEF for World and in the body axes for Body.
        /// </param>
        /// <returns>True when it staged; false when the extrapolation is within both thresholds.</returns>
        /// <exception cref="WrongThreadException">Called off the owner's component runner.</exception>
        /// <exception cref="ObjectDisposedException">
        /// The owner is released: disposed and off its bus, or its component has stopped.
        /// </exception>
        /// <exception cref="SenException">
        /// State when the component is not running or inside a checked hook; Detached once the owner is removed from
        /// its source; Refused when Sen refuses the staged value.
        /// </exception>
        public bool SetSpatial(in Situation situation)
        {
            SpatialAlgorithm algorithm;
            Situation published = Read(true, out algorithm);
            Situation extrapolation = scratch_.Extrapolate(api_, algorithm, in published, situation.TimeStamp);
            if (!scratch_.Exceeds(api_, in situation, in extrapolation, threshold_.DistanceThreshold, orientationThresholdCos_))
            {
                return false;
            }
            lastTimeStamp_ = situation.TimeStamp.NanosecondsSinceEpoch;
            Stage(in situation);
            return true;
        }

        /// <summary>
        /// C++'s setSpatial(GeodeticSituation): the situation converted to ECEF, its North-East-Down vectors into the
        /// threshold's frame (ECEF for World, the body axes for Body), then staged as <c>SetSpatial(Situation)</c>
        /// does.
        /// </summary>
        /// <param name="situation">The truth in geodetic coordinates, stamped with the instant it holds at.</param>
        /// <returns>True when it staged; false when the extrapolation is within both thresholds.</returns>
        /// <exception cref="ArgumentOutOfRangeException">
        /// The situation's latitude or longitude is out of range.
        /// </exception>
        /// <exception cref="WrongThreadException">Called off the owner's component runner.</exception>
        /// <exception cref="ObjectDisposedException">
        /// The owner is released: disposed and off its bus, or its component has stopped.
        /// </exception>
        /// <exception cref="SenException">
        /// State when the component is not running or inside a checked hook; Detached once the owner is removed from
        /// its source; Refused when Sen refuses the staged value.
        /// </exception>
        public bool SetSpatial(in GeodeticSituation situation)
        {
            Situation converted = scratch_.FromGeodetic(api_, in situation, threshold_.ReferenceSystem);
            return SetSpatial(in converted);
        }

        /// <summary>
        /// Freezes or unfreezes the spatial, as C++'s setFrozen: extrapolates the next value, the one staged this cycle
        /// or else the published one, to <paramref name="time"/>; when its frozen state differs, stages it with the
        /// state changed and the alternative chosen again.
        /// </summary>
        /// <param name="time">The instant the change holds from, on the clock the situations are stamped on.</param>
        /// <param name="value">True to freeze the spatial, false to unfreeze it.</param>
        /// <exception cref="WrongThreadException">Called off the owner's component runner.</exception>
        /// <exception cref="ObjectDisposedException">
        /// The owner is released: disposed and off its bus, or its component has stopped.
        /// </exception>
        /// <exception cref="SenException">
        /// State when the component is not running or inside a checked hook; Detached once the owner is removed from
        /// its source; Refused when Sen refuses the staged value.
        /// </exception>
        public void SetFrozen(TimeStamp time, bool value)
        {
            SpatialAlgorithm algorithm;
            Situation next = Read(false, out algorithm);
            Situation situation = scratch_.Extrapolate(api_, algorithm, in next, time);
            if (situation.IsFrozen == value)
            {
                return;
            }
            situation.IsFrozen = value;
            lastTimeStamp_ = time.NanosecondsSinceEpoch;
            Stage(in situation);
        }

        // The published value, or the next one, as the RPR spatial stamped with the last stage's instant.
        private Situation Read(bool current, out SpatialAlgorithm algorithm)
        {
            int length;
            Status status = current ? owner_.ReadCurrent(propertyId_, value_, out length)
                                    : owner_.ReadStaged(propertyId_, value_, out length);
            if (status == Status.BufferTooSmall)
            {
                throw new InvalidOperationException("the spatial of " + owner_.Name + " is " + length
                                                    + " bytes, wider than any RPR spatial (" + RprSpatial.MaxBytes + ")");
            }
            if (status != Status.Ok)
            {
                throw Errors.For(api_, status, "reading the spatial of " + owner_.Name);
            }
            return RprSpatial.ReadOwned(new ReadOnlySpan<byte>(value_, 0, length), new TimeStamp(lastTimeStamp_), out algorithm);
        }

        // C++'s toSpatialVariant: Sen's classification under the threshold's frame, the alternative's bytes, the stage.
        private void Stage(in Situation situation)
        {
            SpatialAlgorithm algorithm = scratch_.Classify(api_, in situation, threshold_.ReferenceSystem);
            int length = RprSpatial.Write(in situation, algorithm, stage_);
            owner_.StageBytes(propertyId_, stage_, length);
        }
    }
}
