// === DrConfig.cs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System.Runtime.InteropServices;
using Sen.Interop;

namespace Sen.Util
{
    /// <summary>
    /// Sen's DrConfig: how a reader smooths its extrapolation and where it measures from. The constructor fills in
    /// Sen's defaults, as C++'s <c>DrConfig{}</c> does, so <c>new DrConfig { MaxDistance = 5e4 }</c> keeps the rest of
    /// them. Whoever takes one keeps a copy, so a change made afterwards reaches nobody.
    /// </summary>
    /// <remarks>
    /// It has no smoothing flag, since smoothing is a call here (<see cref="SpatialReckoner.SmoothedAt"/>), and no
    /// algorithm, which a spatial carries and only C++'s DeadReckonerBase reads from its configuration.
    /// </remarks>
    public sealed class DrConfig
    {
        /// <summary>A configuration holding Sen's defaults, read from Sen once per process.</summary>
        public DrConfig()
        {
            Sen.Interop.DrConfig sen = Defaults.Config;
            MaxDistance = sen.MaxDistanceM;
            MaxDeltaTime = new Duration(sen.MaxDeltaNs);
            SmoothingInterval = new Duration(sen.SmoothingIntervalNs);
            PositionConvergenceTime = new Duration(sen.PositionConvergenceNs);
            PositionDamping = sen.PositionDamping;
            OrientationConvergenceTime = new Duration(sen.OrientationConvergenceNs);
            OrientationDamping = sen.OrientationDamping;
            // Sen's own default, which the C library's configuration does not carry.
            UseCommitTimeAsOrigin = true;
        }

        /// <summary>The largest displacement smoothed, metres: a larger jump replaces the smoothing state.</summary>
        public double MaxDistance { get; set; }

        /// <summary>The largest time step smoothed: a larger gap replaces the smoothing state.</summary>
        public Duration MaxDeltaTime { get; set; }

        /// <summary>The longest step the smoothed solution is advanced by; zero or less turns smoothing off.</summary>
        public Duration SmoothingInterval { get; set; }

        /// <summary>How long the smoothed position takes to reach the updated position.</summary>
        public Duration PositionConvergenceTime { get; set; }

        /// <summary>The dimensionless damping coefficient of the smoothed position.</summary>
        public double PositionDamping { get; set; }

        /// <summary>How long the smoothed orientation takes to reach the updated orientation.</summary>
        public Duration OrientationConvergenceTime { get; set; }

        /// <summary>The dimensionless damping coefficient of the smoothed orientation.</summary>
        public double OrientationDamping { get; set; }

        /// <summary>
        /// Whether a <see cref="SpatialReckoner"/> takes the instant the producer committed the value as the
        /// extrapolation's origin; set it false when the producer's clock is not the reader's. Sen's default is true.
        /// </summary>
        public bool UseCommitTimeAsOrigin { get; set; }

        internal DrConfig Copy()
        {
            return (DrConfig)MemberwiseClone();
        }

        internal Sen.Interop.DrConfig ToNative()
        {
            Sen.Interop.DrConfig config = default;
            config.Size = (uint)Marshal.SizeOf(typeof(Sen.Interop.DrConfig));
            config.MaxDistanceM = MaxDistance;
            config.MaxDeltaNs = MaxDeltaTime.Nanoseconds;
            config.SmoothingIntervalNs = SmoothingInterval.Nanoseconds;
            config.PositionConvergenceNs = PositionConvergenceTime.Nanoseconds;
            config.PositionDamping = PositionDamping;
            config.OrientationConvergenceNs = OrientationConvergenceTime.Nanoseconds;
            config.OrientationDamping = OrientationDamping;
            return config;
        }
    }

    /// <summary>
    /// Sen's DrThreshold: how far a <see cref="SpatialPublisher"/>'s extrapolation may drift before it stages the
    /// spatial, as a distance per ECEF axis and an angle between orientations, and the algorithm family a staged
    /// spatial takes. The parameterless constructor fills in Sen's defaults, as C++'s <c>DrThreshold{}</c> does.
    /// Whoever takes one keeps a copy.
    /// </summary>
    public sealed class DrThreshold
    {
        /// <summary>A threshold holding Sen's defaults, read from Sen once per process.</summary>
        public DrThreshold()
        {
            Sen.Interop.DrThreshold sen = Defaults.Threshold;
            DistanceThreshold = sen.DistanceM;
            OrientationThreshold = sen.OrientationRad;
            ReferenceSystem = Dr.FromNative(sen.ReferenceSystem);
        }

        /// <summary>
        /// A threshold from a distance, an angle and a reference system. Nothing is checked here: the
        /// <see cref="SpatialPublisher"/> that takes it refuses a value out of range.
        /// </summary>
        /// <param name="distanceThreshold">The distance on any one ECEF axis, metres; zero or more.</param>
        /// <param name="orientationThreshold">The angle between orientations, radians; finite.</param>
        /// <param name="referenceSystem">The algorithm family a staged spatial is tagged with, World or Body.</param>
        public DrThreshold(double distanceThreshold, float orientationThreshold, ReferenceSystem referenceSystem)
        {
            DistanceThreshold = distanceThreshold;
            OrientationThreshold = orientationThreshold;
            ReferenceSystem = referenceSystem;
        }

        /// <summary>Metres: a position this far or farther from the extrapolation on any ECEF axis is staged.</summary>
        public double DistanceThreshold { get; set; }

        /// <summary>Radians: an orientation more than this angle from the extrapolation's is staged.</summary>
        public float OrientationThreshold { get; set; }

        /// <summary>
        /// The algorithm family a staged spatial is tagged with; not the frame the thresholds are compared in.
        /// </summary>
        public ReferenceSystem ReferenceSystem { get; set; }

        internal DrThreshold Copy()
        {
            return (DrThreshold)MemberwiseClone();
        }
    }

    // Sen's two defaults, read through the C library at first use so that nothing here restates them.
    internal static class Defaults
    {
        private static readonly object lock_ = new object();
        private static bool read_;
        private static Sen.Interop.DrConfig config_;
        private static Sen.Interop.DrThreshold threshold_;

        internal static Sen.Interop.DrConfig Config
        {
            get
            {
                Read();
                return config_;
            }
        }

        internal static Sen.Interop.DrThreshold Threshold
        {
            get
            {
                Read();
                return threshold_;
            }
        }

        private static void Read()
        {
            lock (lock_)
            {
                if (read_)
                {
                    return;
                }
                NativeApi api = NativeApi.Get();
                Sen.Interop.DrConfig config = default;
                config.Size = (uint)Marshal.SizeOf(typeof(Sen.Interop.DrConfig));
                Sen.Interop.DrThreshold threshold = default;
                threshold.Size = (uint)Marshal.SizeOf(typeof(Sen.Interop.DrThreshold));
                Dr.Check(api, api.DrDefaults(ref config, ref threshold), "reading Sen's dead reckoning defaults");
                config_ = config;
                threshold_ = threshold;
                read_ = true;
            }
        }
    }
}
