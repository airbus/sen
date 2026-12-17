// === ComponentBodyModelTests.cs ======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Threading.Tasks;
using NUnit.Framework;
using Hosting;

namespace Sen.Model.Tests
{
    // A component's body where a generated model or a process of its own is needed: the rows the code after NextCycle
    // reads, a call pending at the stop, and the text Sen logs for a body that fails.
    [TestFixture]
    public sealed class ComponentBodyModelTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_body_model\n";

        // The code after NextCycle reads the rows OnCycle reads after it in the same cycle: the cycle's time and the
        // ticker's draft, which changes from cycle to cycle, in each of several cycles.
        [Test]
        [Timeout(120000)]
        public void TheCodeAfterNextCycleInABodyReadsTheRowsOfTheCycleItEndsIn()
        {
            TickerHost ticker = new TickerHost("ticker-host");
            RowReader reader = new RowReader("reader");
            KernelRun.Run(Yaml, reader, reader.Notes.WaitUntilDone, reader.Notes.Describe, config =>
            {
                config.Link<Hosting.Package>();
                config.Add(ticker);
            });

            string[] seen = reader.Notes.Seen;
            string all = reader.Notes.Describe();
            HashSet<string> drafts = new HashSet<string>();
            int bodies = 0;
            for (int i = 0; i < seen.Length; i++)
            {
                if (!seen[i].StartsWith("body ", StringComparison.Ordinal))
                {
                    continue;
                }
                bodies++;
                string read = seen[i].Substring("body ".Length);
                drafts.Add(read.Substring(read.IndexOf(' ') + 1));
                Assert.That(i + 1, Is.LessThan(seen.Length), all);
                Assert.That(seen[i + 1], Is.EqualTo("cycle " + read), "what OnCycle read right after: " + all);
            }
            Assert.That(bodies, Is.EqualTo(RowReader.Probes), all);
            Assert.That(drafts.Count, Is.GreaterThanOrEqualTo(3),
                        "the draft changed between the cycles read, so a read of an earlier cycle would show: " + all);
        }

        // A body awaiting a call at the stop: the call ends CallerStopped, and the body's catch, which sees Stopping
        // canceled, and its finally run on the component's thread before OnRunEnded.
        [Test]
        [Timeout(120000)]
        public void ABodyAwaitingACallAtTheStopCatchesCallerStoppedBeforeOnRunEnded()
        {
            ShipKeeper keeper = new ShipKeeper("keeper", "sim.body");
            NeverCaller caller = new NeverCaller("caller", "sim.body");
            KernelRun.Run(Yaml, caller, caller.Notes.WaitUntilDone, caller.Notes.Describe, config =>
            {
                config.Link<Hosting.Package>();
                config.Add(keeper);
            });

            Assert.That(caller.Notes.Seen, Is.EqualTo(new[]
            {
                "asked", "caught CallerStopped, Stopping True", "finally, on the runner True", "run_ended",
            }), caller.Notes.Describe());
        }

        // A body that throws during the run, and one whose RunAsync returns null, each fail their component with their
        // own text, which Sen logs with the component's name, and each kernel stops with exit code 1. In a process of
        // its own, whose output holds the log.
        [Test]
        [Timeout(180000)]
        public void ABodyThatFailsFailsItsComponentWithItsTextInTheLog()
        {
            HarnessHostRun run = HarnessHostRun.Of("--body-fault", "kernel:\n  appName: sen_cs_body_fault\n",
                                                   "sen-body-fault");

            Assert.That(run.Output,
                        Does.Contain("component 'faulty' failed: RunAsync threw: InvalidOperationException: the body "
                                     + "failed on purpose"), run.Ending);
            Assert.That(run.Output, Does.Contain("component 'empty' failed: RunAsync returned null: return "
                                                 + "Task.CompletedTask when there is nothing to await"), run.Ending);
            Assert.That(run.Output, Does.Contain("faulty: the kernel joined with 1"), run.Ending);
            Assert.That(run.Output, Does.Contain("empty: the kernel joined with 1"), run.Ending);
        }
    }

    // Reads the ticker's ship after each NextCycle in its body, and in each OnCycle, writing down the cycle's time and
    // the draft each read once the ticker shows.
    internal sealed class RowReader : Component
    {
        internal const int Probes = 30;

        private Ship.Subscription ships_;

        internal RowReader(string name)
            : base(name, TestOptions.Group(4U))
        {
        }

        internal Notes Notes { get; } = new Notes();

        protected override void OnRunStarting(RunContext context)
        {
            ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM sim.cycle");
        }

        protected override async Task RunAsync(RunContext context)
        {
            do
            {
                await context.NextCycle();
            }
            while (Ships.TickerDraft(ships_) == null);
            for (int i = 0; i < Probes; i++)
            {
                Cycle cycle = await context.NextCycle();
                Notes.Note("body " + Read(cycle));
            }
            Notes.Done();
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (Ships.TickerDraft(ships_) != null)
            {
                Notes.Note("cycle " + Read(cycle));
            }
        }

        protected override void OnRunEnded()
        {
            ships_?.Dispose();
        }

        private string Read(Cycle cycle)
        {
            return cycle.Time.NanosecondsSinceEpoch.ToString(CultureInfo.InvariantCulture) + " "
                   + Ships.TickerDraft(ships_);
        }
    }

    // Calls the keeper's ship that never answers from its body, once it shows, and writes down how the call ended,
    // the body's finally and OnRunEnded.
    internal sealed class NeverCaller : Component
    {
        private readonly string bus_;
        private Ship.Subscription ships_;

        internal NeverCaller(string name, string bus)
            : base(name, TestOptions.Group(4U))
        {
            bus_ = bus;
        }

        internal Notes Notes { get; } = new Notes();

        protected override void OnRunStarting(RunContext context)
        {
            ships_ = Ship.Subscribe(context, "SELECT hosting.Ship FROM " + bus_);
        }

        protected override async Task RunAsync(RunContext context)
        {
            Ship never;
            while (!Ships.TryFind(ships_, ShipKeeper.Never, out never))
            {
                await context.NextCycle();
            }
            Task<string> asked = never.PlotAsync("nowhere", Deadline.Of(Duration.FromSeconds(60.0)));
            Notes.Note("asked");
            Notes.Done();
            try
            {
                await asked;
                Notes.Note("answered");
            }
            catch (CallFailedException failed)
            {
                Notes.Note("caught " + failed.Reason + ", Stopping " + context.Stopping.IsCancellationRequested);
            }
            finally
            {
                Notes.Note("finally, on the runner " + (Environment.CurrentManagedThreadId == RunnerThread));
            }
        }

        protected override void OnRunEnded()
        {
            Notes.Note("run_ended");
            ships_?.Dispose();
        }
    }
}
