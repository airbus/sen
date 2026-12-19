// === ShipOwnerTests.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Hosting;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // A hosting.Ship published from C#, in one run the tests share: its static_no_config flag staged before the add
    // and from Registered, refused after, and read by another component; and every kind of body a caller reaches
    // through the C library's call path: a parent's method, one that answers nothing, a deferred one, one that throws.
    [TestFixture]
    public sealed class ShipOwnerTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_ship\n";

        private ShipReader reader_;
        private ShipOwner owner_;

        [OneTimeSetUp]
        public void RunTheShipAndItsReader()
        {
            reader_ = new ShipReader("reader");
            owner_ = new ShipOwner("owner");
            KernelRun.Run(Yaml, owner_, patience => owner_.WaitUntilDone(patience) && reader_.WaitUntilDone(patience),
                          () => owner_.Describe() + "; " + reader_.Describe(), config =>
                          {
                              config.Link<Hosting.Package>();
                              config.Add(reader_);
                          });
        }

        // The flag is staged before the add and from Registered inside it, and refused once the add has returned,
        // keeping the value staged last.
        [Test]
        public void AStaticNoConfigIsSetUntilTheAddReturnsAndRefusedAfter()
        {
            Assert.Multiple(() =>
            {
                Assert.That(owner_.BeforeAdd, Is.EqualTo("accepted"), "before the add; " + owner_.Describe());
                Assert.That(owner_.Liner.InRegistered, Is.EqualTo("accepted"), "inside the add, from Registered");
                Assert.That(owner_.AfterAdd,
                            Is.EqualTo("State: staging a property of s-1: a read-only static property is set until the "
                                       + "add returns, never after"),
                            "after the add");
                Assert.That(owner_.FlagAfterAdd, Is.EqualTo("PT"), "the flag Registered staged");
            });
        }

        // Another component reads the flag and hull the add published at its first sight of the ship, under the Id
        // the owner's object reports.
        [Test]
        public void AnotherComponentReadsTheFlagStagedInsideTheAdd()
        {
            Assert.That(reader_.Failure, Is.Null, reader_.Failure);
            Assert.That(reader_.Seen, Is.EqualTo("PT, steel"), "what another component reads at its first sight");
            Assert.That(owner_.BuiltId, Is.EqualTo(reader_.SeenId),
                        "the owner's Id is the one a consumer's handle reports");
        }

        // The owner reads its published object's last commit time.
        [Test]
        public void TheOwnerReadsItsPublishedObjectsLastCommit()
        {
            Assert.That(owner_.LastCommitNs, Is.GreaterThan(0L),
                        "a published object's last commit; " + owner_.Describe());
        }

        // A call by id to a method the parent class declares runs the body with its argument and answers its value.
        [Test]
        public void ACallReachesAParentsMethod()
        {
            Assert.That(owner_.Dock, Is.EqualTo("answered True"), owner_.Describe());
            Assert.That(owner_.Liner.Docked, Is.EqualTo(3U), "the berth the body received");
        }

        // A call by id to a method that answers nothing runs the body and completes.
        [Test]
        public void ACallToAMethodThatAnswersNothingCompletes()
        {
            Assert.That(owner_.Steer, Is.EqualTo("answered"), owner_.Describe());
            Assert.That(owner_.Liner.Steered, Is.EqualTo(1.5), "the course the body received");
        }

        // A call by id to a deferred method is answered with what its task ended with.
        [Test]
        public void ACallToADeferredMethodIsAnsweredWhenItsTaskEnds()
        {
            Assert.That(owner_.Plot, Is.EqualTo("answered route to home"), owner_.Describe());
        }

        // A call by id to a body that throws fails as BodyThrew with the body's text.
        [Test]
        public void ACallToABodyThatThrowsFailsWithItsText()
        {
            Assert.That(owner_.NoBerth, Is.EqualTo("BodyThrew: no berth 0 in this test"), owner_.Describe());
        }
    }

    internal sealed class Liner : PlainShip
    {
        private volatile string inRegistered_;
        private uint docked_;
        private double steered_ = double.NaN;

        internal Liner(string name, string hull)
            : base(name, hull)
        {
        }

        internal string InRegistered
        {
            get { return inRegistered_; }
        }

        internal uint Docked
        {
            get { return Volatile.Read(ref docked_); }
        }

        internal double Steered
        {
            get { return Volatile.Read(ref steered_); }
        }

        internal void SetFlag(string value)
        {
            Flag = value;
        }

        protected override void Registered(RunContext context)
        {
            inRegistered_ = Outcomes.Of(() => Flag = "PT", "accepted");
        }

        protected override bool DockImpl(uint berth)
        {
            if (berth == 0U)
            {
                throw new InvalidOperationException("no berth 0 in this test");
            }
            Volatile.Write(ref docked_, berth);
            return true;
        }

        protected override void SteerImpl(double course)
        {
            Volatile.Write(ref steered_, course);
        }

        protected override Task<string> PlotImpl(string to)
        {
            return Task.FromResult("route to " + to);
        }
    }

    // Stages the flag around the add as its run starts, then calls its own ship once it is published.
    internal sealed class ShipOwner : TestComponent
    {
        private Source sea_;
        private Liner liner_;
        private Task<bool> docked_;
        private Task steered_;
        private Task<string> plotted_;
        private Task<bool> noBerth_;
        private int cycles_;
        private ObjectId builtId_;
        private long lastCommitNs_ = -1L;
        private volatile string beforeAdd_;
        private volatile string afterAdd_;
        private volatile string flagAfterAdd_;
        private volatile string dock_;
        private volatile string steer_;
        private volatile string plot_;
        private volatile string noBerthText_;

        internal ShipOwner(string name)
            : base(name, 3U)
        {
        }

        internal Liner Liner { get { return liner_; } }

        internal string BeforeAdd { get { return beforeAdd_; } }

        internal string AfterAdd { get { return afterAdd_; } }

        internal string FlagAfterAdd { get { return flagAfterAdd_; } }

        internal ObjectId BuiltId { get { return builtId_; } }

        internal long LastCommitNs { get { return Volatile.Read(ref lastCommitNs_); } }

        internal string Dock { get { return dock_; } }

        internal string Steer { get { return steer_; } }

        internal string Plot { get { return plot_; } }

        internal string NoBerth { get { return noBerthText_; } }

        internal override string Describe()
        {
            return cycles_ + " cycles, dock " + dock_ + ", steer " + steer_ + ", plot " + plot_ + ", dock(0) "
                   + noBerthText_ + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                sea_ = context.Source("local.sea");
                liner_ = new Liner("s-1", "steel");
                builtId_ = liner_.Id;
                beforeAdd_ = Outcomes.Of(() => liner_.SetFlag("ES"), "accepted");
                sea_.Add(liner_);
                afterAdd_ = Outcomes.Of(() => liner_.SetFlag("FR"), "accepted");
                flagAfterAdd_ = liner_.Flag;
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
                cycles_++;
                if (cycles_ == 2)
                {
                    Volatile.Write(ref lastCommitNs_, liner_.LastCommitTime.NanosecondsSinceEpoch);
                    uint dock = MemberIds.Method(NativeApi, "dock");
                    WireWriter berth = new WireWriter(4);
                    berth.WriteUInt32(3U);
                    docked_ = ObjectCalls.Call(NativeApi, liner_.NativeHandle, dock, berth.ToArray(),
                                               TestOptions.CallDeadline, Decode.Bool);
                    WireWriter course = new WireWriter(8);
                    course.WriteFloat64(1.5);
                    steered_ = ObjectCalls.Call(NativeApi, liner_.NativeHandle, MemberIds.Method(NativeApi, "steer"),
                                                course.ToArray(), TestOptions.CallDeadline);
                    WireWriter to = new WireWriter(16);
                    to.WriteUtf8("home");
                    plotted_ = ObjectCalls.Call(NativeApi, liner_.NativeHandle, MemberIds.Method(NativeApi, "plot"),
                                                to.ToArray(), TestOptions.CallDeadline, Decode.Utf8);
                    WireWriter none = new WireWriter(4);
                    none.WriteUInt32(0U);
                    noBerth_ = ObjectCalls.Call(NativeApi, liner_.NativeHandle, dock, none.ToArray(),
                                                TestOptions.CallDeadline, Decode.Bool);
                }
                if (docked_ != null && dock_ == null && docked_.IsCompleted && steered_.IsCompleted
                    && plotted_.IsCompleted && noBerth_.IsCompleted)
                {
                    steer_ = Outcomes.Of(steered_);
                    plot_ = Outcomes.Of(plotted_);
                    noBerthText_ = Answered(noBerth_);
                    dock_ = Answered(docked_);
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        // "answered" and the value, or how the call failed.
        private static string Answered(Task<bool> call)
        {
            return call.Status == TaskStatus.RanToCompletion ? "answered " + call.Result : Outcomes.Of(call);
        }
    }

    // Reads the ship's flag and hull at its first sight of it.
    internal sealed class ShipReader : TestComponent
    {
        private Ship.Subscription ships_;
        private ObjectId seenId_;
        private volatile string seenText_;

        internal ShipReader(string name)
            : base(name, 4U)
        {
        }

        internal string Seen { get { return seenText_; } }

        internal ObjectId SeenId { get { return seenId_; } }

        internal override string Describe()
        {
            return "reader saw " + (seenText_ ?? "nothing") + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM local.sea");
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (seenText_ == null && ships_.Count == 1)
                {
                    Ship.Row row = ships_.Rows[0];
                    seenId_ = ships_.Objects[0].Id;
                    seenText_ = row.Flag.ToString() + ", " + row.Hull.ToString();
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        protected override void OnRunEnded()
        {
            ships_?.Dispose();
        }
    }
}
