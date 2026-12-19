// === DroneEventTests.cs ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;
using NUnit.Framework;
using Airfield;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // Events from C#, the owner and the watcher in two components of one kernel: raised through the C++ generated
    // emitter and delivered through the generated registrations, never Sen's reflection entry, whose uses the C
    // library counts; a change watch hands the value the owner staged; the raise's refusals; and a handler's throw
    // failing its component.
    [TestFixture]
    public sealed class DroneEventTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_events\n";

        // Each raise, at the commit and as Emit.Now, reaches a generated registration once with its arguments, a
        // change watch hands the staged value, and registering takes no by-name entry.
        [Test]
        [Timeout(120000)]
        public void AnEventRaisedInCSharpReachesAGeneratedRegistrationByTheGeneratedPath()
        {
            RaisingOwner owner = new RaisingOwner("owner", EventScenario.Raise);
            EventWatcher watcher = new EventWatcher("watcher", owner, EventScenario.Raise);
            Run(owner, watcher);

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(watcher.Failure, Is.Null, watcher.Failure);
            Assert.That(watcher.Arrivals, Is.EquivalentTo(new[] { "raised-0 wp-0 at 1000", "raised-1 wp-1 at 1001",
                                                                 "raised-0 now-0 at 2000", "raised-1 now-1 at 2001" }),
                        "each raise delivered once, the string and the timestamp as raised");
            Assert.That(watcher.Speeds, Is.EquivalentTo(new[] { "raised-0 10", "raised-1 11" }),
                        "the change watch hands the value the owner staged");
            Assert.That(watcher.EntriesAfterRegistering - watcher.EntriesBeforeRegistering, Is.EqualTo(0UL),
                        "registrations from generated code that took Sen's reflection entry");
        }

        // The two registrations a lambda without in parameters converts to: the arguments alone, and the arguments with
        // the delivery's EventInfo.
        [Test]
        [Timeout(120000)]
        public void AHandlerWithoutInParametersGetsTheArgumentsAndTheEventInfo()
        {
            RaisingOwner owner = new RaisingOwner("owner", EventScenario.WithoutIn);
            EventWatcher watcher = new EventWatcher("watcher", owner, EventScenario.WithoutIn);
            Run(owner, watcher);

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(watcher.Failure, Is.Null, watcher.Failure);
            Assert.That(watcher.Arrivals,
                        Is.EquivalentTo(new[] { "args raised-0 wp-0 at 1000", "args raised-1 wp-1 at 1001",
                                                "args raised-0 now-0 at 2000", "args raised-1 now-1 at 2001",
                                                "info raised-0 wp-0 at 1000 committed",
                                                "info raised-1 wp-1 at 1001 committed",
                                                "info raised-0 now-0 at 2000 committed",
                                                "info raised-1 now-1 at 2001 committed" }),
                        "each raise delivered once to each handler, with its arguments and its commit time");
        }

        // A registration through a handle whose object its subscription saw leave is refused as Detached.
        [Test]
        [Timeout(120000)]
        public void ARegistrationThroughAHandleWhoseObjectLeftIsDetached()
        {
            RaisingOwner owner = new RaisingOwner("owner", EventScenario.Remove);
            EventWatcher watcher = new EventWatcher("watcher", owner, EventScenario.Remove);
            Run(owner, watcher);

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(watcher.Failure, Is.Null, watcher.Failure);
            Assert.That(watcher.AfterRemoval, Is.Not.Null, "the registration after the removal was not refused");
            Assert.That(watcher.AfterRemoval.Kind, Is.EqualTo(SenErrorKind.Detached),
                        watcher.AfterRemoval.ToString());
        }

        // A handler that disposes its own registration at its first delivery gets none of the later raises.
        [Test]
        [Timeout(120000)]
        public void AHandlerThatDisposesItsOwnRegistrationEndsIt()
        {
            RaisingOwner owner = new RaisingOwner("owner", EventScenario.DisposeInHandler);
            EventWatcher watcher = new EventWatcher("watcher", owner, EventScenario.DisposeInHandler);
            Run(owner, watcher);

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(watcher.Failure, Is.Null, watcher.Failure);
            Assert.That(owner.Raises, Is.EqualTo(RaisingOwner.Repeats), "raises before the watcher was done");
            Assert.That(watcher.Arrivals.Length, Is.EqualTo(1),
                        "deliveries after the handler disposed its registration");
        }

        // Every raise Sen would drop or cannot read is refused: before the add, on a later object of the same add,
        // from inside the remove, after the removal, of bytes that are not the arguments, and of an undeclared event.
        [Test]
        [Timeout(120000)]
        public void ARaiseWhileTheObjectIsNotRegisteredOrOfBytesThatAreNotTheArgumentsIsRefused()
        {
            RefusedRaiser owner = new RefusedRaiser("owner");
            KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe,
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                          });

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.Multiple(() =>
            {
                Assert.That(Refusal(owner.BeforeAdd), Does.StartWith("State: "), "a raise before the add");
                Assert.That(Refusal(owner.WrongBytes),
                            Does.StartWith("Internal: ").And.Contain("not exactly the event's arguments"),
                            "bytes that are not the arguments");
                Assert.That(Refusal(owner.AfterRemove), Does.StartWith("Detached: "), "a raise after the removal");
                // The two windows where the object is published to the C library and not registered in Sen:
                // before its registration and after its removal.
                Assert.That(Refusal(owner.InBatch), Does.StartWith("State: "),
                            "a raise on a later object of the same add");
                Assert.That(Refusal(owner.InRemove), Does.StartWith("State: "), "a raise from inside the remove");
                Assert.That(Refusal(owner.NoSuchEvent), Does.Contain("declares no event"),
                            "an id the class does not declare");
            });
        }

        // A handler that throws fails its component at its next hook: no handler or cycle hook of it runs after, and
        // the kernel stops with exit code 1.
        [Test]
        [Timeout(120000)]
        public void AHandlerThatThrowsFailsItsComponentAndTheKernelStopsWithExitCodeOne()
        {
            RaisingOwner owner = new RaisingOwner("owner", EventScenario.ThrowInHandler);
            EventWatcher watcher = new EventWatcher("watcher", owner, EventScenario.ThrowInHandler);
            Counts counts = default;
            KernelRun.RunToItsOwnStop(Yaml, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
                config.Add(owner);
                config.Add(watcher);
            }, 1, () => watcher.Describe() + "; " + owner.Describe(), kernel => counts = kernel.ReadCounts());

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(watcher.Failure, Is.Null, watcher.Failure);
            Assert.That(watcher.Arrivals.Length, Is.EqualTo(1),
                        "handlers run: one, then none of this component's, the second of the same raise included");
            Assert.That(watcher.CyclesAfterTheThrow, Is.EqualTo(0), "cycle hooks run after the handler threw");
            Assert.That(counts.Registrations, Is.EqualTo(0UL), "registrations after the join");
        }

        private static void Run(RaisingOwner owner, EventWatcher watcher)
        {
            Counts counts = default;
            KernelRun.Run(Yaml, watcher, watcher.WaitUntilDone, () => watcher.Describe() + "; " + owner.Describe(),
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                              config.Add(owner);
                          },
                          kernel => counts = kernel.ReadCounts());
            Assert.That(counts.Registrations, Is.EqualTo(0UL), "registrations after the join");
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL), "detached handles the binding never freed");
        }

        // A refusal's kind and text, or "taken" when the raise was not refused.
        private static string Refusal(SenException refused)
        {
            return refused == null ? "taken" : refused.Kind + ": " + refused.Message;
        }
    }

    internal enum EventScenario
    {
        Raise,
        WithoutIn,
        Remove,
        DisposeInHandler,
        ThrowInHandler
    }

    internal sealed class RaisedDrone : PlainDrone
    {
        internal RaisedDrone(string name)
            : base(name, name)
        {
        }

        internal Action WhenRegistered { get; set; }

        internal Action WhenUnregistered { get; set; }

        internal void RaiseArrived(string waypoint, TimeStamp at, Emit mode)
        {
            Arrived(waypoint, at, mode);
        }

        protected override void Registered(RunContext context)
        {
            WhenRegistered?.Invoke();
        }

        protected override void Unregistered(RunContext context)
        {
            WhenUnregistered?.Invoke();
        }

        // The runtime's own raise with three bytes that are not a string and a timestamp.
        internal void RaiseWrongBytes(uint eventId)
        {
            Raise(eventId, new byte[] { 1, 2, 3 }, Emit.OnCommit);
        }

        protected override string DescribeImpl(string prefix, bool @fixed)
        {
            return prefix + Model;
        }
    }

    // Publishes two drones. Once the watcher has registered on both it raises arrived on each, at the commit and as
    // Emit.Now, and stages each one's cruise speed; or, removing, takes the first off its source once the watcher
    // holds it; or, repeating, raises on the first a number of times.
    internal sealed class RaisingOwner : TestComponent
    {
        internal const int Repeats = 5;

        private readonly EventScenario scenario_;
        private readonly List<RaisedDrone> drones_ = new List<RaisedDrone>();
        private int raises_;
        private Source air_;
        private volatile bool watcherReady_;
        private volatile bool raised_;
        private volatile bool removed_;

        internal RaisingOwner(string name, EventScenario scenario)
            : base(name, 3U)
        {
            scenario_ = scenario;
        }

        internal int Raises
        {
            get { return Volatile.Read(ref raises_); }
        }

        internal bool Removed
        {
            get { return removed_; }
        }

        internal void WatcherReady()
        {
            watcherReady_ = true;
        }

        internal override string Describe()
        {
            return "owner: " + drones_.Count + " drones" + (raised_ ? ", raised" : string.Empty)
                   + (removed_ ? ", removed one" : string.Empty) + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            air_ = context.Source("sim.air");
            for (int i = 0; i < 2; i++)
            {
                drones_.Add(new RaisedDrone("raised-" + i));
            }
            air_.Add(drones_);
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (!watcherReady_)
                {
                    return;
                }
                bool repeating = scenario_ == EventScenario.DisposeInHandler
                                 || scenario_ == EventScenario.ThrowInHandler;
                if (repeating && raises_ < Repeats)
                {
                    drones_[0].RaiseArrived("again-" + raises_, new TimeStamp(3000L + raises_), Emit.OnCommit);
                    Volatile.Write(ref raises_, raises_ + 1);
                }
                if (scenario_ == EventScenario.Remove && !removed_)
                {
                    air_.Remove(drones_[0]);
                    removed_ = true;
                }
                bool raising = scenario_ == EventScenario.Raise || scenario_ == EventScenario.WithoutIn;
                if (raising && !raised_)
                {
                    for (int i = 0; i < drones_.Count; i++)
                    {
                        drones_[i].RaiseArrived("wp-" + i, new TimeStamp(1000L + i), Emit.OnCommit);
                        drones_[i].RaiseArrived("now-" + i, new TimeStamp(2000L + i), Emit.Now);
                        drones_[i].CruiseSpeed = 10.0 + i;
                    }
                    raised_ = true;
                }
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }
    }

    // Subscribes to the drones and, once it sees both, registers on each through its generated handle for arrived
    // and for cruise speed's changes, reading the entry count around, or for arrived through the registrations that
    // take an Action; or holds the first drone's handle until its owner removes it, then registers through it.
    internal sealed class EventWatcher : TestComponent
    {
        // Cycles waited once every expected delivery came, or past the owner's last raise, so a delivery made twice or
        // made after a disposal is counted. They bound an absence, which no event can end sooner.
        private const int SettleCycles = 10;

        // Cycles after the handler's throw at which the watcher stops the kernel itself, should the throw be dropped.
        private const int FallbackStopCycles = 50;

        private readonly RaisingOwner owner_;
        private readonly EventScenario scenario_;
        private readonly List<IDisposable> registrations_ = new List<IDisposable>();
        private readonly List<string> arrivals_ = new List<string>();
        private readonly List<string> speeds_ = new List<string>();
        private Drone.Subscription drones_;
        private Drone held_;
        private bool holding_;
        private volatile SenException afterRemoval_;
        private ulong entriesBefore_;
        private ulong entriesAfter_;
        private int settled_;
        private volatile bool threw_;
        private int cyclesAfterThrow_;

        internal EventWatcher(string name, RaisingOwner owner, EventScenario scenario)
            : base(name, 4U)
        {
            owner_ = owner;
            scenario_ = scenario;
        }

        internal ulong EntriesBeforeRegistering
        {
            get { return Interlocked.Read(ref entriesBefore_); }
        }

        internal ulong EntriesAfterRegistering
        {
            get { return Interlocked.Read(ref entriesAfter_); }
        }

        internal string[] Arrivals
        {
            get { lock (arrivals_) { return arrivals_.ToArray(); } }
        }

        internal string[] Speeds
        {
            get { lock (arrivals_) { return speeds_.ToArray(); } }
        }

        internal SenException AfterRemoval
        {
            get { return afterRemoval_; }
        }

        internal int CyclesAfterTheThrow
        {
            get { return Volatile.Read(ref cyclesAfterThrow_); }
        }

        internal override string Describe()
        {
            return "watcher: " + registrations_.Count + " registrations, " + Arrivals.Length + " arrivals, "
                   + Speeds.Length + " speeds" + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM sim.air");
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (IsDone)
                {
                    return;
                }
                switch (scenario_)
                {
                    case EventScenario.Remove:
                        RegisterAfterRemoval();
                        break;
                    case EventScenario.DisposeInHandler:
                        RegisterOnce();
                        break;
                    case EventScenario.ThrowInHandler:
                        RegisterThrowing();
                        break;
                    case EventScenario.WithoutIn:
                        WatchWithoutIn();
                        break;
                    default:
                        Watch();
                        break;
                }
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }

        protected override void OnRunEnded()
        {
            foreach (IDisposable registration in registrations_)
            {
                registration.Dispose();
            }
            drones_?.Dispose();
        }

        private void Watch()
        {
            if (registrations_.Count == 0)
            {
                if (drones_.Count < 2)
                {
                    return;
                }
                Interlocked.Exchange(ref entriesBefore_, NativeApi.ReadCounts().ByNameUses);
                for (int i = 0; i < 2; i++)
                {
                    string name = "raised-" + i;
                    if (!drones_.TryGet(name, out Drone drone))
                    {
                        throw new InvalidOperationException(name + " is not in the subscription");
                    }
                    registrations_.Add(drone.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) =>
                    {
                        lock (arrivals_)
                        {
                            arrivals_.Add(name + " " + args.Waypoint.ToString() + " at "
                                          + args.At.NanosecondsSinceEpoch);
                        }
                    }));
                    registrations_.Add(drone.OnCruiseSpeedChanged((value, info) =>
                    {
                        lock (arrivals_)
                        {
                            speeds_.Add(name + " "
                                        + value.Value.ToString(System.Globalization.CultureInfo.InvariantCulture));
                        }
                    }));
                }
                Interlocked.Exchange(ref entriesAfter_, NativeApi.ReadCounts().ByNameUses);
                owner_.WatcherReady();
                return;
            }
            if (Arrivals.Length >= 4 && Speeds.Length >= 2 && ++settled_ > SettleCycles)
            {
                Done();
            }
        }

        // Registers on each drone through both registrations that take an Action. Each arrival is recorded with the one
        // that delivered it and whether its EventInfo carries the owner's commit time.
        private void WatchWithoutIn()
        {
            if (registrations_.Count == 0)
            {
                if (drones_.Count < 2)
                {
                    return;
                }
                for (int i = 0; i < 2; i++)
                {
                    string name = "raised-" + i;
                    if (!drones_.TryGet(name, out Drone drone))
                    {
                        throw new InvalidOperationException(name + " is not in the subscription");
                    }
                    registrations_.Add(drone.OnArrived(args => Record("args " + Arrival(name, args))));
                    registrations_.Add(drone.OnArrived((args, info) =>
                    {
                        bool committed = info.CommitTime.NanosecondsSinceEpoch > 0L;
                        Record("info " + Arrival(name, args) + (committed ? " committed" : " uncommitted"));
                    }));
                }
                owner_.WatcherReady();
                return;
            }
            if (Arrivals.Length >= 8 && ++settled_ > SettleCycles)
            {
                Done();
            }
        }

        private static string Arrival(string name, Drone.ArrivedArgs args)
        {
            return name + " " + args.Waypoint.ToString() + " at " + args.At.NanosecondsSinceEpoch;
        }

        private void Record(string arrival)
        {
            lock (arrivals_)
            {
                arrivals_.Add(arrival);
            }
        }

        // Registers on the first drone with a handler that disposes its own registration at its first delivery, then
        // waits past the owner's last raise.
        private void RegisterOnce()
        {
            if (registrations_.Count == 0)
            {
                if (!drones_.TryGet("raised-0", out Drone drone))
                {
                    return;
                }
                IDisposable once = null;
                once = drone.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) =>
                {
                    lock (arrivals_)
                    {
                        arrivals_.Add(args.Waypoint.ToString());
                    }
                    once.Dispose();
                });
                registrations_.Add(once);
                owner_.WatcherReady();
                return;
            }
            if (owner_.Raises == RaisingOwner.Repeats && ++settled_ > SettleCycles)
            {
                Done();
            }
        }

        // Registers twice on the first drone with a handler that throws at every delivery: the first throw fails this
        // component at its next hook, so no cycle hook runs after it, and no handler of it either, the second of the
        // same raise included. The stop below is for a throw that is dropped.
        private void RegisterThrowing()
        {
            if (threw_)
            {
                Volatile.Write(ref cyclesAfterThrow_, cyclesAfterThrow_ + 1);
                if (cyclesAfterThrow_ == FallbackStopCycles)
                {
                    RequestStop(0);
                }
                return;
            }
            if (registrations_.Count > 0 || !drones_.TryGet("raised-0", out Drone drone))
            {
                return;
            }
            for (int i = 0; i < 2; i++)
            {
                registrations_.Add(drone.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) =>
                {
                    lock (arrivals_)
                    {
                        arrivals_.Add(args.Waypoint.ToString());
                    }
                    threw_ = true;
                    throw new InvalidOperationException("the handler failed on purpose");
                }));
            }
            owner_.WatcherReady();
        }

        private void RegisterAfterRemoval()
        {
            if (!holding_)
            {
                if (drones_.Count == 2 && drones_.TryGet("raised-0", out Drone first))
                {
                    held_ = first;
                    holding_ = true;
                    owner_.WatcherReady();
                }
                return;
            }
            // The handle sees the departure at the subscription's next cycle after the owner's removal.
            if (!owner_.Removed || drones_.Count == 2)
            {
                return;
            }
            try
            {
                registrations_.Add(held_.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) => { }));
                Fail("a registration through a handle whose object left was taken");
            }
            catch (SenException e)
            {
                afterRemoval_ = e;
            }
            Done();
        }
    }

    // Raises that Sen would drop or cannot read, each caught: before the add, on a later object of the same add,
    // from inside the remove, after the removal, of bytes that are not the arguments, and of an undeclared event.
    internal sealed class RefusedRaiser : TestComponent
    {
        private RaisedDrone drone_;
        private Source air_;
        private volatile bool registered_;
        private int step_;
        private volatile SenException beforeAdd_;
        private volatile SenException wrongBytes_;
        private volatile SenException afterRemove_;
        private volatile SenException inBatch_;
        private volatile SenException inRemove_;
        private volatile SenException noSuchEvent_;

        internal RefusedRaiser(string name)
            : base(name, 3U)
        {
        }

        internal SenException BeforeAdd
        {
            get { return beforeAdd_; }
        }

        internal SenException WrongBytes
        {
            get { return wrongBytes_; }
        }

        internal SenException AfterRemove
        {
            get { return afterRemove_; }
        }

        internal SenException InBatch
        {
            get { return inBatch_; }
        }

        internal SenException InRemove
        {
            get { return inRemove_; }
        }

        internal SenException NoSuchEvent
        {
            get { return noSuchEvent_; }
        }

        internal override string Describe()
        {
            return "raiser: step " + Volatile.Read(ref step_) + ", registered " + registered_
                   + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            air_ = context.Source("sim.air");
            drone_ = new RaisedDrone("refused");
            RaisedDrone first = new RaisedDrone("first");
            // The first of the batch is registered before the second, which it raises on from its own hook.
            first.WhenRegistered = () => inBatch_ = Catch(() => drone_.RaiseArrived("sibling", new TimeStamp(3L),
                                                                                    Emit.OnCommit));
            drone_.WhenRegistered = () => registered_ = true;
            drone_.WhenUnregistered = () => inRemove_ = Catch(() => drone_.RaiseArrived("leaving", new TimeStamp(4L),
                                                                                         Emit.OnCommit));
            beforeAdd_ = Catch(() => drone_.RaiseArrived("early", new TimeStamp(1L), Emit.OnCommit));
            air_.Add(new[] { first, drone_ });
        }

        // Once Sen has registered the drone: the raises of bad bytes, then, a cycle later, the removal and a raise
        // after it.
        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (!registered_)
                {
                    return;
                }
                switch (step_)
                {
                    case 0:
                        uint arrived = MemberIds.Event(NativeApi, "arrived");
                        wrongBytes_ = Catch(() => drone_.RaiseWrongBytes(arrived));
                        noSuchEvent_ = Catch(() => drone_.RaiseWrongBytes(arrived + 1U));
                        break;
                    case 1:
                        air_.Remove(drone_);
                        afterRemove_ = Catch(() => drone_.RaiseArrived("late", new TimeStamp(2L), Emit.OnCommit));
                        Done();
                        break;
                    default:
                        break;
                }
                Volatile.Write(ref step_, step_ + 1);
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }

        private static SenException Catch(Action raise)
        {
            try
            {
                raise();
            }
            catch (SenException e)
            {
                return e;
            }
            return null;
        }
    }
}
