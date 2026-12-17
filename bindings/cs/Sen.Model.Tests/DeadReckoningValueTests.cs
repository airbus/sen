// === DeadReckoningValueTests.cs ======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using NUnit.Framework;
using Sen.Util;

namespace Sen.Model.Tests
{
    // Sen.Util over values, no kernel: the RPR spatial's nine alternatives both ways against bytes built by hand, and
    // Reckon's calls to Sen against values derived from Sen's source.
    [TestFixture]
    public sealed class DeadReckoningValueTests
    {
        // A frame error shows up as metres per second, so the tolerance only has to exclude float noise.
        private const double FrameError = 1e-3;

        private static readonly TimeStamp Origin = new TimeStamp(5000000000L);

        // Each alternative's bytes read into a Situation with the key's algorithm, the alternative's members and the
        // rest zero, stamped with the origin given.
        [Test]
        public void EveryAlternativeReadsIntoASituationWithTheRestZero()
        {
            for (uint key = 0; key < SpatialValues.Alternatives; key++)
            {
                byte[] bytes = SpatialValues.Encoded(key);
                SpatialAlgorithm algorithm;
                Situation read = RprSpatial.ToSituation(bytes, Origin, out algorithm);
                Assert.That(algorithm, Is.EqualTo((SpatialAlgorithm)key), "alternative " + key);
                double[] carried = SpatialValues.Fields(SpatialValues.Carried(key, Origin));
                Assert.That(SpatialValues.Fields(read), Is.EqualTo(carried), "alternative " + key);
                Assert.That(read.TimeStamp, Is.EqualTo(Origin));
                Assert.That(RprSpatial.BytesOf((SpatialAlgorithm)key), Is.EqualTo(bytes.Length), "alternative " + key);
            }
        }

        // A Situation carrying every member writes, under each key, the bytes of that alternative and nothing of the
        // members it lacks.
        [Test]
        public void EveryAlternativeIsWrittenFromASituationDroppingTheRest()
        {
            Situation every = SpatialValues.Carried(3, Origin);
            every.AngularAcceleration = new AngularAcceleration(10.0F, 11.0F, 12.0F);
            for (uint key = 0; key < SpatialValues.Alternatives; key++)
            {
                every.WorldLocation.X = 1.5 + key;
                every.IsFrozen = key % 2 == 0;
                byte[] written = new byte[RprSpatial.MaxBytes];
                int length = RprSpatial.Write(in every, (SpatialAlgorithm)key, written);
                Assert.That(written.AsSpan(0, length).ToArray(), Is.EqualTo(SpatialValues.Encoded(key)),
                            "alternative " + key);
            }
        }

        // A key past 8, bytes longer or shorter than the key's alternative, a buffer too small for it and an unknown
        // algorithm are refused, the read naming what it found.
        [Test]
        public void AKeyOrALengthNotTheAlternativesIsRefused()
        {
            byte[] fv = SpatialValues.Encoded(4);
            Situation carried = SpatialValues.Carried(4, Origin);
            SpatialAlgorithm algorithm;
            byte[] badKey = (byte[])fv.Clone();
            badKey[0] = 9;
            ArgumentException key =
                Assert.Throws<ArgumentException>(() => RprSpatial.ToSituation(badKey, Origin, out algorithm));
            Assert.That(key.Message, Does.Contain("0 to 8").And.Contain("9"));
            byte[] longer = new byte[fv.Length + 1];
            fv.CopyTo(longer, 0);
            ArgumentException length =
                Assert.Throws<ArgumentException>(() => RprSpatial.ToSituation(longer, Origin, out algorithm));
            Assert.That(length.Message, Does.Contain("65").And.Contain("66"));
            Assert.Throws<ArgumentException>(
                () => RprSpatial.ToSituation(fv.AsSpan(0, fv.Length - 1), Origin, out algorithm));
            Assert.Throws<ArgumentException>(() => RprSpatial.Write(carried, SpatialAlgorithm.DrFVW, new byte[64]));
            Assert.Throws<ArgumentOutOfRangeException>(
                () => RprSpatial.Write(carried, (SpatialAlgorithm)9, new byte[77]));
        }

