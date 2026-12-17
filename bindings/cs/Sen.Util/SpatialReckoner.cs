// === SpatialReckoner.cs ==============================================================================================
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
    /// Sen's DeadReckoner&lt;T&gt; over one object of a subscription: the object's RPR spatial property, extrapolated
    /// to any instant. One per object, built with <c>Of</c> when it arrives. On the subscription's component runner
    /// only, as the store is rewritten there; the answers are values an author may hand to another thread.
    /// </summary>
    /// <remarks>
    /// It reads the spatial where the subscription's store holds it, notices a change by comparing values as C++
    /// compares its spatial, and measures from the commit time as <see cref="DrConfig.UseCommitTimeAsOrigin"/> says.
    /// Each answering member keeps its last answer, as C++'s cache does, and answers the same instant again from it.
    /// </remarks>
    public sealed class SpatialReckoner
    {
        private readonly IStoreCells cells_;
        private readonly NativeApi api_;
        private readonly int column_;
        private readonly uint index_;
        private readonly uint generation_;
        private readonly Reckon.Scratch scratch_ = new Reckon.Scratch();

        // Sen's smoothing state, zero until the first smoothed call: as in C++, Sen's guards replace it whole when the gap
        // or the jump from there is past the config's, and otherwise it is smoothed from where it lies.
        private readonly byte[] smoothed_ = new byte[Blocks.Bytes];

        private DrConfig config_ = null!;  // set by the constructor, through Config
        private Sen.Interop.DrConfig libraryConfig_;

        // The last value the store held for the object, kept once it has left, as a C++ proxy its caller holds keeps it.
        private bool alive_ = true;
        private Situation seen_;
        private SpatialAlgorithm seenKey_;
        private long seenCommit_;

        // What Sen's reckoner holds: the spatial it last noticed, its algorithm, and the origin it measures from.
        private bool held_;
        private Situation noticed_;
        private SpatialAlgorithm algorithm_;
        private long origin_;

        private Answer<Situation> at_;
        private Answer<Situation> smoothedAt_;
        private Answer<GeodeticSituation> geodeticAt_;
        private Answer<GeodeticSituation> smoothedGeodeticAt_;

        private SpatialReckoner(IStoreCells cells, ObjectId id, DrConfig config, string property)
        {
            cells_ = cells;
            cells.CheckThread();
            api_ = cells.Owner != null ? cells.Owner.NativeApi : NativeApi.Get();
            uint propertyId = Properties.Id(api_, property);
            bool inline;
            int width;
            if (!cells.TryColumn(propertyId, out column_, out inline, out width))
            {
                throw new ArgumentException("the subscription holds no property '" + property
                                            + "': its class lacks it or its selection left it out", nameof(property));
            }
            if (!inline || width != RprSpatial.MaxBytes)
            {
                throw new ArgumentException("'" + property + "' is not laid out as the RPR spatial: its cells are "
                                            + (inline ? width + " bytes" : "of variable length") + " where the RPR spatial's are "
                                            + RprSpatial.MaxBytes, nameof(property));
            }
            if (!cells.TryLocate(id, out index_, out generation_))
            {
                throw new ArgumentException("object " + id + " is not present in this subscription", nameof(id));
            }
            Id = id;
            Config = config;
            ReadStore();
        }

        /// <summary>The object this reckoner extrapolates, whether or not it is still present.</summary>
        public ObjectId Id { get; }

        /// <summary>
        /// The smoothing configuration, as C++'s getConfig and setConfig: a copy either way. A change applies from the
        /// next answer computed; set it on the subscription's component runner.
        /// </summary>
        /// <exception cref="ArgumentNullException">The value set is null.</exception>
        /// <exception cref="WrongThreadException">Set off the subscription's component runner.</exception>
        public DrConfig Config
        {
            get { return config_.Copy(); }
            set
            {
                cells_.CheckThread();
                if (value == null)
                {
                    throw new ArgumentNullException(nameof(value));
                }
                config_ = value.Copy();
                libraryConfig_ = config_.ToNative();
            }
        }

        /// <summary>
        /// Whether the object is still in the subscription. Once it has left, the reckoner answers from the last value
        /// it held.
        /// </summary>
        /// <exception cref="WrongThreadException">Read off the subscription's component runner.</exception>
        public bool IsAlive
        {
            get
            {
                cells_.CheckThread();
                ReadStore();
                return alive_;
            }
        }

        /// <summary>
        /// Builds the reckoner of a present object over its RPR spatial property, with Sen's default configuration, as
        /// the overload that takes a <see cref="DrConfig"/> does.
        /// </summary>
        /// <typeparam name="TRow">The subscription's row type.</typeparam>
        /// <typeparam name="TObject">The subscription's object type.</typeparam>
        /// <param name="subscription">The subscription that holds the object; not null.</param>
        /// <param name="id">The object, present in the subscription, as its Added lists it.</param>
        /// <param name="property">The name of the object's RPR spatial property; not null.</param>
        /// <returns>The reckoner, which has read the spatial and can answer in the same cycle.</returns>
        /// <exception cref="ArgumentNullException">
        /// <paramref name="subscription"/> or <paramref name="property"/> is null.
        /// </exception>
        /// <exception cref="ArgumentException">
        /// The object is not present, or <paramref name="property"/> names no property the subscription holds as the
        /// RPR spatial: its class lacks it, its selection left it out, or its cells are not the RPR spatial's.
        /// </exception>
        /// <exception cref="WrongThreadException">Called off the subscription's component runner.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public static SpatialReckoner Of<TRow, TObject>(Subscription<TRow, TObject> subscription, ObjectId id,
                                                        string property = "spatial")
            where TRow : struct
            where TObject : struct, IObject
        {
            return Of(subscription, id, new DrConfig(), property);
        }

        /// <summary>
        /// Builds the reckoner of a present object over its RPR spatial property, on the subscription's component
        /// runner.
        /// </summary>
        /// <typeparam name="TRow">The subscription's row type.</typeparam>
        /// <typeparam name="TObject">The subscription's object type.</typeparam>
        /// <param name="subscription">The subscription that holds the object; not null.</param>
        /// <param name="id">The object, present in the subscription, as its Added lists it.</param>
        /// <param name="config">The smoothing configuration; not null, and copied.</param>
        /// <param name="property">The name of the object's RPR spatial property; not null.</param>
        /// <returns>The reckoner, which has read the spatial and can answer in the same cycle.</returns>
        /// <exception cref="ArgumentNullException">
        /// <paramref name="subscription"/>, <paramref name="config"/> or <paramref name="property"/> is null.
        /// </exception>
        /// <exception cref="ArgumentException">
        /// The object is not present, or <paramref name="property"/> names no property the subscription holds as the
        /// RPR spatial: its class lacks it, its selection left it out, or its cells are not the RPR spatial's.
        /// </exception>
        /// <exception cref="WrongThreadException">Called off the subscription's component runner.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public static SpatialReckoner Of<TRow, TObject>(Subscription<TRow, TObject> subscription, ObjectId id,
                                                        DrConfig config, string property = "spatial")
            where TRow : struct
            where TObject : struct, IObject
        {
            if (subscription == null)
            {
                throw new ArgumentNullException(nameof(subscription));
            }
            if (config == null)
            {
                throw new ArgumentNullException(nameof(config));
            }
            return new SpatialReckoner(subscription, id, config, property);
        }

        /// <summary>
        /// The object's situation extrapolated to an instant, unsmoothed: C++'s situation(time) with smoothing off.
        /// </summary>
        /// <param name="time">The instant to extrapolate to, such as the cycle's time; it may be in the future.</param>
        /// <returns>
        /// The situation at <paramref name="time"/>: position and orientation in ECEF, velocity and acceleration in the
        /// frame the spatial's algorithm names.
        /// </returns>
        /// <exception cref="WrongThreadException">Called off the subscription's component runner.</exception>
        public Situation At(TimeStamp time)
        {
            cells_.CheckThread();
            if (at_.Holds(time))
            {
                return at_.Value;
            }
            Situation answer = ExtrapolateAt(time);
            at_.Set(time, answer);
            return answer;
        }

        /// <summary>
        /// The object's situation extrapolated to an instant and smoothed with <see cref="Config"/>: C++'s
        /// situation(time) with smoothing on. Smoothing is world-referenced, so for a body-referenced spatial it
        /// answers <see cref="At"/>'s value and leaves the smoothing state as it was.
        /// </summary>
        /// <param name="time">The instant to extrapolate to, such as the cycle's time; it may be in the future.</param>
        /// <returns>The smoothed situation at <paramref name="time"/>.</returns>
        /// <exception cref="WrongThreadException">Called off the subscription's component runner.</exception>
        /// <remarks>
        /// The smoothing state lasts between calls. Where <see cref="Reckon.Smooth"/> would replace it, as on the first
        /// call, the answer is the extrapolation itself.
        /// </remarks>
        public Situation SmoothedAt(TimeStamp time)
        {
            cells_.CheckThread();
            if (smoothedAt_.Holds(time))
            {
                return smoothedAt_.Value;
            }
            Situation answer = Smoothed(ExtrapolateAt(time));
            smoothedAt_.Set(time, answer);
            return answer;
        }

        /// <summary>
        /// <see cref="At"/>'s value in geodetic coordinates, its vectors rotated from the frame the spatial's algorithm
        /// names: C++'s geodeticSituation(time) with smoothing off.
        /// </summary>
        /// <param name="time">The instant to extrapolate to, such as the cycle's time; it may be in the future.</param>
        /// <returns>
        /// The geodetic situation at <paramref name="time"/>, its velocity and acceleration against North-East-Down.
        /// </returns>
        /// <exception cref="WrongThreadException">Called off the subscription's component runner.</exception>
        public GeodeticSituation GeodeticAt(TimeStamp time)
        {
            cells_.CheckThread();
            if (geodeticAt_.Holds(time))
            {
                return geodeticAt_.Value;
            }
            Situation update = ExtrapolateAt(time);
            GeodeticSituation answer = scratch_.ToGeodetic(api_, algorithm_, in update);
            geodeticAt_.Set(time, answer);
            return answer;
        }

        /// <summary>
        /// <see cref="SmoothedAt"/>'s value in geodetic coordinates: C++'s geodeticSituation(time) with smoothing on.
        /// </summary>
        /// <param name="time">The instant to extrapolate to, such as the cycle's time; it may be in the future.</param>
        /// <returns>
        /// The smoothed geodetic situation at <paramref name="time"/>, its velocity and acceleration against
        /// North-East-Down.
        /// </returns>
        /// <exception cref="WrongThreadException">Called off the subscription's component runner.</exception>
        public GeodeticSituation SmoothedGeodeticAt(TimeStamp time)
        {
            cells_.CheckThread();
            if (smoothedGeodeticAt_.Holds(time))
            {
                return smoothedGeodeticAt_.Value;
            }
            Situation update = Smoothed(ExtrapolateAt(time));
            GeodeticSituation answer = scratch_.ToGeodetic(api_, algorithm_, in update);
            smoothedGeodeticAt_.Set(time, answer);
            return answer;
        }

        // C++'s extrapolateAt without its smoothing: notice a new spatial, then extrapolate the held one to time.
        private Situation ExtrapolateAt(TimeStamp time)
        {
            Notice(time);
            return scratch_.ExtrapolateWritten(api_, algorithm_, time);
        }

        private Situation Smoothed(Situation update)
        {
            if (Reckon.IsBodyReferenced(algorithm_))
            {
                return update;
            }
            scratch_.SmoothWritten(api_, algorithm_, smoothed_, in update, ref libraryConfig_);
            return Blocks.Read(smoothed_);
        }

        // C++'s updateSpatial: a value unlike the one held is taken, its origin the commit time when that lies after the
        // last origin and no later than time, else time, and every cache is cleared.
        private void Notice(TimeStamp time)
        {
            ReadStore();
            if (held_ && seenKey_ == algorithm_ && Same(in seen_, in noticed_))
            {
                return;
            }
            long now = time.NanosecondsSinceEpoch;
            held_ = true;
            algorithm_ = seenKey_;
            origin_ = config_.UseCommitTimeAsOrigin && seenCommit_ > origin_ && seenCommit_ <= now ? seenCommit_ : now;
            noticed_ = seen_;
            noticed_.TimeStamp = new TimeStamp(origin_);
            Blocks.Write(in noticed_, scratch_.Input);
            at_.Clear();
            smoothedAt_.Clear();
            geodeticAt_.Clear();
            smoothedGeodeticAt_.Clear();
        }

        private void ReadStore()
        {
            if (!alive_)
            {
                return;
            }
            ReadOnlySpan<byte> wire;
            long commit;
            if (!cells_.TryCell(index_, generation_, column_, out wire, out commit))
            {
                alive_ = false;
                return;
            }
            seen_ = RprSpatial.ReadCell(wire, default, out seenKey_);
            seenCommit_ = commit;
        }

        // Field by field, as the generated C++ operator== compares a spatial: a NaN differs from itself, -0 equals 0.
        private static bool Same(in Situation a, in Situation b)
        {
            return a.IsFrozen == b.IsFrozen && a.WorldLocation.X == b.WorldLocation.X && a.WorldLocation.Y == b.WorldLocation.Y
                   && a.WorldLocation.Z == b.WorldLocation.Z && a.Orientation.Psi == b.Orientation.Psi
                   && a.Orientation.Theta == b.Orientation.Theta && a.Orientation.Phi == b.Orientation.Phi
                   && a.VelocityVector.X == b.VelocityVector.X && a.VelocityVector.Y == b.VelocityVector.Y
                   && a.VelocityVector.Z == b.VelocityVector.Z && a.AngularVelocity.X == b.AngularVelocity.X
                   && a.AngularVelocity.Y == b.AngularVelocity.Y && a.AngularVelocity.Z == b.AngularVelocity.Z
                   && a.AccelerationVector.X == b.AccelerationVector.X && a.AccelerationVector.Y == b.AccelerationVector.Y
                   && a.AccelerationVector.Z == b.AccelerationVector.Z;
        }

        // One call's last answer and the instant it answered, as Sen's cache holds one per call. It holds only once a call
        // has answered, where Sen's is keyed on the cached instant alone and so answers a query at instant zero from an
        // empty cache.
        private struct Answer<T>
            where T : struct
        {
            private bool valid_;
            private long time_;
            private T value_;

            internal T Value
            {
                get { return value_; }
            }

            internal bool Holds(TimeStamp time)
            {
                return valid_ && time_ == time.NanosecondsSinceEpoch;
            }

            internal void Set(TimeStamp time, T value)
            {
                valid_ = true;
                time_ = time.NanosecondsSinceEpoch;
                value_ = value;
            }

            internal void Clear()
            {
                valid_ = false;
            }
        }
    }

    // A property's id by its name, Sen's own hash, which names no class.
    internal static class Properties
    {
        internal static uint Id(NativeApi api, string property)
        {
            if (property == null)
            {
                throw new ArgumentNullException(nameof(property));
            }
            uint id;
            Status status = api.MemberId(1, Memory.NulTerminatedUtf8(property), out id);
            if (status != Status.Ok)
            {
                throw new ArgumentException("'" + property + "' names no property: " + api.LastError(), nameof(property));
            }
            return id;
        }
    }
}
