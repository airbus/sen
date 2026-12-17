// === SpatialPublisherTests.cs ========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;
using NUnit.Framework;
using Sen.Util;

namespace Sen.Model.Tests
{
    // An owner publishing through SpatialPublisher, in one run the tests share, each expectation derived from Sen's
    // source: the cycles that stage on a trajectory whose drift crosses the distance and on one that crosses only the
    // angle, the key each motion stages under each frame, the geodetic path, SetFrozen and the refusals.
    [TestFixture]
    public sealed class SpatialPublisherTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_spatial_publisher\n";

        private PublishingOwner owner_;

        [OneTimeSetUp]
        public void RunTheOwner()
        {
            owner_ = new PublishingOwner("owner");
            KernelRun.Run(Yaml, owner_, owner_.WaitUntilDone, owner_.Describe, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
            });
        }

        // Under a 1 m threshold a truth stages at its first value, not while it follows the published line, and again
        // when its drift of 3 m/s reaches 1.2 m on its fourth step past the turn (0.3, 0.6 and 0.9 do not).
        [Test]
        public void ADriftStagesWhenItCrossesTheDistanceThreshold()
        {
            Assert.That(owner_.DistanceStages, Is.EqualTo(new[] { 0, 8 }), owner_.Describe());
        }

        // Under a 0.05 rad threshold a still truth yawing 0.02 rad a step stages at its first value and again at 0.06.
        [Test]
        public void AYawStagesWhenItCrossesTheAngleThreshold()
        {
            Assert.That(owner_.AngleStages, Is.EqualTo(new[] { 0, 3 }), owner_.Describe());
        }

        // Each motion stages under the key Sen's classify chooses for it, in the world frame and in the body frame.
        [Test]
        public void EachMotionStagesUnderTheKeySensClassifyChooses()
        {
            Assert.That(owner_.Keys, Is.EqualTo(PublishingOwner.ExpectedKeys), owner_.Describe());
        }

        // A geodetic truth heading and moving east stages a body key with the body's forward velocity under a body
        // threshold, and a world key with ECEF y under a world one (settable_dead_reckoner_test.cpp works the same).
        [Test]
        public void AGeodeticTruthStagesInTheFrameOfTheThreshold()
        {
            Assert.Multiple(() =>
            {
                Assert.That(owner_.Observed("geodetic, body: key"), Is.EqualTo("DrFPB"), owner_.Describe());
                Assert.That(owner_.Observed("geodetic, body: velocity"),
                            Is.EqualTo(new[] { 10.0F, 0.0F, 0.0F }).Within(1e-3), "the body's forward");
                Assert.That(owner_.Observed("geodetic, world: key"), Is.EqualTo("DrFPW"), owner_.Describe());
                Assert.That(owner_.Observed("geodetic, world: velocity"),
                            Is.EqualTo(new[] { 0.0F, 10.0F, 0.0F }).Within(1e-3), "east is ECEF y");
            });
        }

        // SetSpatial measures the drift from the published value: the same far truth twice in one cycle stages twice,
        // since the published value stays far from it until the commit.
        [Test]
        public void TheDriftIsMeasuredFromThePublishedValue()
        {
            Assert.That(owner_.Observed("the same far truth twice"), Is.EqualTo("staged, staged"), owner_.Describe());
        }

        // A change to the threshold the publisher was given, or to the one it hands back, does not reach it: a truth
        // 30 km off stages under its 1 m.
        [Test]
        public void ThePublisherKeepsACopyOfItsThreshold()
        {
            Assert.That(owner_.Observed("30 km off after the thresholds were changed"), Is.EqualTo("staged"),
                        owner_.Describe());
        }

        // After a moving stage in the same cycle, SetFrozen stages that next value frozen with its key, velocity and
        // location, not the published one.
        [Test]
        public void SetFrozenStagesTheNextValueFrozen()
        {
            Assert.Multiple(() =>
            {
                Assert.That(owner_.Observed("frozen: key"), Is.EqualTo("DrFPW"), owner_.Describe());
                Assert.That(owner_.Observed("frozen: frozen"), Is.EqualTo(true));
                Assert.That(owner_.Observed("frozen: velocity x"), Is.EqualTo(8.0F), "the moving stage's velocity");
                Assert.That(owner_.Observed("frozen: x"), Is.EqualTo(PublishingOwner.X - 7000.0),
                            "the moving stage's location");
            });
        }

        // Over an FV value with no acceleration staged frozen, SetFrozen stages nothing, where staging it again would
        // classify it as FP and change the bytes.
        [Test]
        public void SetFrozenStagesNothingOverAValueAlreadyFrozen()
        {
            Assert.That(owner_.Observed("frozen again over a frozen value"), Is.EqualTo("unchanged"),
                        owner_.Describe());
        }

        // A property the class lacks, one that is no spatial and a threshold out of range are refused at construction,
        // each with its own exception and text.
        [Test]
        public void APublisherRefusesAPropertyThatIsNoSpatialAndAThresholdOutOfRange()
        {
            Assert.Multiple(() =>
            {
                Assert.That(owner_.Observed("refused: no such property"),
                            Does.StartWith("ArgumentException: ").And.Contain("has no property"));
                // A zero cruise speed reads as key 0, whose alternative is 41 bytes where the value is 8.
                Assert.That(owner_.Observed("refused: cruiseSpeed"),
                            Does.StartWith("InvalidOperationException: ").And.Contain("this one is 8"));
                // A threshold the C library would refuse at every SetSpatial is refused here, once.
                Assert.That(owner_.Observed("refused: negative distance"),
                            Does.StartWith("ArgumentOutOfRangeException: ").And.Contain("zero or more"));
                Assert.That(owner_.Observed("refused: unknown frame"),
                            Does.StartWith("ArgumentOutOfRangeException: ").And.Contain("World or Body"));
            });
        }

        // Once warm, a SetSpatial that stages nothing and one that stages allocate nothing on the owner's thread. The
        // ten rounds before the count are the precondition: they take the first calls' one-time work out of it.
        [Test]
        public void SetSpatialAllocatesNothingOnceWarm()
        {
            Assert.That(owner_.Observed("bytes allocated by the warm rounds"), Is.EqualTo(0L), owner_.Describe());
        }
    }

    // One drone and its publishers; each phase runs over the owner's cycles, since the published value is the last
    // commit's and moves only between cycles. What each phase sees is recorded for the tests to read after the run.
    internal sealed class PublishingOwner : TestComponent
    {
        internal const double X = 6378137.0;

        internal static readonly string[] ExpectedKeys =
        {
            "world still DrStatic", "world moving DrFPW", "world moving, turning DrRPW", "world accelerating DrFVW",
            "world accelerating, turning DrRVW", "world turning on the spot DrRPW", "body still DrStatic",
            "body moving DrFPB", "body moving, turning DrRPB", "body accelerating DrFVB",
            "body accelerating, turning DrRVB"
        };

        private const long Step = 100000000L;
        private const long Start = 1000000000L;

        // The distance trajectory takes the first twelve cycles and the angle one the first five; the two cycles after
        // hold the other phases.
        private const int Trajectory = 12;
        private const int AngleTrajectory = 5;

        private readonly object lock_ = new object();
        private readonly List<int> distanceStages_ = new List<int>();
        private readonly List<int> angleStages_ = new List<int>();
        private readonly List<string> keys_ = new List<string>();
        private readonly Observations observed_ = new Observations();
        private SpatialDrone drone_;
        private SpatialDrone turner_;
        private SpatialPublisher world_;
        private SpatialPublisher angle_;
        private uint spatial_;
        private int cycles_;

        internal PublishingOwner(string name)
            : base(name, 3U)
        {
        }

        internal int[] DistanceStages
        {
            get { lock (lock_) { return distanceStages_.ToArray(); } }
        }

        internal int[] AngleStages
        {
            get { lock (lock_) { return angleStages_.ToArray(); } }
        }

        internal string[] Keys
        {
            get { lock (lock_) { return keys_.ToArray(); } }
        }

        internal object Observed(string question)
        {
            return observed_.Of(question);
        }

        internal override string Describe()
        {
            return Volatile.Read(ref cycles_) + " cycles" + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                spatial_ = MemberIds.Property(NativeApi, "spatial");
                drone_ = new SpatialDrone("pub-1");
                turner_ = new SpatialDrone("pub-2");
                Source source = context.Source("local.pub");
                source.Add(drone_);
                source.Add(turner_);
                Refusals();
                world_ = new SpatialPublisher(drone_);
                angle_ = new SpatialPublisher(turner_);
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (Failure != null || IsDone)
            {
                return;
            }
            try
            {
                int k = cycles_;
                Volatile.Write(ref cycles_, k + 1);
                if (k < Trajectory)
                {
                    bool distance = world_.SetSpatial(DistanceTruth(k));
                    bool angle = k < AngleTrajectory && angle_.SetSpatial(AngleTruth(k));
                    lock (lock_)
                    {
                        if (distance)
                        {
                            distanceStages_.Add(k);
                        }
                        if (angle)
                        {
                            angleStages_.Add(k);
                        }
                    }
                    return;
                }
                if (k == Trajectory)
                {
                    KeysPerMotion();
                    return;
                }
                Geodetic("body", ReferenceSystem.Body);
                Geodetic("world", ReferenceSystem.World);
                ReadsThePublishedValue();
                KeepsItsThreshold();
                FrozenReadsTheNextValue();
                observed_.Record("bytes allocated by the warm rounds", () => AllocatedByWarmRounds());
                Done();
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        // On the line x = X + 10 t until the fourth step, then at 13 m/s from there.
        private static Situation DistanceTruth(int k)
        {
            Situation truth = default;
            truth.TimeStamp = new TimeStamp(Start + k * Step);
            double seconds = k * (Step / 1e9);
            double turn = 4 * (Step / 1e9);
            truth.WorldLocation = new Location(k <= 4 ? X + 10.0 * seconds : X + 10.0 * turn + 13.0 * (seconds - turn),
                                               0.0, 0.0);
            truth.VelocityVector = new Velocity(k <= 4 ? 10.0F : 13.0F, 0.0F, 0.0F);
            return truth;
        }

        // Still, yawing by 0.02 rad a step with no angular velocity declared, so only the angle can drift.
        private static Situation AngleTruth(int k)
        {
            Situation truth = default;
            truth.TimeStamp = new TimeStamp(Start + k * Step);
            truth.WorldLocation = new Location(X, 1000.0, 0.0);
            truth.Orientation = new Orientation(0.02F * k, 0.0F, 0.0F);
            return truth;
        }

        private static DrThreshold Threshold(ReferenceSystem frame)
        {
            return new DrThreshold(1.0, 0.05F, frame);
        }

        // Within one cycle the published value stays put, so each truth far from it stages, and the next value, read
        // back, carries the key Sen's classify chose.
        private void KeysPerMotion()
        {
            SpatialPublisher world = new SpatialPublisher(drone_, Threshold(ReferenceSystem.World));
            SpatialPublisher body = new SpatialPublisher(drone_, Threshold(ReferenceSystem.Body));
            Velocity moving = new Velocity(5.0F, 0.0F, 0.0F);
            AngularVelocity turning = new AngularVelocity(0.0F, 0.0F, 0.3F);
            Acceleration accelerating = new Acceleration(1.0F, 0.0F, 0.0F);
            Key(world, "world still", default, default, default);
            Key(world, "world moving", moving, default, default);
            Key(world, "world moving, turning", moving, turning, default);
            Key(world, "world accelerating", moving, default, accelerating);
            Key(world, "world accelerating, turning", moving, turning, accelerating);
            Key(world, "world turning on the spot", default, turning, default);
            Key(body, "body still", default, default, default);
            Key(body, "body moving", moving, default, default);
            Key(body, "body moving, turning", moving, turning, default);
            Key(body, "body accelerating", moving, default, accelerating);
            Key(body, "body accelerating, turning", moving, turning, accelerating);
        }

        private void Key(SpatialPublisher publisher, string motion, Velocity velocity, AngularVelocity angular,
                         Acceleration acceleration)
        {
            string seen;
            try
            {
                Situation truth = default;
                truth.TimeStamp = new TimeStamp(Start + 100 * Step + Keys.Length);
                truth.WorldLocation = new Location(X + 5000.0 + 100.0 * Keys.Length, 0.0, 0.0);
                truth.VelocityVector = velocity;
                truth.AngularVelocity = angular;
                truth.AccelerationVector = acceleration;
                seen = publisher.SetSpatial(in truth) ? Algorithm(drone_.StagedBytes(spatial_)) : "nothing staged";
            }
            catch (Exception e)
            {
                seen = "threw " + e.GetType().Name + ": " + e.Message;
            }
            lock (lock_)
            {
                keys_.Add(motion + " " + seen);
            }
        }

        private static string Algorithm(byte[] staged)
        {
            SpatialAlgorithm algorithm;
            RprSpatial.ToSituation(staged, default, out algorithm);
            return algorithm.ToString();
        }

        // Level on the equator at the prime meridian, heading east and moving east: the key and the velocity staged
        // under a threshold of that frame.
        private void Geodetic(string frame, ReferenceSystem system)
        {
            GeodeticSituation truth = default;
            truth.TimeStamp = new TimeStamp(Start + 200 * Step);
            truth.Orientation = new Orientation(1.5707964F, 0.0F, 0.0F);
            truth.VelocityVector = new Velocity(0.0F, 10.0F, 0.0F);
            Situation staged = default;
            observed_.Record("geodetic, " + frame + ": key", () =>
            {
                SpatialPublisher publisher = new SpatialPublisher(drone_, Threshold(system));
                if (!publisher.SetSpatial(in truth))
                {
                    return "nothing staged";
                }
                SpatialAlgorithm algorithm;
                staged = RprSpatial.ToSituation(drone_.StagedBytes(spatial_), default, out algorithm);
                return algorithm.ToString();
            });
            observed_.Record("geodetic, " + frame + ": velocity",
                             () => new[] { staged.VelocityVector.X, staged.VelocityVector.Y, staged.VelocityVector.Z });
        }

        // The same truth twice in one cycle, each SetSpatial's answer.
        private void ReadsThePublishedValue()
        {
            observed_.Record("the same far truth twice", () =>
            {
                SpatialPublisher publisher = new SpatialPublisher(drone_, Threshold(ReferenceSystem.World));
                Situation truth = default;
                truth.TimeStamp = new TimeStamp(Start + 250 * Step);
                truth.WorldLocation = new Location(X + 20000.0, 0.0, 0.0);
                truth.VelocityVector = new Velocity(3.0F, 0.0F, 0.0F);
                string first = publisher.SetSpatial(in truth) ? "staged" : "nothing staged";
                string second = publisher.SetSpatial(in truth) ? "staged" : "nothing staged";
                return first + ", " + second;
            });
        }

        // On the turner, whose published value has the truth's orientation, so only the distance can stage it.
        private void KeepsItsThreshold()
        {
            observed_.Record("30 km off after the thresholds were changed", () =>
            {
                DrThreshold given = Threshold(ReferenceSystem.World);
                SpatialPublisher publisher = new SpatialPublisher(turner_, given);
                given.DistanceThreshold = 1.0e9;
                publisher.Threshold.DistanceThreshold = 1.0e9;
                Situation truth = AngleTruth(3);
                truth.TimeStamp = new TimeStamp(Start + 260 * Step);
                truth.WorldLocation.X = X + 30000.0;
                return publisher.SetSpatial(in truth) ? "staged" : "nothing staged";
            });
        }

        // SetSpatial stages a moving value this cycle and SetFrozen reads that next value; then over a frozen FV value
        // staged directly, SetFrozen is asked again.
        private void FrozenReadsTheNextValue()
        {
            SpatialPublisher publisher = new SpatialPublisher(turner_, Threshold(ReferenceSystem.World));
            Situation truth = default;
            truth.TimeStamp = new TimeStamp(Start + 300 * Step);
            truth.WorldLocation = new Location(X - 7000.0, 0.0, 0.0);
            truth.VelocityVector = new Velocity(8.0F, 0.0F, 0.0F);
            Situation frozen = default;
            observed_.Record("frozen: key", () =>
            {
                if (!publisher.SetSpatial(in truth))
                {
                    return "the moving truth staged nothing";
                }
                publisher.SetFrozen(truth.TimeStamp, true);
                SpatialAlgorithm algorithm;
                frozen = RprSpatial.ToSituation(turner_.StagedBytes(spatial_), default, out algorithm);
                return algorithm.ToString();
            });
            observed_.Record("frozen: frozen", () => frozen.IsFrozen);
            observed_.Record("frozen: velocity x", () => frozen.VelocityVector.X);
            observed_.Record("frozen: x", () => frozen.WorldLocation.X);
            observed_.Record("frozen again over a frozen value", () =>
            {
                turner_.Spatial = Rpr.SpatialVariantStruct.FromSpatialFVStruct4(new Rpr.SpatialFVStruct(
                    new Rpr.WorldLocationStruct(X - 7000.0, 0.0, 0.0), true,
                    new Rpr.OrientationStruct(0.0F, 0.0F, 0.0F), new Rpr.VelocityVectorStruct(8.0F, 0.0F, 0.0F),
                    new Rpr.AccelerationVectorStruct(0.0F, 0.0F, 0.0F)));
                byte[] before = turner_.StagedBytes(spatial_);
                publisher.SetFrozen(new TimeStamp(truth.TimeStamp.NanosecondsSinceEpoch + Step), true);
                return new ReadOnlySpan<byte>(turner_.StagedBytes(spatial_)).SequenceEqual(before)
                           ? "unchanged"
                           : "staged again";
            });
        }

        // A property the class lacks, one that is no spatial, and thresholds out of range.
        private void Refusals()
        {
            observed_.Record("refused: no such property",
                             () => Observations.Refusal(() => new SpatialPublisher(drone_, "noSuchProperty")));
            observed_.Record("refused: cruiseSpeed",
                             () => Observations.Refusal(() => new SpatialPublisher(drone_, "cruiseSpeed")));
            observed_.Record("refused: negative distance", () => Observations.Refusal(
                () => new SpatialPublisher(drone_, new DrThreshold(-1.0, 0.05F, ReferenceSystem.World))));
            observed_.Record("refused: unknown frame", () => Observations.Refusal(
                () => new SpatialPublisher(drone_, new DrThreshold(1.0, 0.05F, (ReferenceSystem)7))));
        }

        // A hundred rounds of a SetSpatial that stages nothing and one that stages, after ten rounds of the same. The
        // turner's published value is still the angle phase's last stage, which near repeats and far does not.
        // The count is taken outside the lambda, which boxes what it returns: the box would be counted.
        private long AllocatedByWarmRounds()
        {
            SpatialPublisher publisher = new SpatialPublisher(turner_, Threshold(ReferenceSystem.World));
            Situation near = AngleTruth(3);
            Situation far = near;
            far.WorldLocation.X = X + 9000.0;
            for (int i = 0; i < 10; i++)
            {
                Round(publisher, ref near, ref far, i);
            }
            long before = GC.GetAllocatedBytesForCurrentThread();
            for (int i = 10; i < 110; i++)
            {
                Round(publisher, ref near, ref far, i);
            }
            return GC.GetAllocatedBytesForCurrentThread() - before;
        }

        private static void Round(SpatialPublisher publisher, ref Situation near, ref Situation far, int i)
        {
            near.TimeStamp = new TimeStamp(Start + 400 * Step + i);
            far.TimeStamp = near.TimeStamp;
            publisher.SetSpatial(in near);
            publisher.SetSpatial(in far);
        }
    }
}
