// === SpatialReckonerTests.cs =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Buffers.Binary;
using System.Threading;
using NUnit.Framework;
using Airfield;
using Rpr;
using Sen.Interop;
using Sen.Util;
using DrConfig = Sen.Util.DrConfig;

namespace Sen.Model.Tests
{
    // A C# reader of a drone published from C#, in one run the tests share, each answer derived from Sen's source or
    // taken through Sen's functions: the commit-time origin, the cache under a standing instant, the first smoothed
    // call taking the update whole, the geodetic answer from the key's frame, a body key leaving the smoothing state,
    // and the last value kept after the drone leaves.
    [TestFixture]
    public sealed class SpatialReckonerTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_spatial_reckoner\n";

        // Positions in metres, exact but for float noise.
        private const double Metres = 1e-6;

        private SequenceOwner owner_;
        private SpatialReader reader_;

        [OneTimeSetUp]
        public void RunTheReaderBesideTheOwner()
        {
            owner_ = new SequenceOwner("owner");
            reader_ = new SpatialReader("reader", owner_);
            KernelRun.Run(Yaml, reader_, reader_.WaitUntilDone, () => reader_.Describe() + "; " + owner_.Describe(),
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                              config.Add(owner_);
                          });
        }

        // The owner publishes the drone and stages each of its values without failing.
        [Test]
        public void TheOwnerStagesEveryValue()
        {
            Assert.That(owner_.Failure, Is.Null, owner_.Describe());
        }

        // SpatialReckoner.Of refuses an object the subscription does not hold, a property not laid out as the RPR
        // spatial, and a property the subscription lacks.
        [Test]
        public void OfRefusesAnObjectNotPresentAndAPropertyThatIsNoSpatial()
        {
            Assert.Multiple(() =>
            {
                Assert.That(reader_.Observed("Of: an object not present"),
                            Does.StartWith("ArgumentException: ").And.Contain("not present"), reader_.Describe());
                Assert.That(reader_.Observed("Of: cruiseSpeed"),
                            Does.StartWith("ArgumentException: ").And.Contain("not laid out as the RPR spatial"));
                Assert.That(reader_.Observed("Of: no such property"),
                            Does.StartWith("ArgumentException: ").And.Contain("holds no property"));
            });
        }

        // A change to the config the reckoner was given, or to the one it hands back, does not reach it.
        [Test]
        public void TheReckonerKeepsACopyOfItsConfig()
        {
            Assert.That(reader_.Observed("config after both copies changed: max distance"),
                        Is.EqualTo(new DrConfig().MaxDistance), reader_.Describe());
        }

        // The configuration is the subscription's runner's: setting it from another thread throws.
        [Test]
        public void SettingTheConfigOffTheRunnerThrows()
        {
            Assert.That(reader_.Observed("Config set off the runner"), Is.EqualTo("WrongThreadException"),
                        reader_.Describe());
        }

        // Sen's rule: the commit time lies after the last origin (none yet) and before the instant, so it is the
        // origin: A, at (10, 20, 0) m/s, has moved 2.5 m and 5 m a quarter second after its commit.
        [Test]
        public void TheCommitTimeIsTheOriginOfTheFirstAnswer()
        {
            Assert.Multiple(() =>
            {
                Assert.That(reader_.Observed("A a quarter second after its commit: x"),
                            Is.EqualTo(SequenceOwner.X + 2.5).Within(Metres), reader_.Describe());
                Assert.That(reader_.Observed("A a quarter second after its commit: y"), Is.EqualTo(5.0).Within(Metres));
            });
        }

        // Without the commit time the first instant asked is the origin, and it stays the origin for a later one.
        [Test]
        public void WithoutTheCommitTimeTheFirstInstantIsTheOrigin()
        {
            Assert.Multiple(() =>
            {
                Assert.That(reader_.Observed("from the first instant: x at it"), Is.EqualTo(SequenceOwner.X),
                            reader_.Describe());
                Assert.That(reader_.Observed("from the first instant: x a quarter second on"),
                            Is.EqualTo(SequenceOwner.X + 2.5).Within(Metres));
            });
        }

        // A commit later than the instant asked is not the origin: the instant is.
        [Test]
        public void ACommitLaterThanTheInstantIsNotTheOrigin()
        {
            Assert.That(reader_.Observed("a commit after the instant: x"), Is.EqualTo(SequenceOwner.X),
                        reader_.Describe());
        }

        // An unchanged value keeps the origin where it was taken: half a second after A's commit it has moved 5 m and
        // 10 m.
        [Test]
        public void AnUnchangedValueKeepsItsOrigin()
        {
            Assert.Multiple(() =>
            {
                Assert.That(reader_.Observed("A half a second after its commit: x"),
                            Is.EqualTo(SequenceOwner.X + 5.0).Within(Metres), reader_.Describe());
                Assert.That(reader_.Observed("A half a second after its commit: y"), Is.EqualTo(10.0).Within(Metres));
            });
        }

        // The first smoothed call takes the update whole: one of Sen's guards fires on a state never set, the jump from
        // the Earth's centre under a long gap guard, the gap itself under the default.
        [Test]
        public void TheFirstSmoothedAnswerIsTheUpdateWhole()
        {
            Assert.Multiple(() =>
            {
                Assert.That(reader_.Observed("the first smoothed answer, long gap guard"), Is.EqualTo("same"),
                            reader_.Describe());
                Assert.That(reader_.Observed("the first smoothed answer, default config"), Is.EqualTo("same"));
            });
        }

        // A repeated instant answers from the cache, even once a new value is in the store; a moved instant reads the
        // store again, and asked back at the first instant answers the new value taken back to it.
        [Test]
        public void ARepeatedInstantAnswersFromTheCacheAndAMovedOneReadsAgain()
        {
            Assert.Multiple(() =>
            {
                Assert.That(reader_.Observed("A again at a quarter second"), Is.EqualTo("same"), reader_.Describe());
                Assert.That(reader_.Observed("a quarter second after A, with B in the store"), Is.EqualTo("same"));
                Assert.That(reader_.Observed("B taken back to a quarter second after A: metres off B's line"),
                            Is.EqualTo(0.0).Within(Metres));
            });
        }

        // A new value is extrapolated from its own commit: B, at 30 m/s, a quarter second after its commit.
        [Test]
        public void ANewValueIsExtrapolatedFromItsCommit()
        {
            Assert.Multiple(() =>
            {
                Assert.That(reader_.Observed("B a quarter second after its commit: x"),
                            Is.EqualTo(SequenceOwner.X + 100.0 + 7.5).Within(Metres), reader_.Describe());
                Assert.That(reader_.Observed("B a quarter second after its commit: y"), Is.EqualTo(0.0).Within(Metres));
            });
        }

        // An eighth of a second after the smoothing state's last instant, the smoothed answer approaches B and does
        // not reach it.
        [Test]
        public void ASecondSmoothedAnswerApproachesTheUpdate()
        {
            Assert.That(reader_.Observed("the second smoothed answer"), Is.EqualTo("short of the plain extrapolation"),
                        reader_.Describe());
        }

        // A body key, C, is extrapolated through Sen's body path from its commit.
        [Test]
        public void ABodyKeyIsExtrapolatedThroughSensBodyPath()
        {
            Assert.That(reader_.Observed("C through Sen's body path"), Is.EqualTo("same"), reader_.Describe());
        }

        // The geodetic answer takes the frame of the key: a world key's from ECEF, a body key's from the body axes,
        // which differ from what a world key's reading would give.
        [Test]
        public void TheGeodeticAnswerTakesTheFrameOfTheKey()
        {
            Assert.Multiple(() =>
            {
                Assert.That(reader_.Observed("geodetic, world key"), Is.EqualTo("same"), reader_.Describe());
                Assert.That(reader_.Observed("geodetic, body key"), Is.EqualTo("same"));
                Assert.That(reader_.Observed("geodetic, body key read as a world key"),
                            Is.EqualTo("a different velocity"));
            });
        }

        // A body key is not smoothed: the smoothed answers are the plain ones, in ECEF and geodetic.
        [Test]
        public void ABodyKeyIsNotSmoothed()
        {
            Assert.Multiple(() =>
            {
                Assert.That(reader_.Observed("C smoothed"), Is.EqualTo("same"), reader_.Describe());
                Assert.That(reader_.Observed("C smoothed, geodetic"), Is.EqualTo("same"));
            });
        }

        // Sen's reckoner leaves its smoothing state alone for a body key, where the C library alone would copy the
        // update over it: the first smoothed answer under D, a world key after C, starts from the state B left.
        [Test]
        public void ABodyKeyLeavesTheSmoothingStateAlone()
        {
            Assert.That(reader_.Observed("D smoothed from the state B left"), Is.EqualTo("same"), reader_.Describe());
        }

        // After its drone leaves the reckoner reads it as gone and answers from the last value it held, and a new
        // reckoner of it is refused.
        [Test]
        public void AfterItsDroneLeavesTheReckonerAnswersFromItsLastValue()
        {
            Assert.Multiple(() =>
            {
                Assert.That(reader_.Observed("alive after the drone left"), Is.EqualTo(false), reader_.Describe());
                Assert.That(reader_.Observed("the last value, kept"), Is.EqualTo("same"));
                Assert.That(reader_.Observed("Of after the drone left"),
                            Does.StartWith("ArgumentException: ").And.Contain("not present"));
            });
        }

        // Once warm, answers at new instants allocate nothing on the runner. The ten rounds before the count are the
        // precondition: they take the first calls' one-time work out of it.
        [Test]
        public void AnswersAtNewInstantsAllocateNothingOnceWarm()
        {
            Assert.That(reader_.Observed("bytes allocated by the warm answers"), Is.EqualTo(0L), reader_.Describe());
        }
    }

    // Publishes one drone at A, then stages B, then C, then D, then removes it, each when the reader asks.
    internal sealed class SequenceOwner : TestComponent
    {
        internal const double X = 6378137.0;

        private SpatialDrone drone_;
        private Source source_;
        private int wanted_;
        private int done_;

        internal SequenceOwner(string name)
            : base(name, 3U)
        {
        }

        internal override string Describe()
        {
            return "owner at step " + Volatile.Read(ref done_)
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        // 0 A, 1 B, 2 C, 3 D, 4 removed.
        internal void Want(int step)
        {
            Volatile.Write(ref wanted_, step);
        }

        // A: world-referenced, at the origin of the run's x, moving at (10, 20, 0).
        internal static SpatialVariantStruct A()
        {
            return SpatialVariantStruct.FromSpatialFPStruct1(Fp(X, 0.0F, new VelocityVectorStruct(10.0F, 20.0F, 0.0F)));
        }

        // B: world-referenced, 100 m on, moving at (30, 0, 0).
        internal static SpatialVariantStruct B()
        {
            return SpatialVariantStruct.FromSpatialFPStruct1(
                Fp(X + 100.0, 0.0F, new VelocityVectorStruct(30.0F, 0.0F, 0.0F)));
        }

        // C: body-referenced, 200 m on, turned by half a radian, moving forward at 30.
        internal static SpatialVariantStruct C()
        {
            return SpatialVariantStruct.FromSpatialFPStruct5(
                Fp(X + 200.0, 0.5F, new VelocityVectorStruct(30.0F, 0.0F, 0.0F)));
        }

        // D: world-referenced again, 300 m on, moving at (20, 0, 0).
        internal static SpatialVariantStruct D()
        {
            return SpatialVariantStruct.FromSpatialFPStruct1(
                Fp(X + 300.0, 0.0F, new VelocityVectorStruct(20.0F, 0.0F, 0.0F)));
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                drone_ = new SpatialDrone("dr-1");
                drone_.Spatial = A();
                source_ = context.Source("local.dr");
                source_.Add(drone_);
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                int wanted = Volatile.Read(ref wanted_);
                if (wanted == done_)
                {
                    return;
                }
                switch (wanted)
                {
                    case 1:
                        drone_.Spatial = B();
                        break;
                    case 2:
                        drone_.Spatial = C();
                        break;
                    case 3:
                        drone_.Spatial = D();
                        break;
                    default:
                        source_.Remove(drone_);
                        break;
                }
                Volatile.Write(ref done_, wanted);
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        private static SpatialFPStruct Fp(double x, float psi, VelocityVectorStruct velocity)
        {
            return new SpatialFPStruct(new WorldLocationStruct(x, 0.0, 0.0), false,
                                       new OrientationStruct(psi, 0.0F, 0.0F), velocity);
        }
    }

    // Reads the drone through three reckoners and records each answer as the owner's values arrive; each step waits
    // in the store for the value the owner was asked to stage.
    internal sealed class SpatialReader : TestComponent
    {
        private const long Quarter = 250000000L;

        private readonly SequenceOwner owner_;
        private readonly Observations observed_ = new Observations();
        private Drone.Subscription drones_;
        private uint spatial_;
        private ObjectId id_;
        private SpatialReckoner reckoner_;
        private SpatialReckoner fromNow_;
        private SpatialReckoner smoothing_;
        private int step_ = -1;
        private int cycles_;
        private long c1_;
        private long cC_;
        private Situation a1_;
        private Situation cSeen_;
        private Situation stateB_;
        private DrConfig longGap_;

        internal SpatialReader(string name, SequenceOwner owner)
            : base(name, 4U)
        {
            owner_ = owner;
        }

        internal object Observed(string question)
        {
            return observed_.Of(question);
        }

        internal override string Describe()
        {
            return Volatile.Read(ref cycles_) + " cycles, step " + Volatile.Read(ref step_)
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM local.dr");
                spatial_ = MemberIds.Property(NativeApi, "spatial");
            }
            catch (Exception e)
            {
                Fail("subscribing threw: " + e);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            Volatile.Write(ref cycles_, cycles_ + 1);
            if (Failure != null || IsDone)
            {
                return;
            }
            try
            {
                switch (step_)
                {
                    case -1:
                        if (drones_.Count == 1)
                        {
                            OnA();
                        }
                        break;
                    case 1:
                        if (Key() == 1U && VelocityX() == 30.0F)
                        {
                            OnB();
                        }
                        break;
                    case 2:
                        if (Key() == 5U)
                        {
                            OnC();
                        }
                        break;
                    case 3:
                        if (Key() == 1U && VelocityX() == 20.0F)
                        {
                            OnD();
                        }
                        break;
                    case 4:
                        if (drones_.Count == 0)
                        {
                            OnLeft();
                        }
                        break;
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        protected override void OnRunEnded()
        {
            drones_?.Dispose();
        }

        private void OnA()
        {
            id_ = drones_.Objects[0].Id;
            observed_.Record("Of: an object not present", () => Observations.Refusal(
                () => SpatialReckoner.Of(drones_, new ObjectId(id_.Value + 1000U))));
            observed_.Record("Of: cruiseSpeed",
                             () => Observations.Refusal(() => SpatialReckoner.Of(drones_, id_, "cruiseSpeed")));
            observed_.Record("Of: no such property",
                             () => Observations.Refusal(() => SpatialReckoner.Of(drones_, id_, "noSuchProperty")));

            reckoner_ = SpatialReckoner.Of(drones_, id_);
            fromNow_ = SpatialReckoner.Of(drones_, id_, new DrConfig { UseCommitTimeAsOrigin = false });
            // A gap guard long enough that the smoothing check below never takes it, whatever the machine's pace.
            longGap_ = new DrConfig { MaxDeltaTime = Duration.FromSeconds(60.0) };
            smoothing_ = SpatialReckoner.Of(drones_, id_, longGap_);
            observed_.Record("config after both copies changed: max distance", () =>
            {
                DrConfig given = new DrConfig();
                SpatialReckoner copying = SpatialReckoner.Of(drones_, id_, given);
                given.MaxDistance = 1.0;
                copying.Config.MaxDistance = 2.0;
                return copying.Config.MaxDistance;
            });

            c1_ = Commit();
            TimeStamp t1 = new TimeStamp(c1_ + Quarter);
            TimeStamp t2 = new TimeStamp(c1_ + 2 * Quarter);
            observed_.Record("A a quarter second after its commit: x", () =>
            {
                a1_ = reckoner_.At(t1);
                return a1_.WorldLocation.X;
            });
            observed_.Record("A a quarter second after its commit: y", () => a1_.WorldLocation.Y);
            observed_.Record("from the first instant: x at it", () => fromNow_.At(t1).WorldLocation.X);
            observed_.Record("Config set off the runner", () =>
            {
                Exception offRunner = null;
                Thread other = new Thread(() =>
                {
                    try
                    {
                        reckoner_.Config = new DrConfig();
                    }
                    catch (Exception e)
                    {
                        offRunner = e;
                    }
                });
                other.Start();
                other.Join();
                return offRunner == null ? "nothing thrown" : offRunner.GetType().Name;
            });
            observed_.Record("a commit after the instant: x",
                             () => SpatialReckoner.Of(drones_, id_).At(new TimeStamp(c1_ - Quarter)).WorldLocation.X);

            Situation a2 = default;
            observed_.Record("A half a second after its commit: x", () =>
            {
                a2 = reckoner_.At(t2);
                return a2.WorldLocation.X;
            });
            observed_.Record("A half a second after its commit: y", () => a2.WorldLocation.Y);
            observed_.Record("from the first instant: x a quarter second on", () => fromNow_.At(t2).WorldLocation.X);

            observed_.Record("the first smoothed answer, long gap guard",
                             () => SpatialValues.Difference(smoothing_.SmoothedAt(t2), smoothing_.At(t2)));
            observed_.Record("the first smoothed answer, default config",
                             () => SpatialValues.Difference(reckoner_.SmoothedAt(t2), a2));
            observed_.Record("geodetic, world key", () => GeodeticDifference(
                reckoner_.GeodeticAt(t2), Reckon.ToGeodeticSituation(SpatialAlgorithm.DrFPW, in a2)));

            observed_.Record("bytes allocated by the warm answers", () => AllocatedByWarmAnswers(t2));

            // The answers above moved the cache past t1, so this reads the store again, with A still in it.
            observed_.Record("A again at a quarter second", () => SpatialValues.Difference(reckoner_.At(t1), a1_));
            Volatile.Write(ref step_, 1);
            owner_.Want(1);
        }

        private void OnB()
        {
            TimeStamp t1 = new TimeStamp(c1_ + Quarter);
            TimeStamp t2 = new TimeStamp(c1_ + 2 * Quarter);
            observed_.Record("a quarter second after A, with B in the store",
                             () => SpatialValues.Difference(reckoner_.At(t1), a1_));

            long cB = Commit();
            TimeStamp t3 = new TimeStamp(cB + Quarter);
            Situation b3 = default;
            observed_.Record("B a quarter second after its commit: x", () =>
            {
                b3 = reckoner_.At(t3);
                return b3.WorldLocation.X;
            });
            observed_.Record("B a quarter second after its commit: y", () => b3.WorldLocation.Y);
            observed_.Record("B taken back to a quarter second after A: metres off B's line", () =>
                reckoner_.At(t1).WorldLocation.X
                - (SequenceOwner.X + 100.0 + 30.0 * ((t1.NanosecondsSinceEpoch - cB) / 1e9)));

            TimeStamp later = new TimeStamp(t2.NanosecondsSinceEpoch + Quarter / 2);
            observed_.Record("the second smoothed answer", () =>
            {
                stateB_ = smoothing_.SmoothedAt(later);
                Situation plain = smoothing_.At(later);
                return stateB_.WorldLocation.X == plain.WorldLocation.X
                           ? "the plain extrapolation, x " + plain.WorldLocation.X.ToString("R")
                           : "short of the plain extrapolation";
            });
            Volatile.Write(ref step_, 2);
            owner_.Want(2);
        }

        private void OnC()
        {
            cC_ = Commit();
            cSeen_ = HeldC(cC_);
            TimeStamp t4 = new TimeStamp(cC_ + Quarter);
            Situation c4 = default;
            observed_.Record("C through Sen's body path", () =>
            {
                c4 = reckoner_.At(t4);
                return SpatialValues.Difference(c4, Reckon.Extrapolate(SpatialAlgorithm.DrFPB, in cSeen_, t4));
            });
            GeodeticSituation g4 = default;
            observed_.Record("geodetic, body key", () =>
            {
                g4 = reckoner_.GeodeticAt(t4);
                return GeodeticDifference(g4, Reckon.ToGeodeticSituation(SpatialAlgorithm.DrFPB, in c4));
            });
            observed_.Record("geodetic, body key read as a world key", () =>
            {
                GeodeticSituation asWorld = Reckon.ToGeodeticSituation(SpatialAlgorithm.DrFPW, in c4);
                bool same = g4.VelocityVector.X == asWorld.VelocityVector.X
                            && g4.VelocityVector.Y == asWorld.VelocityVector.Y;
                return same ? "the same velocity" : "a different velocity";
            });
            observed_.Record("C smoothed",
                             () => SpatialValues.Difference(smoothing_.SmoothedAt(t4), smoothing_.At(t4)));
            observed_.Record("C smoothed, geodetic",
                             () => GeodeticDifference(smoothing_.SmoothedGeodeticAt(t4), smoothing_.GeodeticAt(t4)));
            Volatile.Write(ref step_, 3);
            owner_.Want(3);
        }

        private void OnD()
        {
            long cD = Commit();
            TimeStamp t6 = new TimeStamp(cD + Quarter);
            observed_.Record("D smoothed from the state B left", () =>
            {
                Situation update = smoothing_.At(t6);
                Situation expected = stateB_;
                Reckon.Smooth(ref expected, in update, longGap_);
                return SpatialValues.Difference(smoothing_.SmoothedAt(t6), expected);
            });
            Volatile.Write(ref step_, 4);
            owner_.Want(4);
        }

        private void OnLeft()
        {
            observed_.Record("alive after the drone left", () => reckoner_.IsAlive);
            TimeStamp t5 = new TimeStamp(cC_ + 4 * Quarter);
            observed_.Record("the last value, kept", () => SpatialValues.Difference(
                reckoner_.At(t5), Reckon.Extrapolate(SpatialAlgorithm.DrFPB, in cSeen_, t5)));
            observed_.Record("Of after the drone left",
                             () => Observations.Refusal(() => SpatialReckoner.Of(drones_, id_)));
            Done();
        }

        // A hundred rounds of the four answers at new instants, after ten rounds of the same.
        // The count is taken outside the lambda, which boxes what it returns: the box would be counted.
        private long AllocatedByWarmAnswers(TimeStamp from)
        {
            for (int i = 0; i < 10; i++)
            {
                Warm(from, i);
            }
            long before = GC.GetAllocatedBytesForCurrentThread();
            for (int i = 10; i < 110; i++)
            {
                Warm(from, i);
            }
            return GC.GetAllocatedBytesForCurrentThread() - before;
        }

        private void Warm(TimeStamp from, int i)
        {
            TimeStamp at = new TimeStamp(from.NanosecondsSinceEpoch + 100 + i);
            reckoner_.At(at);
            reckoner_.SmoothedAt(at);
            reckoner_.GeodeticAt(at);
            reckoner_.SmoothedGeodeticAt(at);
        }

        // The store's commit time for the drone, as the reckoner reads it, through the same internal path.
        private long Commit()
        {
            long commit;
            Cell(out commit);
            return commit;
        }

        private uint Key()
        {
            long commit;
            return BinaryPrimitives.ReadUInt32LittleEndian(Cell(out commit));
        }

        // An FP alternative's velocity x: after the key, the location, the frozen flag and the orientation.
        private float VelocityX()
        {
            long commit;
            return BitConverter.ToSingle(Cell(out commit).Slice(4 + 24 + 1 + 12, 4).ToArray(), 0);
        }

        // The drone's spatial cell in the store; a drone still present always has one.
        private ReadOnlySpan<byte> Cell(out long commit)
        {
            IStoreCells cells = drones_;
            int column;
            uint index;
            uint generation;
            ReadOnlySpan<byte> wire;
            if (!cells.TryColumn(spatial_, out column, out _, out _) || !cells.TryLocate(id_, out index, out generation)
                || !cells.TryCell(index, generation, column, out wire, out commit))
            {
                throw new InvalidOperationException("the drone's cell is not in the store");
            }
            return wire;
        }

        // C as a Situation stamped origin, from SequenceOwner.C: the rest of the members zero.
        private static Situation HeldC(long origin)
        {
            Situation held = default;
            held.TimeStamp = new TimeStamp(origin);
            held.WorldLocation = new Location(SequenceOwner.X + 200.0, 0.0, 0.0);
            held.Orientation = new Orientation(0.5F, 0.0F, 0.0F);
            held.VelocityVector = new Velocity(30.0F, 0.0F, 0.0F);
            return held;
        }

        // "same" when the members the reckoner fills and the instant are equal, else what differs.
        private static string GeodeticDifference(GeodeticSituation got, GeodeticSituation expected)
        {
            if (got.WorldLocation.Latitude != expected.WorldLocation.Latitude
                || got.WorldLocation.Longitude != expected.WorldLocation.Longitude
                || got.WorldLocation.Altitude != expected.WorldLocation.Altitude)
            {
                return "the location differs";
            }
            if (got.Orientation.Psi != expected.Orientation.Psi)
            {
                return "the heading differs";
            }
            if (got.VelocityVector.X != expected.VelocityVector.X || got.VelocityVector.Y != expected.VelocityVector.Y
                || got.VelocityVector.Z != expected.VelocityVector.Z)
            {
                return "the velocity differs";
            }
            return got.TimeStamp == expected.TimeStamp ? "same" : "the instant differs";
        }
    }
}