        // Sen's arithmetic for FPW is the position plus the velocity times the gap (extrapolateLocationWorld), the zero
        // acceleration adding nothing.
        [Test]
        public void ExtrapolateIsSensArithmeticForTheKey()
        {
            Situation fpw = default;
            fpw.TimeStamp = Origin;
            fpw.WorldLocation = new Location(6378137.0, 0.0, 0.0);
            fpw.VelocityVector = new Velocity(10.0F, 20.0F, 0.0F);
            Situation at = Reckon.Extrapolate(SpatialAlgorithm.DrFPW, in fpw,
                                              new TimeStamp(Origin.NanosecondsSinceEpoch + 250000000L));
            Assert.That(at.WorldLocation.X, Is.EqualTo(6378137.0 + 2.5).Within(1e-9));
            Assert.That(at.WorldLocation.Y, Is.EqualTo(5.0).Within(1e-9));
            Assert.That(at.TimeStamp.NanosecondsSinceEpoch, Is.EqualTo(Origin.NanosecondsSinceEpoch + 250000000L));

            Situation still = Reckon.Extrapolate(SpatialAlgorithm.DrStatic, in fpw,
                                                 new TimeStamp(Origin.NanosecondsSinceEpoch + 1L));
            Assert.That(still.WorldLocation.X, Is.EqualTo(6378137.0));
            Assert.That(still.VelocityVector.X, Is.EqualTo(0.0F), "the static algorithm carries no velocity");
        }

        // The C library hands back what Sen's smooth answered: the zero state takes the first update whole (Sen's gap
        // guard), the next is smoothed, and a smoothing interval of zero replaces, as Sen's guard does.
        [Test]
        public void SmoothAnswersWhatSensSmoothAnswered()
        {
            DrConfig config = new DrConfig();
            Situation update = Moving(Origin);
            Situation state = default;
            Assert.That(Reckon.Smooth(ref state, in update, config), Is.False,
                        "the first update replaces the zero state");
            Assert.That(SpatialValues.Fields(state), Is.EqualTo(SpatialValues.Fields(update)));
            Situation later = Reckon.Extrapolate(SpatialAlgorithm.DrFVW, in update,
                                                 new TimeStamp(Origin.NanosecondsSinceEpoch + 100000000L));
            later.VelocityVector.Y += 1.0F;
            Assert.That(Reckon.Smooth(ref state, in later, config), Is.True, "a close update is smoothed");
            Assert.That(state.VelocityVector.Y, Is.Not.EqualTo(later.VelocityVector.Y),
                        "the bump is approached, not reached");

            DrConfig stepless = new DrConfig { SmoothingInterval = new Duration(0L) };
            Situation after = Reckon.Extrapolate(SpatialAlgorithm.DrFVW, in later,
                                                 new TimeStamp(later.TimeStamp.NanosecondsSinceEpoch + 100000000L));
            // On a thread of its own, left behind if Sen's loop never ends, so a regression fails here and does not
            // hang the suite.
            Situation from = state;
            Situation result = default;
            bool smoothed = true;
            Thread call = new Thread(() =>
            {
                Situation s = from;
                smoothed = Reckon.Smooth(ref s, in after, stepless);
                result = s;
            });
            call.IsBackground = true;
            call.Start();
            Assert.That(call.Join(TimeSpan.FromSeconds(5)), Is.True,
                        "Sen's smooth did not return for an interval of zero");
            Assert.That(smoothed, Is.False, "an interval of zero replaces");
            Assert.That(SpatialValues.Fields(result), Is.EqualTo(SpatialValues.Fields(after)));
        }

        // Level on the equator at the prime meridian, heading east: there north is ECEF z, east ECEF y, down minus
        // ECEF x, and the body's forward is east (as coordinates_test.cpp and settable_dead_reckoner_test.cpp work it).
        [Test]
        public void TheGeodeticConversionsTakeTheAlgorithmAndTheFrame()
        {
            GeodeticSituation geodetic = default;
            geodetic.Orientation = new Orientation(1.5707964F, 0.0F, 0.0F);
            geodetic.VelocityVector = new Velocity(0.0F, 10.0F, 0.0F);
            Situation world = Reckon.ToSituation(in geodetic, ReferenceSystem.World);
            Situation body = Reckon.ToSituation(in geodetic, ReferenceSystem.Body);
            Assert.That(new[] { world.VelocityVector.X, world.VelocityVector.Y, world.VelocityVector.Z },
                        Is.EqualTo(new[] { 0.0F, 10.0F, 0.0F }).Within(FrameError), "east is ECEF y");
            Assert.That(new[] { body.VelocityVector.X, body.VelocityVector.Y, body.VelocityVector.Z },
                        Is.EqualTo(new[] { 10.0F, 0.0F, 0.0F }).Within(FrameError), "east is the body's forward");
            Assert.That(body.WorldLocation.X, Is.EqualTo(world.WorldLocation.X));
            Assert.That(body.Orientation.Psi, Is.EqualTo(world.Orientation.Psi));

            Situation forward = world;
            forward.VelocityVector = new Velocity(10.0F, 0.0F, 0.0F);
            GeodeticSituation fromBody = Reckon.ToGeodeticSituation(SpatialAlgorithm.DrFPB, in forward);
            Assert.That(new[] { fromBody.VelocityVector.X, fromBody.VelocityVector.Y, fromBody.VelocityVector.Z },
                        Is.EqualTo(new[] { 0.0F, 10.0F, 0.0F }).Within(FrameError), "the body's forward is east");
            Situation north = world;
            north.VelocityVector = new Velocity(0.0F, 0.0F, 10.0F);
            GeodeticSituation fromWorld = Reckon.ToGeodeticSituation(SpatialAlgorithm.DrFPW, in north);
            Assert.That(new[] { fromWorld.VelocityVector.X, fromWorld.VelocityVector.Y, fromWorld.VelocityVector.Z },
                        Is.EqualTo(new[] { 10.0F, 0.0F, 0.0F }).Within(FrameError), "ECEF z is north");

            GeodeticSituation outside = geodetic;
            outside.WorldLocation.Latitude = 91.0;
            Assert.Throws<ArgumentOutOfRangeException>(() => Reckon.ToSituation(in outside, ReferenceSystem.World));
        }

