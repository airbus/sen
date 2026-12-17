// === ExportRemovalTests.cs ===========================================================================================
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
using Hosting;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // An object a pipeline built that has work pending when it is removed: a call in flight, a wait for a cycle or a
    // delay, and work posted to its thread after it left.
    [TestFixture]
    public sealed class ExportRemovalTests
    {
        [SetUp]
        public void ForgetWhatTheShipsRecorded()
        {
            AskingShip.Reset();
            StoppingShip.Reset();
            UncaughtShip.Reset();
            ProbeShip.Reset();
        }

        // Two objects in one entry, each calling a component's ship that never answers. At each one's removal its call
        // ends as CallerStopped, and the code after its await runs once more after the release: it reaches its catch,
        // an entry there answers Detached, and its throw is logged with the object's name while the stop goes on. Work
        // handed to either after that is refused and logged; the counts come back.
        [Test]
        [Timeout(120000)]
        public void AnAwaitOnACallTheRemovalEndsReachesItsCatchAfterTheRelease()
        {
            Counts counts = default(Counts);
            string yaml = ExportYaml.Pipeline(
                ExportYaml.ShipEntry("sim.asking", "hosting.AskingShip", "asker1", "elm")
                + ExportYaml.ShipEntry("sim.asking", "hosting.AskingShip", "asker2", "ash"));
            ShipKeeper keeper = new ShipKeeper("keeper", "sim.asking");
            using (LogCapture log = new LogCapture())
            {
                KernelRun.Run(yaml, keeper, AskingShip.WaitUntilAllAsked, AskingShip.Describe, ExportHosting,
                              kernel => counts = kernel.ReadCounts());
                AskingShip.PostLate();

                Assert.That(AskingShip.Caught, Is.EquivalentTo(new[]
                {
                    "asker1 CallerStopped, source Detached",
                    "asker2 CallerStopped, source Detached",
                }), AskingShip.Describe());
                Assert.That(log.Lines, Has.Some.Contains("asker1 threw after its release"), log.Describe());
                Assert.That(log.Lines, Has.Some.Contains("asker2 threw after its release"), log.Describe());
                Assert.That(log.Lines, Has.Some.Contains("has left its pipeline"), log.Describe());
            }
            Assert.That(counts.PendingCalls, Is.EqualTo(0UL));
            Assert.That(counts.HeldUsers, Is.EqualTo(0UL));
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL), "the built object's handle, freed with its host");
        }

        // An object a pipeline built that waits for the next cycle and for a long delay when its removal starts: both
        // waits are canceled, its catch sees Stopping canceled, and its finally runs, all before its Unregistered. Of
        // two posts to its thread after the removal neither runs, and the refusal is logged once.
        [Test]
        [Timeout(120000)]
        public void ABuiltObjectWaitingAtItsRemovalRunsItsCatchAndFinallyBeforeUnregistered()
        {
            string yaml = ExportYaml.Pipeline(ExportYaml.ShipEntry("sim.stopping", "hosting.StoppingShip", "stopper",
                                                                   "larch"));
            using (LogCapture log = new LogCapture((logger, level) => logger == "stopper" && level == LogLevel.Error))
            {
                KernelRun.Run(yaml, new Idle("idle", 0), StoppingShip.Notes.WaitUntilDone, StoppingShip.Notes.Describe,
                              ExportHosting);
                StoppingShip.PostTwiceAfterTheRemoval();

                Assert.That(StoppingShip.Notes.Seen, Is.EqualTo(new[]
                {
                    "next canceled, Stopping True", "delay canceled", "finally", "unregistered",
                }), StoppingShip.Notes.Describe());
                Assert.That(Array.FindAll(log.Lines, line => line.Contains("has no thread to resume on")).Length,
                            Is.EqualTo(1), log.Describe());
            }
        }

        // An Update whose await on a call is in flight at the stop, and catches nothing: the call ends as CallerStopped
        // at the removal, the throw after the release is logged with the object's name, and the stop goes on.
        [Test]
        [Timeout(120000)]
        public void AnUncaughtAwaitOnACallInFlightAtTheStopIsLoggedAndEndsNoProcess()
        {
            Counts counts = default(Counts);
            string yaml = ExportYaml.Pipeline(ExportYaml.ShipEntry("sim.uncaught", "hosting.UncaughtShip", "uncaught",
                                                                   "box"));
            ShipKeeper keeper = new ShipKeeper("keeper", "sim.uncaught");
            using (LogCapture log = new LogCapture())
            {
                KernelRun.Run(yaml, keeper, UncaughtShip.WaitUntilAsked, UncaughtShip.Describe, ExportHosting,
                              kernel => counts = kernel.ReadCounts());

                // The runtime wraps the continuation's failure, naming why it failed: its object has left.
                Assert.That(log.Lines,
                            Has.Some.Matches<string>(
                                line => line.Contains("work queued for uncaught threw after its release: ")
                                        && line.Contains("the calling object left its pipeline")),
                            log.Describe());
            }
            Assert.That(counts.PendingCalls, Is.EqualTo(0UL));
            Assert.That(counts.HeldUsers, Is.EqualTo(0UL));
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL), "the built object's handle, freed with its host");
        }

        // One class hosted both ways, each copy with a call pending when its Unregistered runs. Built from YAML and
        // removed at the stop, it sees the call still pending; so does the component's copy removed during the run. The
        // component's copy left until its stop sees it ended, since a component's calls end first at its stop.
        [Test]
        [Timeout(120000)]
        public void OneClassBuiltFromYamlOrHostedByAComponentSeesTheSameAtItsRemoval()
        {
            ProbeHost host = new ProbeHost("probe-host");
            string yaml = ExportYaml.Pipeline(
                ExportYaml.ShipEntry("sim.probe", "hosting.ProbeShip", "yaml-probe", "ash"));
            KernelRun.Run(yaml, host, host.WaitUntilDone, host.Describe, config =>
            {
                ExportHosting(config);
                config.Add(new ShipKeeper("keeper", "sim.probe"));
            });

            Assert.That(ProbeShip.AtUnregistered("yaml-probe"), Is.EqualTo("call pending"), ProbeShip.Describe());
            Assert.That(ProbeShip.AtUnregistered("run-probe"), Is.EqualTo("call pending"), ProbeShip.Describe());
            Assert.That(ProbeShip.AtUnregistered("stop-probe"), Does.StartWith("call ended"), ProbeShip.Describe());
        }

        // Every test exports again, as a program that makes a second kernel does: the latest factory is the one used.
        private static void ExportHosting(KernelConfig config)
        {
            Hosting.Package package = config.Link<Hosting.Package>();
            package.Ship.Export<AskingShip>((name, statics) => new AskingShip(name, statics.Hull));
            package.Ship.Export<StoppingShip>((name, statics) => new StoppingShip(name, statics.Hull));
            package.Ship.Export<UncaughtShip>((name, statics) => new UncaughtShip(name, statics.Hull));
            package.Ship.Export<ProbeShip>((name, statics) => new ProbeShip(name, statics.Hull));
        }
    }

    // An object a pipeline built that calls the never-answering ship and awaits the answer, catching its failure.
    internal sealed class AskingShip : PlainShip
    {
        // The test's entry builds two.
        private const int Askers = 2;

        private static readonly object lock_ = new object();
        private static readonly List<string> caught_ = new List<string>();
        private static readonly List<SynchronizationContext> contexts_ = new List<SynchronizationContext>();
        private static readonly ManualResetEventSlim allAsked_ = new ManualResetEventSlim(false);
        private static int asked_;
        private Ship.Subscription ships_;
        private bool askedOnce_;

        internal AskingShip(string name, string hull)
            : base(name, hull)
        {
        }

        internal static string[] Caught
        {
            get
            {
                lock (lock_)
                {
                    return caught_.ToArray();
                }
            }
        }

        internal static void Reset()
        {
            lock (lock_)
            {
                caught_.Clear();
                contexts_.Clear();
            }
            Volatile.Write(ref asked_, 0);
            allAsked_.Reset();
        }

        internal static bool WaitUntilAllAsked(TimeSpan patience)
        {
            return allAsked_.Wait(patience);
        }

        internal static string Describe()
        {
            return "asked " + Volatile.Read(ref asked_) + " of " + Askers + ", caught " + string.Join(" | ", Caught);
        }

        // Work handed to each object once the kernel has ended, through the context its hooks ran under.
        internal static void PostLate()
        {
            SynchronizationContext[] contexts;
            lock (lock_)
            {
                contexts = contexts_.ToArray();
            }
            foreach (SynchronizationContext context in contexts)
            {
                context.Post(_ => { }, null);
            }
        }

        protected override void Registered(RunContext context)
        {
            lock (lock_)
            {
                contexts_.Add(SynchronizationContext.Current);
            }
        }

        protected override void Update(RunContext context)
        {
            if (askedOnce_)
            {
                return;
            }
            if (ships_ == null)
            {
                ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM sim.asking");
                return;
            }
            Ship never;
            if (!Ships.TryFind(ships_, ShipKeeper.Never, out never))
            {
                return;
            }
            askedOnce_ = true;
            Ask(never, context);
            if (Interlocked.Increment(ref asked_) >= Askers)
            {
                allAsked_.Set();
            }
        }

        private async void Ask(Ship never, RunContext context)
        {
            try
            {
                await never.PlotAsync("nowhere", Deadline.Of(Duration.FromSeconds(60.0)));
            }
            catch (CallFailedException failed)
            {
                string source;
                try
                {
                    context.Source("sim.after");
                    source = "source taken";
                }
                catch (SenException refused)
                {
                    source = "source " + refused.Kind;
                }
                lock (lock_)
                {
                    caught_.Add(Name + " " + failed.Reason + ", " + source);
                }
                throw new InvalidOperationException(Name + " threw after its release");
            }
        }
    }

    // Waits for the next cycle and for a long delay when its removal starts. What its catch and finally write down,
    // with Stopping as they see it, comes before Unregistered's note; the context its hooks ran under is kept, so the
    // test can post to it once the object has gone.
    internal sealed class StoppingShip : PlainShip
    {
        private static SynchronizationContext hooks_;

        internal StoppingShip(string name, string hull)
            : base(name, hull)
        {
        }

        internal static Notes Notes { get; } = new Notes();

        internal static void Reset()
        {
            Notes.Reset();
            Volatile.Write(ref hooks_, null);
        }

        // Two posts to the object's thread after its removal, neither of which may run.
        internal static void PostTwiceAfterTheRemoval()
        {
            SynchronizationContext hooks = Volatile.Read(ref hooks_);
            hooks.Post(_ => Notes.Note("a post ran after the removal"), null);
            hooks.Post(_ => Notes.Note("a post ran after the removal"), null);
        }

        protected override void Registered(RunContext context)
        {
            Volatile.Write(ref hooks_, SynchronizationContext.Current);
            _ = WaitAtTheRemoval(context);
        }

        protected override void Unregistered(RunContext context)
        {
            Notes.Note("unregistered");
        }

        private static async Task WaitAtTheRemoval(RunContext context)
        {
            await context.NextCycle();
            Task<Cycle> delay = context.Delay(Duration.FromSeconds(3600.0));
            Notes.Done();
            try
            {
                while (true)
                {
                    await context.NextCycle();
                }
            }
            catch (OperationCanceledException)
            {
                Notes.Note("next canceled, Stopping " + context.Stopping.IsCancellationRequested);
            }
            try
            {
                await delay;
            }
            catch (OperationCanceledException)
            {
                Notes.Note("delay canceled");
            }
            finally
            {
                Notes.Note("finally");
            }
        }
    }

    // An object a pipeline built that calls the never-answering ship from its Update and catches nothing.
    internal sealed class UncaughtShip : PlainShip
    {
        private static readonly ManualResetEventSlim asked_ = new ManualResetEventSlim(false);
        private Ship.Subscription ships_;
        private bool askedOnce_;

        internal UncaughtShip(string name, string hull)
            : base(name, hull)
        {
        }

        internal static void Reset()
        {
            asked_.Reset();
        }

        internal static bool WaitUntilAsked(TimeSpan patience)
        {
            return asked_.Wait(patience);
        }

        internal static string Describe()
        {
            return asked_.IsSet ? "asked" : "not asked";
        }

        protected override void Update(RunContext context)
        {
            if (askedOnce_)
            {
                return;
            }
            if (ships_ == null)
            {
                ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM sim.uncaught");
                return;
            }
            Ship never;
            if (!Ships.TryFind(ships_, ShipKeeper.Never, out never))
            {
                return;
            }
            askedOnce_ = true;
            Ask(never);
            asked_.Set();
        }

        private async void Ask(Ship never)
        {
            await never.PlotAsync("nowhere", Deadline.Of(Duration.FromSeconds(60.0)));
        }
    }

    // Calls the never-answering ship once from its Update and keeps the call; its Unregistered records whether the
    // call is still pending.
    internal sealed class ProbeShip : PlainShip
    {
        private static readonly object lock_ = new object();
        private static readonly Dictionary<string, string> atUnregistered_ = new Dictionary<string, string>();
        private static readonly HashSet<string> asked_ = new HashSet<string>();
        private Ship.Subscription ships_;
        private Task<string> call_;

        internal ProbeShip(string name, string hull)
            : base(name, hull)
        {
        }

        internal static void Reset()
        {
            lock (lock_)
            {
                atUnregistered_.Clear();
                asked_.Clear();
            }
        }

        internal static bool HasAsked(string name)
        {
            lock (lock_)
            {
                return asked_.Contains(name);
            }
        }

        internal static string AtUnregistered(string name)
        {
            lock (lock_)
            {
                string seen;
                return atUnregistered_.TryGetValue(name, out seen) ? seen : null;
            }
        }

        internal static string Describe()
        {
            lock (lock_)
            {
                List<string> parts = new List<string>();
                foreach (KeyValuePair<string, string> entry in atUnregistered_)
                {
                    parts.Add(entry.Key + ": " + entry.Value);
                }
                return "asked " + string.Join(", ", asked_) + "; at Unregistered " + string.Join(", ", parts);
            }
        }

        protected override void Update(RunContext context)
        {
            if (call_ != null)
            {
                return;
            }
            if (ships_ == null)
            {
                ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM sim.probe");
                return;
            }
            Ship never;
            if (!Ships.TryFind(ships_, ShipKeeper.Never, out never))
            {
                return;
            }
            call_ = never.PlotAsync("nowhere", Deadline.Of(Duration.FromSeconds(60.0)));
            lock (lock_)
            {
                asked_.Add(Name);
            }
        }

        protected override void Unregistered(RunContext context)
        {
            string seen = call_ == null ? "no call"
                          : !call_.IsCompleted ? "call pending"
                          : "call ended: " + (call_.Exception?.InnerException?.Message ?? call_.Status.ToString());
            lock (lock_)
            {
                atUnregistered_[Name] = seen;
            }
        }
    }

    // Hosts two probes: removes the first once it has asked, and keeps the second until the stop. Done once the first
    // has run its Unregistered and the other two have asked.
    internal sealed class ProbeHost : TestComponent
    {
        private Source source_;
        private ProbeShip runProbe_;
        private bool removed_;

        internal ProbeHost(string name)
            : base(name, new ComponentOptions())
        {
        }

        internal override string Describe()
        {
            return ProbeShip.Describe();
        }

        protected override void OnRunStarting(RunContext context)
        {
            source_ = context.Source("sim.probe");
            runProbe_ = new ProbeShip("run-probe", "elm");
            source_.Add(runProbe_);
            source_.Add(new ProbeShip("stop-probe", "oak"));
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (!removed_ && ProbeShip.HasAsked("run-probe"))
            {
                source_.Remove(runProbe_);
                removed_ = true;
                return;
            }
            if (removed_ && ProbeShip.AtUnregistered("run-probe") != null && ProbeShip.HasAsked("stop-probe")
                && ProbeShip.HasAsked("yaml-probe"))
            {
                Done();
            }
        }
    }
}
