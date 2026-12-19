// === ExportHookTests.cs ==============================================================================================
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
using Sen.Interop;

namespace Sen.Model.Tests
{
    // What an object a pipeline built may do inside its hooks, as a component's object does, and what is released
    // when it leaves, including when a child it added throws in a hook.
    [TestFixture]
    public sealed class ExportHookTests
    {
        [SetUp]
        public void ForgetWhatTheDronesRecorded()
        {
            WorkingDrone.Reset();
            KeepingDrone.Reset();
            AddingParentDrone.Reset();
            RemovingParentDrone.Reset();
        }

        // Inside a hook of an object a pipeline built, what a component's object does works: a source, a subscription,
        // an object of its own, a call and an event registration; an await resumes on the pipeline's thread.
        [Test]
        [Timeout(120000)]
        public void InsideABuiltObjectWhatAComponentsObjectDoesWorksAndAnAwaitResumes()
        {
            DroneSeer seer = new DroneSeer("seer", "sim.refusals", 1, true);
            string yaml = ExportYaml.Pipeline(
                ExportYaml.DroneEntry("sim.refusals", "airfield.WorkingDrone", "working", "model-r", true));
            using (LogCapture log = new LogCapture())
            {
                KernelRun.Run(yaml, seer,
                              patience => seer.WaitUntilDone(patience) && WorkingDrone.WaitUntilTried(patience)
                                          && WorkingDrone.WaitUntilResumed(patience),
                              () => WorkingDrone.Describe() + "; " + seer.Describe(), ExportAirfield);

                Assert.That(WorkingDrone.Refusals, Is.EquivalentTo(new[]
                {
                    "source: not refused",
                    "subscription: not refused",
                    "build: not refused",
                    "call: not refused",
                    "event: not refused",
                }), WorkingDrone.Describe());
                Assert.That(log.Lines, Has.None.Contains("an await"), log.Describe());
            }
            Assert.That(WorkingDrone.ResumedOn, Is.EqualTo(WorkingDrone.UpdatedOn),
                        "what followed the await ran on the pipeline's thread");
        }