        // Sen's classify: nothing moving is static, turning on the spot is not, and the reference system picks the
        // family.
        [Test]
        public void ClassifyAndTheThresholdAreSens()
        {
            Situation still = default;
            Assert.That(Reckon.Classify(in still, ReferenceSystem.World), Is.EqualTo(SpatialAlgorithm.DrStatic));
            Situation turning = default;
            turning.AngularVelocity = new AngularVelocity(0.0F, 0.0F, 0.5F);
            Assert.That(Reckon.Classify(in turning, ReferenceSystem.World), Is.EqualTo(SpatialAlgorithm.DrRPW));
            Situation moving = Moving(Origin);
            Assert.That(Reckon.Classify(in moving, ReferenceSystem.World), Is.EqualTo(SpatialAlgorithm.DrFVW));
            Assert.That(Reckon.Classify(in moving, ReferenceSystem.Body), Is.EqualTo(SpatialAlgorithm.DrFVB));

            Location here = new Location(6378137.0, 0.0, 0.0);
            Location near = new Location(6378137.0 + 0.9, 0.0, 0.0);
            Location far = new Location(6378137.0, 1.2, 0.0);
            Orientation level = default;
            Orientation turned = new Orientation(0.06F, 0.0F, 0.0F);
            double cosine = Math.Cos(0.05 * 0.5);
            Assert.That(Reckon.ExceedsThreshold(in here, in level, in near, in level, 1.0, cosine), Is.False);
            Assert.That(Reckon.ExceedsThreshold(in here, in level, in far, in level, 1.0, cosine), Is.True);
            Assert.That(Reckon.ExceedsThreshold(in here, in level, in here, in turned, 1.0, cosine), Is.True);
            // What the C library refuses, and Sen's function would take, throws.
            Assert.Throws<ArgumentException>(
                () => Reckon.ExceedsThreshold(in here, in level, in far, in level, -1.0, cosine));
            Assert.Throws<ArgumentOutOfRangeException>(
                () => Reckon.ToSituation(default(GeodeticSituation), (ReferenceSystem)7));
        }

        // DrConfig and DrThreshold start from Sen's defaults, and an initializer that sets one field keeps the rest.
        [Test]
        public void TheDefaultsAreSensOwn()
        {
            DrConfig config = new DrConfig();
            Assert.That(config.MaxDistance, Is.EqualTo(100000.0));
            Assert.That(config.MaxDeltaTime.Nanoseconds, Is.EqualTo(1000000000L));
            Assert.That(config.SmoothingInterval.Nanoseconds, Is.EqualTo(20000000L));
            Assert.That(config.UseCommitTimeAsOrigin, Is.True);
            // As C++'s DrConfig{}: setting one field keeps Sen's defaults for the rest.
            DrConfig partial = new DrConfig { MaxDistance = 50000.0 };
            Assert.That(partial.MaxDeltaTime.Nanoseconds, Is.EqualTo(1000000000L));
            Assert.That(partial.PositionConvergenceTime.Nanoseconds, Is.EqualTo(500000000L));
            Assert.That(partial.UseCommitTimeAsOrigin, Is.True);
            DrThreshold threshold = new DrThreshold();
            Assert.That(threshold.DistanceThreshold, Is.EqualTo(1.0));
            Assert.That(threshold.OrientationThreshold, Is.EqualTo(0.05F));
            Assert.That(threshold.ReferenceSystem, Is.EqualTo(ReferenceSystem.World));
        }

        private static Situation Moving(TimeStamp at)
        {
            Situation value = default;
            value.TimeStamp = at;
            value.WorldLocation = new Location(6378137.0, 0.0, 0.0);
            value.VelocityVector = new Velocity(10.0F, 20.0F, 0.0F);
            value.AccelerationVector = new Acceleration(1.0F, 2.0F, 0.0F);
            return value;
        }
    }
}
