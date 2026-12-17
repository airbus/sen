// === ExportAwaitTests.cs =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Hosting;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // Await, NextCycle and Delay in an object a pipeline built: on which thread and in which cycle the code after them
    // runs, and what it reads there.
    [TestFixture]
    public sealed class ExportAwaitTests
    {
        [SetUp]
        public void ForgetWhatTheShipsRecorded()
        {
            ExportedShip.Reset();
            RelayShip.Reset();
            CycleShip.Notes.Reset();
            WaitingShip.Notes.Reset();
        }

        // A class whose parent is in its package, exported by name; a deferred body that awaits answers once its task
        // ends, on the pipeline's thread.
        [Test]
        [Timeout(120000)]
        public void AChildClassIsExportedAndAnAnswerAfterTheBodyComesOnThePipelinesThread()
        {
            ShipCaller caller = new ShipCaller("caller", "sim.ships");
            Counts counts = default(Counts);
            string yaml = ExportYaml.Pipeline(
                ExportYaml.ShipEntry("sim.ships", "hosting.ExportedShip", "ship1", "oak"));
            KernelRun.Run(yaml, caller, caller.WaitUntilDone, caller.Describe, ExportHosting,
                          kernel => counts = kernel.ReadCounts());

            Assert.That(caller.Failure, Is.Null, caller.Describe());
            Assert.That(caller.Answers,
                        Is.EquivalentTo(new[] { "now: answered oak: now", "later: answered oak: later" }),
                        caller.Describe());
            Assert.That(ExportedShip.LaterOn, Is.EqualTo(ExportedShip.RegisteredOn),
                        "the body resumed on the pipeline's thread");
            Assert.That(counts.HeldUsers, Is.EqualTo(0UL), "every posted resumption freed");
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL), "the built object's handle, freed with its host");
        }

        // A method body another object calls: the relay's plot awaits a call of its own to a component's ship and
        // answers with that answer; the body resumes on the pipeline's thread.
        [Test]
        [Timeout(120000)]
        public void AMethodBodyThatAwaitsACallOfItsOwnAnswersWithIt()
        {
            RelayCaller caller = new RelayCaller("caller");
            Counts counts = default(Counts);
            string yaml = ExportYaml.Pipeline(ExportYaml.ShipEntry("sim.relay", "hosting.RelayShip", "relay", "fir"));
            KernelRun.Run(yaml, caller, caller.WaitUntilDone, caller.Describe, ExportHosting,
                          kernel => counts = kernel.ReadCounts());

            Assert.That(caller.Failure, Is.Null, caller.Describe());
            Assert.That(caller.Answer, Is.EqualTo("relayed pine: now"), caller.Describe());
            Assert.That(RelayShip.ResumedOn, Is.EqualTo(RelayShip.RegisteredOn),
                        "the body resumed on the pipeline's thread");
            Assert.That(counts.PendingCalls, Is.EqualTo(0UL));
            Assert.That(counts.HeldUsers, Is.EqualTo(0UL));
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL), "the built object's handle, freed with its host");
        }

        // The code after an await runs in the next cycle's drain, after that cycle's reads advanced: it reads the time
        // and the rows the Update of the same cycle reads after it, in each of several cycles.
        [Test]
        [Timeout(120000)]
        public void TheCodeAfterAnAwaitReadsTheCycleItResumesIn()
        {
            TickerHost ticker = new TickerHost("ticker-host");
            string yaml = ExportYaml.Pipeline(ExportYaml.ShipEntry("sim.cycle", "hosting.CycleShip", "cycler", "yew"));
            KernelRun.Run(yaml, ticker, CycleShip.Notes.WaitUntilDone, CycleShip.Notes.Describe, ExportHosting);

            string[] seen = CycleShip.Notes.Seen;
            string all = CycleShip.Notes.Describe();
            int resumed = 0;
            for (int i = 0; i < seen.Length; i++)
            {
                if (!seen[i].StartsWith("resumed ", StringComparison.Ordinal))
                {
                    continue;
                }
                resumed++;
                Assert.That(i + 1, Is.LessThan(seen.Length), "a resumption with no Update after it: " + all);
                Assert.That(seen[i + 1], Does.StartWith("update "), all);
                Assert.That(seen[i].Substring("resumed ".Length), Is.EqualTo(seen[i + 1].Substring("update ".Length)),
                            "the code after the await read another cycle than the Update after it: " + all);
            }
            Assert.That(resumed, Is.EqualTo(CycleShip.Probes), all);
        }

        // NextCycle and Delay on an object a pipeline built: a NextCycle made in Registered ends at the first Update;
        // the code after NextCycle runs before the Update of the cycle it ends in and reads what that Update reads;
        // Delay ends at the first cycle its duration has passed, never in the cycle it was called in, and a zero one at
        // the next cycle.
        [Test]
        [Timeout(120000)]
        public void NextCycleAndDelayOfABuiltObjectEndBeforeTheUpdateOfTheCycleTheyName()
        {
            TickerHost ticker = new TickerHost("ticker-host");
            string yaml = ExportYaml.Pipeline(
                ExportYaml.ShipEntry("sim.cycle", "hosting.WaitingShip", "waiter", "pine"));
            KernelRun.Run(yaml, ticker, WaitingShip.Notes.WaitUntilDone, WaitingShip.Notes.Describe, ExportHosting);

            string[] seen = WaitingShip.Notes.Seen;
            string all = WaitingShip.Notes.Describe();
            Assert.That(seen, Has.None.StartsWith("failed: "), all);
            Assert.That(seen.Length, Is.GreaterThan(1), all);
            Assert.That(seen[0], Does.StartWith("first "), "the wait made in Registered ended first: " + all);
            Assert.That(seen[1], Does.StartWith("update "), all);
            Assert.That(TimeOf(seen[1]), Is.EqualTo(TimeOf(seen[0])), "it ended at the first Update: " + all);
            int nexts = 0;
            for (int i = 0; i < seen.Length; i++)
            {
                if (!seen[i].StartsWith("next ", StringComparison.Ordinal))
                {
                    continue;
                }
                nexts++;
                Assert.That(i + 1, Is.LessThan(seen.Length), all);
                Assert.That(seen[i + 1], Is.EqualTo("update " + seen[i].Substring("next ".Length)),
                            "the Update after the code after NextCycle, and what each read: " + all);
            }
            Assert.That(nexts, Is.EqualTo(WaitingShip.Probes), all);

            long last = long.MinValue;
            foreach (string entry in seen)
            {
                if (entry.StartsWith("update ", StringComparison.Ordinal))
                {
                    Assert.That(TimeOf(entry), Is.GreaterThan(last), "Sen's clock moves from cycle to cycle: " + all);
                    last = TimeOf(entry);
                }
            }
            int calledAt = Array.FindIndex(seen, s => s.StartsWith("called ", StringComparison.Ordinal));
            int delayedAt = Array.FindIndex(seen, s => s.StartsWith("delayed ", StringComparison.Ordinal));
            Assert.That(calledAt, Is.GreaterThan(0), all);
            Assert.That(delayedAt, Is.GreaterThan(calledAt), all);
            long call = TimeOf(seen[calledAt]);
            long due = call + WaitingShip.Wait.Nanoseconds;
            long ended = TimeOf(seen[delayedAt]);
            Assert.That(TimeOf(seen[calledAt + 1]), Is.EqualTo(call), "the call's own Update went by: " + all);
            for (int i = calledAt + 1; i < delayedAt; i++)
            {
                Assert.That(seen[i], Does.StartWith("update "), all);
                Assert.That(TimeOf(seen[i]), Is.LessThan(due), "a cycle the delay was due in went by: " + all);
            }
            Assert.That(ended, Is.GreaterThanOrEqualTo(due), "the delay ended before its duration passed: " + all);
            Assert.That(seen.Length, Is.GreaterThan(delayedAt + 4), all);
            Assert.That(seen[delayedAt + 1], Is.EqualTo("called0 " + ended), all);
            Assert.That(TimeOf(seen[delayedAt + 2]), Is.EqualTo(ended),
                        "the code after Delay runs before that cycle's Update: " + all);
            Assert.That(seen[delayedAt + 3], Does.StartWith("delayed0 "), all);
            long next = TimeOf(seen[delayedAt + 3]);
            Assert.That(next, Is.GreaterThan(ended), "a zero delay ended in the cycle it was called in: " + all);
            Assert.That(TimeOf(seen[delayedAt + 4]), Is.EqualTo(next), all);
        }

        // The time an entry names, its second word: "update <time> <draft>", "next <time> <draft>", "called <time>".
        private static long TimeOf(string entry)
        {
            string[] words = entry.Split(' ');
            return long.Parse(words[1], CultureInfo.InvariantCulture);
        }

        // Every test exports again, as a program that makes a second kernel does: the latest factory is the one used.
        // Ship extends Vessel in the same package; its exporter names the class, so the lambda needs no types.
        private static void ExportHosting(KernelConfig config)
        {
            Hosting.Package package = config.Link<Hosting.Package>();
            package.Ship.Export<ExportedShip>((name, statics) => new ExportedShip(name, statics.Hull));
            package.Ship.Export<RelayShip>((name, statics) => new RelayShip(name, statics.Hull));
            package.Ship.Export<CycleShip>((name, statics) => new CycleShip(name, statics.Hull));
            package.Ship.Export<WaitingShip>((name, statics) => new WaitingShip(name, statics.Hull));
        }
    }

    // A ship built for an entry, extending the vessel; plot answers now, or after an await.
    internal sealed class ExportedShip : PlainShip
    {
        private static int laterOn_;
        private static int registeredOn_;
        private readonly string hull_;

        internal ExportedShip(string name, string hull)
            : base(name, hull)
        {
            hull_ = hull;
        }

        internal static int LaterOn
        {
            get { return Volatile.Read(ref laterOn_); }
        }

        internal static int RegisteredOn
        {
            get { return Volatile.Read(ref registeredOn_); }
        }

        internal static void Reset()
        {
            Volatile.Write(ref laterOn_, 0);
            Volatile.Write(ref registeredOn_, 0);
        }

        protected override void Registered(RunContext context)
        {
            Volatile.Write(ref registeredOn_, Environment.CurrentManagedThreadId);
        }

        protected override Task<string> PlotImpl(string to)
        {
            return to == "now" ? Task.FromResult(hull_ + ": now") : Later();
        }

        private async Task<string> Later()
        {
            await Task.Delay(20);
            Volatile.Write(ref laterOn_, Environment.CurrentManagedThreadId);
            return hull_ + ": later";
        }
    }

    // Calls the ship's plot, answered now and after an await.
    internal sealed class ShipCaller : TestComponent
    {
        private readonly string bus_;
        private readonly Dictionary<string, Task<string>> plots_ = new Dictionary<string, Task<string>>();
        private Ship.Subscription ships_;
        private volatile int seenCount_;
        private string[] answers_;

        internal ShipCaller(string name, string bus)
            : base(name, 4U)
        {
            bus_ = bus;
        }

        internal string[] Answers
        {
            get { return Volatile.Read(ref answers_) ?? new string[0]; }
        }

        internal override string Describe()
        {
            return "caller saw " + seenCount_ + " ships, answers " + string.Join(" | ", Answers)
                   + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM " + bus_);
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                seenCount_ = ships_.Count;
                if (seenCount_ < 1)
                {
                    return;
                }
                if (plots_.Count == 0)
                {
                    foreach (Ship ship in ships_.Objects)
                    {
                        plots_["now"] = ship.PlotAsync("now", TestOptions.CallDeadline);
                        plots_["later"] = ship.PlotAsync("later", TestOptions.CallDeadline);
                    }
                    return;
                }
                if (Volatile.Read(ref answers_) == null && plots_["now"].IsCompleted && plots_["later"].IsCompleted)
                {
                    List<string> answers = new List<string>();
                    foreach (KeyValuePair<string, Task<string>> plot in plots_)
                    {
                        answers.Add(plot.Key + ": " + Outcomes.Of(plot.Value));
                    }
                    Volatile.Write(ref answers_, answers.ToArray());
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }
    }

    // An object a pipeline built whose plot, a method body another object calls, awaits a call of its own to the
    // component's ship named target and answers with that answer.
    internal sealed class RelayShip : PlainShip
    {
        private static int registeredOn_;
        private static int resumedOn_;
        private Ship.Subscription ships_;

        internal RelayShip(string name, string hull)
            : base(name, hull)
        {
        }

        internal static int RegisteredOn
        {
            get { return Volatile.Read(ref registeredOn_); }
        }

        internal static int ResumedOn
        {
            get { return Volatile.Read(ref resumedOn_); }
        }

        internal static void Reset()
        {
            Volatile.Write(ref registeredOn_, 0);
            Volatile.Write(ref resumedOn_, 0);
        }

        protected override void Registered(RunContext context)
        {
            Volatile.Write(ref registeredOn_, Environment.CurrentManagedThreadId);
            ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM sim.relay");
        }

        protected override async Task<string> PlotImpl(string to)
        {
            Ship target;
            if (!Ships.TryFind(ships_, RelayCaller.Target, out target))
            {
                return RelayCaller.NoTargetYet;
            }
            string answer = await target.PlotAsync(to, Deadline.Of(Duration.FromSeconds(10.0)));
            Volatile.Write(ref resumedOn_, Environment.CurrentManagedThreadId);
            return "relayed " + answer;
        }
    }

    // Hosts the ship the relay calls, and calls the relay's plot until the relay has seen it.
    internal sealed class RelayCaller : TestComponent
    {
        internal const string Target = "target";
        internal const string NoTargetYet = "no target yet";
        private Ship.Subscription ships_;
        private Task<string> plot_;
        private volatile string answer_;

        internal RelayCaller(string name)
            : base(name, new ComponentOptions())
        {
        }

        internal string Answer
        {
            get { return answer_; }
        }

        internal override string Describe()
        {
            return "answer " + (answer_ ?? "none") + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            context.Source("sim.relay").Add(new ExportedShip(Target, "pine"));
            ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM sim.relay");
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (plot_ == null)
                {
                    Ship relay;
                    if (Ships.TryFind(ships_, "relay", out relay))
                    {
                        plot_ = relay.PlotAsync("now", Deadline.Of(Duration.FromSeconds(30.0)));
                    }
                    return;
                }
                if (!plot_.IsCompleted)
                {
                    return;
                }
                if (plot_.Status != TaskStatus.RanToCompletion)
                {
                    Fail("the plot failed: " + plot_.Exception);
                    return;
                }
                if (plot_.Result == NoTargetYet)
                {
                    plot_ = null;
                    return;
                }
                answer_ = plot_.Result;
                Done();
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }
    }

    // Records what each Update reads, the cycle's time and the ticker's draft, and starts an await whose code after
    // resumes in the next cycle's drain and records the same; many of them, and one Update more.
    internal sealed class CycleShip : PlainShip
    {
        internal const int Probes = 20;
        private Ship.Subscription ships_;
        private int updates_;

        internal CycleShip(string name, string hull)
            : base(name, hull)
        {
        }

        internal static Notes Notes { get; } = new Notes();

        protected override void Registered(RunContext context)
        {
            ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM sim.cycle");
        }

        protected override void Update(RunContext context)
        {
            string read = Read(context);
            if (read == null || updates_ > Probes)
            {
                return;
            }
            Notes.Note("update " + read);
            updates_++;
            if (updates_ <= Probes)
            {
                Probe(context);
            }
            else
            {
                Notes.Done();
            }
        }

        private async void Probe(RunContext context)
        {
            await Task.Yield();
            Notes.Note("resumed " + Read(context));
        }

        // The cycle's time and the ticker's draft, or null before the ticker is seen.
        private string Read(RunContext context)
        {
            string draft = Ships.TickerDraft(ships_);
            return draft == null
                       ? null
                       : context.Time.NanosecondsSinceEpoch.ToString(CultureInfo.InvariantCulture) + " " + draft;
        }
    }

    // Waits in a body its Registered starts: NextCycle once from Registered, then a number of times, writing down what
    // it reads, then Delay and a zero Delay, writing down the cycle each was called in and the one it ended in. Every
    // Update writes down what it reads: the cycle's time and the ticker's draft.
    internal sealed class WaitingShip : PlainShip
    {
        internal const int Probes = 10;

        // Long against the pipeline's cycle of 10 ms, so a delay that ended early cannot be taken for one that waited.
        internal static readonly Duration Wait = Duration.FromSeconds(0.1);

        private Ship.Subscription ships_;

        internal WaitingShip(string name, string hull)
            : base(name, hull)
        {
        }

        internal static Notes Notes { get; } = new Notes();

        protected override void Registered(RunContext context)
        {
            ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM sim.cycle");
            _ = WaitForCycles(context);
        }

        protected override void Update(RunContext context)
        {
            Notes.Note("update " + Read(context));
        }

        private static string Ns(TimeStamp time)
        {
            return time.NanosecondsSinceEpoch.ToString(CultureInfo.InvariantCulture);
        }

        private async Task WaitForCycles(RunContext context)
        {
            try
            {
                // Made in Registered, before the object has a time: it ends at the first Update.
                Cycle first = await context.NextCycle();
                Notes.Note("first " + Ns(first.Time));
                // The ticker shows from some cycle on.
                while (Ships.TickerDraft(ships_) == null)
                {
                    await context.NextCycle();
                }
                for (int i = 0; i < Probes; i++)
                {
                    await context.NextCycle();
                    Notes.Note("next " + Read(context));
                }
                // The test reads each probe's note and the Update after it as neighbours. Called in the last probe's
                // cycle, the delay's first note would come between them, so it is called a cycle later.
                await context.NextCycle();
                Notes.Note("called " + Ns(context.Time));
                Cycle delayed = await context.Delay(Wait);
                Notes.Note("delayed " + Ns(delayed.Time));
                Notes.Note("called0 " + Ns(context.Time));
                Cycle next = await context.Delay(new Duration(0L));
                Notes.Note("delayed0 " + Ns(next.Time));
            }
            catch (Exception e)
            {
                Notes.Note("failed: " + e);
            }
            finally
            {
                Notes.Done();
            }
        }

        // The cycle's time and the ticker's draft, or "none" before the ticker is seen.
        private string Read(RunContext context)
        {
            return Ns(context.Time) + " " + (Ships.TickerDraft(ships_) ?? "none");
        }
    }
}
