// === DeferredAnswerTests.cs ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Concurrent;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Hosting;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // A hosting.Ship whose deferred plot answers through the task its body returns, called by id from its own
    // component through the C++ generated path: answered when the task ends, whether at once, a cycle later or on a
    // worker, and failed when the task faults or is canceled or the body throws before there is a task. An answer held
    // when its object is removed or its component stops goes with them, and a task that ends after that gives nothing.
    [TestFixture]
    public sealed class DeferredAnswerTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_deferred\n";

        // A deferred plot is answered when its task ends, whether at once, a cycle later or on a worker, and fails
        // with the body's text when the task faults or is canceled or the body throws before there is a task.
        [Test]
        [Timeout(120000)]
        public void ADeferredMethodIsAnsweredWhenItsTaskEnds()
        {
            Plotter owner = new Plotter("plotter", Plotter.Mode.EveryWay);
            using (LogCapture errors = ErrorLines())
            {
                KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe,
                              config => config.Link<Hosting.Package>());

                Assert.That(errors.Lines, Is.Empty, errors.Describe());
            }

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(owner.Answer("now"), Is.EqualTo("answered now: route"), "a task ended when the body returned");
            Assert.That(owner.Answer("later"), Is.EqualTo("answered later: route"), "a task ended in a later cycle");
            Assert.That(owner.Answer("worker"), Is.EqualTo("answered worker: route"), "a task ended on a worker");
            Assert.That(owner.Answer("faults"), Is.EqualTo("BodyThrew: no chart for faults"), "a task that faulted");
            Assert.That(owner.Answer("throws"), Is.EqualTo("BodyThrew: no chart before the task"),
                        "a body that threw before there was a task");
            Assert.That(owner.Answer("cancels"), Is.EqualTo("BodyThrew: the task answering the call was canceled"));
            Assert.That(owner.Secret, Is.EqualTo(7U), "a local method, the author's own");
        }

        // An answer held when its component stops goes with it: the call ends CallerStopped, an await of it resumes
        // before the run-ended hook, and the task that ends after the stop gives nothing.
        [Test]
        [Timeout(120000)]
        public void AnAnswerHeldAtTheStopGoesWithItsComponent()
        {
            Plotter owner = new Plotter("plotter", Plotter.Mode.HeldToTheStop);
            Counts counts = default;
            using (LogCapture errors = ErrorLines())
            {
                KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe,
                              config => config.Link<Hosting.Package>(), kernel => counts = kernel.ReadCounts());
                owner.Chart.EndHeld();

                Assert.That(errors.Lines, Is.Empty, "a task that ended after the stop: " + errors.Describe());
            }

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(counts.HeldAnswers, Is.EqualTo(0UL), "held answers after the join");
            Assert.That(owner.Answer("held"), Does.StartWith("CallerStopped"),
                        "the caller's own call, which the C library completes at the stop before the held answer "
                        + "fails");
            Assert.That(owner.Awaited, Is.EqualTo("caught CallerStopped, then resumed"),
                        "an await of the same call and what it awaited next, both resumed before the run-ended hook");
        }

        // An answer held when its object is removed ends the call as ObjectGone, and the task that ends after the
        // removal gives nothing.
        [Test]
        [Timeout(120000)]
        public void AnAnswerHeldWhenItsObjectIsRemovedEndsTheCallAsGone()
        {
            Plotter owner = new Plotter("plotter", Plotter.Mode.HeldToTheRemoval);
            Counts counts = default;
            using (LogCapture errors = ErrorLines())
            {
                KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe,
                              config => config.Link<Hosting.Package>(), kernel => counts = kernel.ReadCounts());
                owner.Chart.EndHeld();

                Assert.That(errors.Lines, Is.Empty, "a task that ended after the removal: " + errors.Describe());
            }

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(owner.Answer("held"), Is.EqualTo("ObjectGone: object was removed"),
                        "the caller, once the chart left: the generated path keeps an error's kind");
            Assert.That(counts.HeldAnswers, Is.EqualTo(0UL), "held answers after the join");
        }

        // A deferred method that answers nothing is answered when its task ends, and its argument after the string
        // reaches the body.
        [Test]
        [Timeout(120000)]
        public void ADeferredMethodThatAnswersNothingIsAnsweredWhenItsTaskEnds()
        {
            Moorer owner = new Moorer("moorer");
            using (LogCapture errors = ErrorLines())
            {
                KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe,
                              config => config.Link<Hosting.Package>());

                Assert.That(errors.Lines, Is.Empty, errors.Describe());
            }

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(owner.Answer("now"), Is.EqualTo("answered"), "a task ended when the body returned");
            Assert.That(owner.Answer("later"), Is.EqualTo("answered"), "a task ended in a later cycle");
            Assert.That(owner.Answer("worker"), Is.EqualTo("answered"), "a task ended on a worker");
            Assert.That(owner.Answer("faults"), Is.EqualTo("BodyThrew: no berth for faults"), "a task that faulted");
            Assert.That(owner.Launch.LastSide, Is.EqualTo(Side.Starboard), "the argument after the string");
        }

        // The runtime's lines other than warnings: a failed answer writes one at error level.
        private static LogCapture ErrorLines()
        {
            return new LogCapture((logger, level) => level != LogLevel.Warn);
        }
    }

    // A hosting.Ship whose deferred plot answers each way the tests ask for, and whose local secret is its own.
    internal sealed class Chart : PlainShip
    {
        private TaskCompletionSource<string> later_;
        private TaskCompletionSource<string> held_;

        internal Chart(string name)
            : base(name, "steel")
        {
        }

        internal bool Holding
        {
            get { return held_ != null; }
        }

        public override uint Secret()
        {
            return 7U;
        }

        // In a later cycle, on the component's thread.
        internal void AnswerLater()
        {
            later_?.TrySetResult("later: route");
        }

        internal void EndHeld()
        {
            held_?.TrySetResult("held: route");
        }

        protected override Task<string> PlotImpl(string to)
        {
            switch (to)
            {
                case "now":
                    return Task.FromResult("now: route");
                case "later":
                    later_ = new TaskCompletionSource<string>();
                    return later_.Task;
                case "worker":
                    return Task.Run(delegate
                    {
                        Thread.Sleep(20);
                        return "worker: route";
                    });
                case "faults":
                    return Faults(to);
                case "throws":
                    throw new InvalidOperationException("no chart before the task");
                case "cancels":
                    TaskCompletionSource<string> canceled = new TaskCompletionSource<string>();
                    canceled.SetCanceled();
                    return canceled.Task;
                default:
                    held_ = new TaskCompletionSource<string>();
                    return held_.Task;
            }
        }

        // Faults after an await, which resumes on the component's thread.
        private static async Task<string> Faults(string to)
        {
            await Task.Yield();
            throw new InvalidOperationException("no chart for " + to);
        }
    }

    // Publishes a chart and calls its plot by name: every way at once, or one call whose answer it holds to the stop or
    // until it removes the chart.
    internal sealed class Plotter : TestComponent
    {
        // The chart, added as the run starts, is published by the second cycle, the first in which it is called.
        internal const int AskAtCycle = 2;

        // A cycle well after the ask, so the later answer comes in a cycle of its own.
        internal const int AnswerLaterAtCycle = AskAtCycle + 3;

        private static readonly string[] Plots = { "now", "later", "worker", "faults", "throws", "cancels" };

        private readonly Mode mode_;
        private readonly ConcurrentDictionary<string, string> answers_ = new ConcurrentDictionary<string, string>();
        private Source sea_;
        private Chart chart_;
        private bool removed_;
        private int cycles_;
        private uint secret_;
        private volatile string awaited_;

        internal Plotter(string name, Mode mode)
            : base(name, 3U)
        {
            mode_ = mode;
        }

        internal enum Mode
        {
            EveryWay,
            HeldToTheStop,
            HeldToTheRemoval
        }

        internal Chart Chart
        {
            get { return chart_; }
        }

        internal uint Secret
        {
            get { return Volatile.Read(ref secret_); }
        }

        internal string Answer(string to)
        {
            string answer;
            return answers_.TryGetValue(to, out answer) ? answer : "(no answer)";
        }

        internal string Awaited
        {
            get { return awaited_ ?? "(never resumed)"; }
        }

        internal override string Describe()
        {
            return cycles_ + " cycles, " + answers_.Count + " answers"
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                sea_ = context.Source("local.sea");
                chart_ = new Chart("c-1");
                sea_.Add(chart_);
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
                if (cycles_ == AskAtCycle)
                {
                    Volatile.Write(ref secret_, chart_.Secret());
                    foreach (string to in mode_ == Mode.EveryWay ? Plots : new[] { "held" })
                    {
                        Ask(to);
                    }
                }
                if (cycles_ == AnswerLaterAtCycle)
                {
                    chart_.AnswerLater();
                }
                // From the cycle after the ask, once the chart's body ran and keeps the held call's answer.
                bool held = cycles_ > AskAtCycle && chart_.Holding;
                if (mode_ == Mode.HeldToTheRemoval && held && !removed_)
                {
                    sea_.Remove(chart_);
                    removed_ = true;
                }
                bool finished = mode_ == Mode.EveryWay ? answers_.Count == Plots.Length
                                : mode_ == Mode.HeldToTheStop ? held
                                : answers_.ContainsKey("held");
                if (finished)
                {
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        private void Ask(string to)
        {
            WireWriter wire = new WireWriter(16);
            wire.WriteUtf8(to);
            Task<string> call = ObjectCalls.Call(NativeApi, chart_.NativeHandle, MemberIds.Method(NativeApi, "plot"),
                                                wire.ToArray(), TestOptions.CallDeadline, Decode.Utf8);
            call.ContinueWith(delegate(Task<string> ended) { answers_[to] = Outcomes.Of(ended); },
                              CancellationToken.None, TaskContinuationOptions.ExecuteSynchronously,
                              TaskScheduler.Default);
            if (mode_ == Mode.HeldToTheStop)
            {
                _ = AwaitHeld(call);
            }
        }

        // Awaits the held call as an author would, then yields once more: the stop's completion resumes the first
        // await, and what the second posts runs before the run-ended hook or never.
        private async Task AwaitHeld(Task<string> call)
        {
            try
            {
                await call;
                awaited_ = "answered";
            }
            catch (CallFailedException e)
            {
                awaited_ = "caught " + e.Reason;
            }
            await Task.Yield();
            awaited_ = awaited_ + ", then resumed";
        }
    }

    // A hosting.Tender whose deferred moor answers nothing, through the task its body returns.
    internal sealed class Launch : Tender.Base
    {
        private TaskCompletionSource<bool> later_;
        private int lastSide_ = -1;

        internal Launch(string name)
            : base(name, new Mooring(Hosting.Side.Port, 1.0))
        {
        }

        internal Side LastSide
        {
            get { return (Side)Volatile.Read(ref lastSide_); }
        }

        // In a later cycle, on the component's thread.
        internal void AnswerLater()
        {
            later_?.TrySetResult(true);
        }

        public override void Jot(Mooring at)
        {
        }

        protected override Task MoorImpl(string how, Side side)
        {
            Volatile.Write(ref lastSide_, (int)side);
            switch (how)
            {
                case "now":
                    return Task.CompletedTask;
                case "later":
                    later_ = new TaskCompletionSource<bool>();
                    return later_.Task;
                case "worker":
                    return Task.Run(delegate { Thread.Sleep(20); });
                default:
                    return Faults(how);
            }
        }

        protected override Task<Moorings> SurveyImpl(Mooring around, Fix fix)
        {
            return Task.FromResult(new Moorings(new[] { around }));
        }

        protected override Cargo LoadImpl(Cargo cargo, MaybeMooring maybe)
        {
            return cargo;
        }

        protected override Sounding SoundImpl()
        {
            return 2.0;
        }

        // Faults after an await, which resumes on the component's thread.
        private static async Task Faults(string how)
        {
            await Task.Yield();
            throw new InvalidOperationException("no berth for " + how);
        }
    }

    // Publishes a launch and calls its moor by name every way at once, as Plotter calls plot.
    internal sealed class Moorer : TestComponent
    {
        private static readonly string[] Ways = { "now", "later", "worker", "faults" };

        private readonly ConcurrentDictionary<string, string> answers_ = new ConcurrentDictionary<string, string>();
        private Launch launch_;
        private int cycles_;

        internal Moorer(string name)
            : base(name, 3U)
        {
        }

        internal Launch Launch
        {
            get { return launch_; }
        }

        internal string Answer(string how)
        {
            string answer;
            return answers_.TryGetValue(how, out answer) ? answer : "(no answer)";
        }

        internal override string Describe()
        {
            return cycles_ + " cycles, " + answers_.Count + " answers"
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                launch_ = new Launch("t-1");
                context.Source("local.sea").Add(launch_);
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
                if (cycles_ == Plotter.AskAtCycle)
                {
                    foreach (string how in Ways)
                    {
                        Ask(how);
                    }
                }
                if (cycles_ == Plotter.AnswerLaterAtCycle)
                {
                    launch_.AnswerLater();
                }
                if (answers_.Count == Ways.Length)
                {
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        private void Ask(string how)
        {
            WireWriter wire = new WireWriter(16);
            wire.WriteUtf8(how);
            wire.WriteUInt8((byte)Side.Starboard);
            Task call = ObjectCalls.Call(NativeApi, launch_.NativeHandle, MemberIds.Method(NativeApi, "moor"),
                                        wire.ToArray(), TestOptions.CallDeadline);
            call.ContinueWith(delegate(Task ended) { answers_[how] = Outcomes.Of(ended); }, CancellationToken.None,
                              TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
        }
    }
}
