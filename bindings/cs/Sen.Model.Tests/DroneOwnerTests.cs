// === DroneOwnerTests.cs ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Airfield;
using Rpr;

namespace Sen.Model.Tests
{
    // Drones published from C# through the generated Drone.Base, with nothing of airfield imported by the
    // configuration. One run of the owner and a reader in another component serves every test here.
    [TestFixture]
    public sealed class DroneOwnerTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_owner\n";

        private DroneOwner owner_;
        private OwnedDroneReader reader_;

        [OneTimeSetUp]
        public void RunTheOwnerAndTheReader()
        {
            owner_ = new DroneOwner("owner");
            reader_ = new OwnedDroneReader("reader");
            KernelRun.Run(Yaml, reader_, reader_.WaitUntilDone, reader_.Describe, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
                config.Add(owner_);
            });
            Assert.That(owner_.Failure, Is.Null, owner_.Failure);
            Assert.That(reader_.Failure, Is.Null, reader_.Failure);
        }

        // A reader in another component of the same kernel sees both drones with the values their owner staged.
        [Test]
        public void ADronePublishedFromCSharpIsReadByAnotherComponent()
        {
            Assert.That(reader_.Seen, Is.EqualTo("quad, quad: 120 and 0"));
        }

        // The owner's own stage over the checked hook and one outside Speed's range are refused with Sen's text, and
        // the next value stays what it was.
        [Test]
        public void TheOwnersOwnStageMeetsItsCheckedHookAndSpeedsRange()
        {
            Assert.That(owner_.OverHook, Is.EqualTo("Refused: invalid value for property cruiseSpeed"),
                        "the owner's own stage, its hook");
            Assert.That(owner_.OverRange, Is.EqualTo("Refused: 800.000000 is out of the range [0.000000, 700.000000]"),
                        "the owner's own stage, Speed's range");
            Assert.That(owner_.NextAfterRefusals, Is.EqualTo(120.0), "the next value after the two refused stages");
        }

        // A request over the checked hook is refused with the hook's text; one inside it is accepted and read back,
        // and the hook runs on the owner's thread, not the requester's.
        [Test]
        public void ARequestMeetsTheSameHookOnTheOwnersThread()
        {
            Assert.That(reader_.RequestOverHook, Does.Contain("invalid value for property cruiseSpeed"));
            Assert.That(reader_.ReadBack, Is.EqualTo(300.0));
            Assert.That(owner_.First.RequestHookThread, Is.EqualTo(owner_.ThreadId),
                        "the request's hook, on the owner's thread");
            Assert.That(owner_.First.RequestHookThread, Is.Not.EqualTo(reader_.ThreadId), "and not on the requester's");
        }

        // The checked hook is asked once for each value staged or requested: 120 and 600 staged, 600 and 300
        // requested, never 800, which Speed's range refuses first. The second drone is never asked.
        [Test]
        public void TheCheckedHookIsAskedOnceForEachValueItChecks()
        {
            Assert.That(owner_.First.HookAsked, Is.EquivalentTo(new[] { 120.0, 600.0, 600.0, 300.0 }));
            Assert.That(owner_.Second.HookAsked, Is.Empty);
        }

        // Each drone's Registered runs once and its Update runs while it is published. The number of updates depends
        // on how many cycles the run took, so only its presence is checked.
        [Test]
        public void EachDronesLifecycleHooksRun()
        {
            Assert.That(owner_.First.Registrations, Is.EqualTo(1), "the first drone's Registered");
            Assert.That(owner_.Second.Registrations, Is.EqualTo(1), "the second drone's Registered");
            Assert.That(owner_.First.Updates, Is.GreaterThan(0), "the first drone's Update");
            Assert.That(owner_.Second.Updates, Is.GreaterThan(0), "the second drone's Update");
        }

        // A construction under a name Sen refuses throws Sen's text unchanged.
        [Test]
        public void ANameSenRefusesThrowsSensOwnText()
        {
            Assert.That(owner_.BadName,
                        Is.EqualTo("Refused: object names cannot contain literal space characters ' ': name \"q 1\" "
                                   + "is invalid"),
                        "a construction Sen refuses, its text unchanged");
        }
    }

    // A drone whose checked hook refuses a cruise speed over 500, writing down each value it is asked and the thread
    // of the request that asks 300.
    internal sealed class Quadcopter : Drone.Base
    {
        private readonly object lock_ = new object();
        private readonly List<double> hookAsked_ = new List<double>();
        private int registrations_;
        private int updates_;
        private int requestHookThread_;

        internal Quadcopter(string name)
            : base(name, default(EntityTypeStruct), default(EntityIdentifierStruct), default(EntityTypeStruct), "quad")
        {
        }

        internal double[] HookAsked
        {
            get
            {
                lock (lock_)
                {
                    return hookAsked_.ToArray();
                }
            }
        }

        internal int Registrations
        {
            get { return Volatile.Read(ref registrations_); }
        }

        internal int Updates
        {
            get { return Volatile.Read(ref updates_); }
        }

        internal int RequestHookThread
        {
            get { return Volatile.Read(ref requestHookThread_); }
        }

        protected override bool CruiseSpeedAcceptsSet(Speed value)
        {
            lock (lock_)
            {
                hookAsked_.Add(value.Value);
            }
            if (value.Value == 300.0)
            {
                // Only the reader's request asks for 300.
                Volatile.Write(ref requestHookThread_, Environment.CurrentManagedThreadId);
            }
            return value.Value <= 500.0;
        }

        protected override string DescribeImpl(string prefix, bool @fixed)
        {
            return prefix + Model + " (c#)";
        }

        protected override bool TakeOffImpl(TimeStamp at)
        {
            State = FlightState.Airborne;
            return true;
        }

        protected override void Registered(RunContext context)
        {
            Interlocked.Increment(ref registrations_);
        }

        protected override void Update(RunContext context)
        {
            Interlocked.Increment(ref updates_);
        }
    }

    // Publishes two drones as its run starts, the first at 120, and tries two stages its hook and Speed's range refuse.
    internal sealed class DroneOwner : TestComponent
    {
        private volatile string overHook_;
        private volatile string overRange_;
        private volatile string badName_;
        private double nextAfterRefusals_ = double.NaN;
        private int threadId_;
        private Source air_;
        private Quadcopter first_;
        private Quadcopter second_;

        internal DroneOwner(string name)
            : base(name, 3U)
        {
        }

        internal string OverHook
        {
            get { return overHook_; }
        }

        internal string OverRange
        {
            get { return overRange_; }
        }

        internal string BadName
        {
            get { return badName_; }
        }

        internal double NextAfterRefusals
        {
            get { return Volatile.Read(ref nextAfterRefusals_); }
        }

        internal int ThreadId
        {
            get { return Volatile.Read(ref threadId_); }
        }

        internal Quadcopter First
        {
            get { return Volatile.Read(ref first_); }
        }

        internal Quadcopter Second
        {
            get { return Volatile.Read(ref second_); }
        }

        internal override string Describe()
        {
            return "owner: over the hook " + overHook_ + ", over the range " + overRange_
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                Volatile.Write(ref threadId_, Environment.CurrentManagedThreadId);
                air_ = context.Source("local.own");
                badName_ = Outcomes.Of(() => new Quadcopter("q 1"), "accepted");
                Quadcopter first = new Quadcopter("q-1");
                Quadcopter second = new Quadcopter("q-2");
                first.CruiseSpeed = 120.0;
                overHook_ = Outcomes.Of(() => first.CruiseSpeed = 600.0, "accepted");
                overRange_ = Outcomes.Of(() => first.CruiseSpeed = 800.0, "accepted");
                Volatile.Write(ref nextAfterRefusals_, first.CruiseSpeed.Value);
                Volatile.Write(ref first_, first);
                Volatile.Write(ref second_, second);
                air_.Add(new[] { first, second }, refusal => Fail("Sen refused the publication: " + refusal.Detail));
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }
    }

    // Reads both drones, then requests the first one twice: over its hook, refused; at 300, read back.
    internal sealed class OwnedDroneReader : TestComponent
    {
        private readonly object lock_ = new object();
        private Drone.Subscription drones_;
        private Task<RequestOutcome> overHook_;
        private Task<RequestOutcome> accepted_;
        private ObjectId first_;
        private string seen_;
        private string requestOverHook_;
        private double readBack_ = double.NaN;
        private int cycles_;
        private int threadId_;

        internal OwnedDroneReader(string name)
            : base(name, 4U)
        {
        }

        internal string Seen { get { lock (lock_) { return seen_; } } }

        internal string RequestOverHook { get { lock (lock_) { return requestOverHook_; } } }

        internal double ReadBack { get { lock (lock_) { return readBack_; } } }

        internal int ThreadId { get { return Volatile.Read(ref threadId_); } }

        internal override string Describe()
        {
            lock (lock_)
            {
                return cycles_ + " cycles, seen " + seen_ + ", over the hook " + requestOverHook_ + ", read back "
                       + readBack_ + (Failure == null ? string.Empty : ", failed: " + Failure);
            }
        }

        protected override void OnRunStarting(RunContext context)
        {
            Volatile.Write(ref threadId_, Environment.CurrentManagedThreadId);
            drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM local.own");
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                lock (lock_)
                {
                    cycles_++;
                    if (drones_.Count != 2)
                    {
                        return;
                    }
                    if (overHook_ == null)
                    {
                        Ask();
                        return;
                    }
                    Watch();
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

        private void Ask()
        {
            Drone.Row a = drones_.Rows[0];
            Drone.Row b = drones_.Rows[1];
            int first = a.CruiseSpeed.Value == 120.0 ? 0 : 1;
            Drone.Row firstRow = first == 0 ? a : b;
            Drone.Row secondRow = first == 0 ? b : a;
            seen_ = firstRow.Model + ", " + secondRow.Model + ": " + firstRow.CruiseSpeed.Value + " and "
                    + secondRow.CruiseSpeed.Value;
            Drone handle = drones_.Objects[first];
            first_ = handle.Id;
            overHook_ = handle.SetNextCruiseSpeedAsync(600.0, TestOptions.CallDeadline);
            accepted_ = handle.SetNextCruiseSpeedAsync(300.0, TestOptions.CallDeadline);
        }

        private void Watch()
        {
            if (!overHook_.IsCompleted || !accepted_.IsCompleted)
            {
                return;
            }
            if (overHook_.Status != TaskStatus.RanToCompletion || accepted_.Status != TaskStatus.RanToCompletion)
            {
                Fail("a request ended " + overHook_.Status + " and " + accepted_.Status);
                return;
            }
            requestOverHook_ = overHook_.Result.Refused ? overHook_.Result.Message : "accepted";
            if (!accepted_.Result.Accepted)
            {
                Fail("300 was refused: " + accepted_.Result.Message);
                return;
            }
            ObjectList<Drone> handles = drones_.Objects;
            for (int i = 0; i < handles.Count; i++)
            {
                if (handles[i].Id == first_ && drones_.Rows[i].CruiseSpeed.Value == 300.0)
                {
                    readBack_ = 300.0;
                    Done();
                }
            }
        }
    }
}