        // At its removal a pipeline's object sees in Unregistered what it holds, as a C++ object does; what it never
        // disposed, a subscription, a source and a registration, is released after, and the process's counts come back.
        // In Registered its kernel-wide reads answer and the cycle's refuse, naming Update.
        [Test]
        [Timeout(120000)]
        public void ABuiltObjectSeesWhatItHoldsAtItsRemovalAndWhatItForgotIsReleased()
        {
            Counts counts = default(Counts);
            DroneSeer seer = new DroneSeer("seer", "sim.holding", 1, false);
            string yaml = ExportYaml.Pipeline(
                ExportYaml.DroneEntry("sim.holding", "airfield.KeepingDrone", "holding", "model-h", false));
            KernelRun.Run(yaml, seer,
                          patience => seer.WaitUntilDone(patience) && KeepingDrone.WaitUntilHolding(patience),
                          () => KeepingDrone.Describe() + "; " + seer.Describe(), ExportAirfield,
                          kernel => counts = kernel.ReadCounts());

            Assert.That(KeepingDrone.InRegistered, Is.EqualTo("app sen_cs_exports, time State"),
                        KeepingDrone.Describe());
            Assert.That(KeepingDrone.InUnregistered, Is.EqualTo("subscription live, registration held"),
                        KeepingDrone.Describe());
            Assert.That(counts.Subscriptions, Is.EqualTo(0UL), "the subscription it never disposed was released");
            Assert.That(counts.Registrations, Is.EqualTo(0UL), "the registration it never disposed was released");
            Assert.That(counts.HeldUsers, Is.EqualTo(0UL), "nothing of its C# side is left");
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL), "the built object's handle, freed with its host");
        }

        // A child's Registered that throws inside the Add its built parent makes: the Add throws Internal with the
        // hook's text and both children are off their bus. The sibling, whose Registered ran, runs Unregistered, and
        // the thrower's Dispose of it inside the hook releases it once the Add has failed.
        [Test]
        [Timeout(120000)]
        public void AChildsRegisteredThatThrowsInsideAddFailsItAndReleasesWhatTheHookLetGo()
        {
            string yaml = ExportYaml.Pipeline(
                ExportYaml.DroneEntry("sim.childadd", "airfield.AddingParentDrone", "adder", "model-a", false));
            KernelRun.Run(yaml, new Idle("idle", 0), AddingParentDrone.WaitUntilDone, AddingParentDrone.Describe,
                          ExportAirfield);

            Assert.That(AddingParentDrone.Thrown,
                        Does.StartWith("Internal: publishing on sim.childadd: ")
                            .And.Contain("add-thrower: InvalidOperationException: the child's registered threw"),
                        AddingParentDrone.Describe());
            Assert.That(AddingParentDrone.After,
                        Is.EqualTo("thrower off its bus, held; sibling off its bus, released, unregistered 1"),
                        AddingParentDrone.Describe());
        }

        // A child's Unregistered that throws inside the Remove of a batch of two its built parent makes: the Remove
        // throws Internal with the hook's text, both children are off their bus, and the sibling's Unregistered ran.
        [Test]
        [Timeout(120000)]
        public void AChildsUnregisteredThatThrowsInsideRemoveFailsItOnceTheWholeBatchIsRemoved()
        {
            string yaml = ExportYaml.Pipeline(
                ExportYaml.DroneEntry("sim.childremove", "airfield.RemovingParentDrone", "remover", "model-r", false));
            KernelRun.Run(yaml, new Idle("idle", 0), RemovingParentDrone.WaitUntilDone, RemovingParentDrone.Describe,
                          ExportAirfield);

            Assert.That(RemovingParentDrone.Thrown,
                        Does.StartWith("Internal: removing from sim.childremove: ")
                            .And.Contain("remove-thrower: InvalidOperationException: the child's unregistered threw"),
                        RemovingParentDrone.Describe());
            Assert.That(RemovingParentDrone.After,
                        Is.EqualTo("thrower off its bus, held, unregistered 1; "
                                   + "sibling off its bus, held, unregistered 1"),
                        RemovingParentDrone.Describe());
        }

        // Every test exports again, as a program that makes a second kernel does: the latest factory is the one used.
        private static void ExportAirfield(KernelConfig config)
        {
            config.Link<Airfield.Fom.Package>();
            config.Link<Airfield.Package>()
                  .Drone.Export<WorkingDrone>((name, statics) => new WorkingDrone(name, statics))
                  .Drone.Export<KeepingDrone>((name, statics) => new KeepingDrone(name, statics))
                  .Drone.Export<AddingParentDrone>((name, statics) => new AddingParentDrone(name, statics))
                  .Drone.Export<RemovingParentDrone>((name, statics) => new RemovingParentDrone(name, statics));
        }
    }

    // Done once the pipeline's drones show on its bus; for the working drone, it then tells that drone so every cycle.
    internal sealed class DroneSeer : TestComponent
    {
        private readonly string bus_;
        private readonly int expected_;
        private readonly bool tellTheWorkingDrone_;
        private Drone.Subscription drones_;
        private volatile int seen_;

        internal DroneSeer(string name, string bus, int expected, bool tellTheWorkingDrone)
            : base(name, 4U)
        {
            bus_ = bus;
            expected_ = expected;
            tellTheWorkingDrone_ = tellTheWorkingDrone;
        }

        internal override string Describe()
        {
            return "saw " + seen_ + " of " + expected_ + " drones on " + bus_
                   + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM " + bus_);
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                seen_ = drones_.Count;
                if (seen_ < expected_)
                {
                    return;
                }
                if (tellTheWorkingDrone_)
                {
                    WorkingDrone.DroneSeen();
                }
                Done();
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }
    }

    // In its first update once a drone shows on its bus, tries what only a component does, and awaits.
    internal sealed class WorkingDrone : PlainDrone
    {
        private static readonly object lock_ = new object();
        private static readonly List<string> refusals_ = new List<string>();
        private static readonly ManualResetEventSlim tried_ = new ManualResetEventSlim(false);
        private static readonly ManualResetEventSlim resumed_ = new ManualResetEventSlim(false);
        private static int resumedOn_;
        private static int updatedOn_;
        private static volatile string failure_;
        private static bool droneSeen_;
        private readonly Drone.Statics statics_;
        private bool triedOnce_;
        private Drone.Subscription own_;

        internal WorkingDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
            statics_ = statics;
        }

        internal static string[] Refusals
        {
            get
            {
                lock (lock_)
                {
                    return refusals_.ToArray();
                }
            }
        }

        internal static int ResumedOn
        {
            get { return Volatile.Read(ref resumedOn_); }
        }

        internal static int UpdatedOn
        {
            get { return Volatile.Read(ref updatedOn_); }
        }

        // The seer has seen a drone on the bus, so the working drone's own subscription will too.
        internal static void DroneSeen()
        {
            lock (lock_)
            {
                droneSeen_ = true;
            }
        }

        internal static bool WaitUntilResumed(TimeSpan patience)
        {
            return resumed_.Wait(patience);
        }

        internal static bool WaitUntilTried(TimeSpan patience)
        {
            return tried_.Wait(patience);
        }

        internal static void Reset()
        {
            lock (lock_)
            {
                refusals_.Clear();
                droneSeen_ = false;
            }
            tried_.Reset();
            resumed_.Reset();
            Volatile.Write(ref resumedOn_, 0);
            Volatile.Write(ref updatedOn_, 0);
            failure_ = null;
        }

        internal static string Describe()
        {
            return "refusals " + string.Join(" | ", Refusals) + (failure_ == null ? string.Empty : "; " + failure_);
        }

        // The first Update takes a source and a subscription and builds an object of its own; a later one, once its
        // subscription has a drone, calls it and registers for its events, then awaits.
        protected override void Update(RunContext context)
        {
            lock (lock_)
            {
                if (triedOnce_ || !droneSeen_)
                {
                    return;
                }
            }
            try
            {
                if (own_ == null)
                {
                    Volatile.Write(ref updatedOn_, Environment.CurrentManagedThreadId);
                    Try("source", () => context.Source("sim.elsewhere"));
                    Try("subscription",
                        () => own_ = Airfield.Drone.Subscribe(context, "SELECT airfield.Drone FROM sim.refusals"));
                    Try("build", () => new PlainDrone("inner", statics_));
                    return;
                }
                bool found = false;
                Drone seen = default(Drone);
                foreach (Drone drone in own_.Objects)
                {
                    seen = drone;
                    found = true;
                    break;
                }
                if (!found)
                {
                    return;
                }
                triedOnce_ = true;
                Try("call", () => seen.DescribeAsync("x", false, Deadline.Of(Duration.FromSeconds(1.0))));
                Try("event", () => seen.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) => { }));
                AwaitSomething();
            }
            catch (Exception e)
            {
                failure_ = "the update threw: " + e;
            }
            if (triedOnce_ || failure_ != null)
            {
                tried_.Set();
            }
        }

        private static async void AwaitSomething()
        {
            await Task.Delay(10);
            Volatile.Write(ref resumedOn_, Environment.CurrentManagedThreadId);
            resumed_.Set();
        }

        private static void Try(string what, Func<object> act)
        {
            try
            {
                act();
                Add(what + ": not refused");
            }
            catch (SenException e)
            {
                Add(what + ": " + e.Message);
            }
        }

        private static void Add(string line)
        {
            lock (lock_)
            {
                refusals_.Add(line);
            }
        }
    }

    // Takes a subscription and a source in its first Update and disposes neither; reads its context in Registered and
    // its subscription in Unregistered.
    internal sealed class KeepingDrone : PlainDrone
    {
        private static readonly ManualResetEventSlim holding_ = new ManualResetEventSlim(false);
        private static volatile string inRegistered_;
        private static volatile string inUnregistered_;
        private static volatile string failure_;
        private Drone.Subscription subscription_;
        private Source source_;
        private IDisposable registration_;

        internal KeepingDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
        }

        internal static string InRegistered
        {
            get { return inRegistered_; }
        }

        internal static string InUnregistered
        {
            get { return inUnregistered_; }
        }

        internal static void Reset()
        {
            holding_.Reset();
            inRegistered_ = null;
            inUnregistered_ = null;
            failure_ = null;
        }

        internal static bool WaitUntilHolding(TimeSpan patience)
        {
            return holding_.Wait(patience);
        }

        internal static string Describe()
        {
            return "registered " + inRegistered_ + "; unregistered " + inUnregistered_
                   + (failure_ == null ? string.Empty : "; " + failure_);
        }

        protected override void Registered(RunContext context)
        {
            string time;
            try
            {
                time = "time " + context.Time;
            }
            catch (SenException e)
            {
                time = "time " + e.Kind;
            }
            inRegistered_ = "app " + context.ApplicationName + ", " + time;
        }

        // A subscription and a source, then a registration on the first drone the subscription shows; none disposed.
        protected override void Update(RunContext context)
        {
            if (registration_ != null || failure_ != null)
            {
                return;
            }
            try
            {
                if (subscription_ == null)
                {
                    subscription_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM sim.holding");
                    source_ = context.Source("sim.holding2");
                    return;
                }
                foreach (Drone drone in subscription_.Objects)
                {
                    registration_ = drone.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) => { });
                    break;
                }
                if (registration_ == null)
                {
                    return;
                }
            }
            catch (Exception e)
            {
                failure_ = "the update threw: " + e;
            }
            holding_.Set();
        }

        protected override void Unregistered(RunContext context)
        {
            try
            {
                inUnregistered_ = subscription_ != null && subscription_.Count >= 0 && source_ != null
                                      ? "subscription live"
                                            + (registration_ != null ? ", registration held" : string.Empty)
                                      : "nothing held";
            }
            catch (Exception e)
            {
                inUnregistered_ = "the subscription answered " + e.GetType().Name + ": " + e.Message;
            }
        }
    }

    // In Registered, adds two children of its own in one batch; the second's Registered disposes the first and throws.
    // Records what the Add threw and what each child is then, on the pipeline's thread.
    internal sealed class AddingParentDrone : PlainDrone
    {
        private static readonly ManualResetEventSlim done_ = new ManualResetEventSlim(false);
        private static volatile string thrown_;
        private static volatile string after_;
        private readonly Drone.Statics statics_;

        internal AddingParentDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
            statics_ = statics;
        }

        internal static string Thrown
        {
            get { return thrown_; }
        }

        internal static string After
        {
            get { return after_; }
        }

        internal static void Reset()
        {
            done_.Reset();
            thrown_ = null;
            after_ = null;
        }

        internal static bool WaitUntilDone(TimeSpan patience)
        {
            return done_.Wait(patience);
        }

        internal static string Describe()
        {
            return "thrown " + thrown_ + "; after " + after_;
        }

        protected override void Registered(RunContext context)
        {
            FailingChildDrone sibling = new FailingChildDrone("add-sibling", statics_);
            FailingChildDrone thrower = new FailingChildDrone("add-thrower", statics_);
            thrower.LetGoInRegistered = sibling;
            thrower.ThrowsInRegistered = true;
            thrown_ = Outcomes.Of(() => context.Source("sim.childadd").Add(new[] { sibling, thrower }), "nothing");
            after_ = "thrower " + thrower.Standing() + "; sibling " + sibling.Standing() + ", unregistered "
                     + sibling.UnregisteredRuns;
            done_.Set();
        }
    }

    // In Registered, adds two children of its own; in its first Update, removes both in one batch, and the first's
    // Unregistered throws. Records what the Remove threw and what each child is then, on the pipeline's thread.
    internal sealed class RemovingParentDrone : PlainDrone
    {
        private static readonly ManualResetEventSlim done_ = new ManualResetEventSlim(false);
        private static volatile string thrown_;
        private static volatile string after_;
        private readonly Drone.Statics statics_;
        private Source source_;
        private FailingChildDrone thrower_;
        private FailingChildDrone sibling_;
        private bool removed_;

        internal RemovingParentDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
            statics_ = statics;
        }

        internal static string Thrown
        {
            get { return thrown_; }
        }

        internal static string After
        {
            get { return after_; }
        }

        internal static void Reset()
        {
            done_.Reset();
            thrown_ = null;
            after_ = null;
        }

        internal static bool WaitUntilDone(TimeSpan patience)
        {
            return done_.Wait(patience);
        }

        internal static string Describe()
        {
            return "thrown " + thrown_ + "; after " + after_;
        }

        protected override void Registered(RunContext context)
        {
            source_ = context.Source("sim.childremove");
            thrower_ = new FailingChildDrone("remove-thrower", statics_);
            thrower_.ThrowsInUnregistered = true;
            sibling_ = new FailingChildDrone("remove-sibling", statics_);
            source_.Add(new[] { thrower_, sibling_ });
        }

        protected override void Update(RunContext context)
        {
            if (removed_)
            {
                return;
            }
            removed_ = true;
            thrown_ = Outcomes.Of(() => source_.Remove(new[] { thrower_, sibling_ }), "nothing");
            after_ = "thrower " + thrower_.Standing() + ", unregistered " + thrower_.UnregisteredRuns + "; sibling "
                     + sibling_.Standing() + ", unregistered " + sibling_.UnregisteredRuns;
            done_.Set();
        }
    }

    // A child a built object adds: its Registered may dispose another object and then throw, its Unregistered may
    // throw. Its fields are read and written on the pipeline's thread only.
    internal sealed class FailingChildDrone : PlainDrone
    {
        internal FailingChildDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
        }

        internal NativeObject LetGoInRegistered { get; set; }

        internal bool ThrowsInRegistered { get; set; }

        internal bool ThrowsInUnregistered { get; set; }

        internal int UnregisteredRuns { get; private set; }

        // Whether the runtime has it on its bus, and whether its handle is still held or was released.
        internal string Standing()
        {
            return (OnBus ? "on its bus" : "off its bus") + (NativeHandle == IntPtr.Zero ? ", released" : ", held");
        }

        protected override void Registered(RunContext context)
        {
            LetGoInRegistered?.Dispose();
            if (ThrowsInRegistered)
            {
                throw new InvalidOperationException("the child's registered threw");
            }
        }

        protected override void Unregistered(RunContext context)
        {
            UnregisteredRuns++;
            if (ThrowsInUnregistered)
            {
                throw new InvalidOperationException("the child's unregistered threw");
            }
        }
    }
}
