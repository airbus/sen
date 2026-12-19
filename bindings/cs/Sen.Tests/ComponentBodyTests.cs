// === ComponentBodyTests.cs ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Sen.Interop;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // A component's body, RunAsync: where it starts, how it ends or fails, where the code after NextCycle, Delay,
    // Task.Delay and Task.Run runs against the cycles, and what the stop does to it.
    [TestFixture]
    public sealed class ComponentBodyTests
    {
        private static readonly string Yaml = ConfigYaml("sen_cs_body");
        private const string VirtualYaml = "kernel:\n  appName: sen_cs_body_virtual\n  runMode: virtualTimeRunning\n";

        // Fifty cycles long, so a delay that ended early cannot be taken for one that waited.
        private static readonly Duration Wait = Duration.FromSeconds(0.1);

        public enum StartFailure
        {
            Throws,
            Faults,
            IsCanceled,
            IsNull,
        }

        public enum Waiting
        {
            NextCycle,
            Delay,
            TaskDelayOnStopping,
        }

        // A body that throws, or whose task has faulted, has been canceled or is null as RunAsync returns, fails the
        // component in the run-starting hook: the kernel stops with exit code 1, no cycle drains what the body posted,
        // and OnRunEnded never runs. The line counting what the queue still held shows the post was made.
        [TestCase(StartFailure.Throws)]
        [TestCase(StartFailure.Faults)]
        [TestCase(StartFailure.IsCanceled)]
        [TestCase(StartFailure.IsNull)]
        [Timeout(60000)]
        public void ABodyThatHasFailedByItsFirstAwaitFailsTheStartAsAThrowFromOnRunStartingDoes(StartFailure form)
        {
            BodyRunner runner = new BodyRunner("body", (context, me) =>
            {
                me.PostSaw("drained");
                switch (form)
                {
                    case StartFailure.Throws:
                        throw new InvalidOperationException("the body failed on purpose");
                    case StartFailure.Faults:
                        return Task.FromException(new InvalidOperationException("the body failed on purpose"));
                    case StartFailure.IsCanceled:
                        return Task.FromCanceled(new CancellationToken(true));
                    default:
                        return null;
                }
            });

            List<string> warned = Logged("body", LogLevel.Warn,
                                         () => Assert.That(RunUntilItStops(runner), Is.EqualTo(1), runner.Describe()));

            Assert.That(runner.Seen, Is.EqualTo(new[] { "run_starting" }),
                        "no cycle drained the queue, and OnRunEnded did not run");
            Assert.That(warned, Is.EqualTo(new[] { "1 piece(s) of work queued for body did not run: it failed" }));
        }

        // The body starts inside the run-starting hook, right after OnRunStarting, under the component's context.
        // The hook is entered here directly, so no cycle can come between.
        [Test]
        [Timeout(60000)]
        public void TheBodyStartsInsideTheRunStartingHookRightAfterOnRunStarting()
        {
            BodyRunner runner = new BodyRunner("body", (context, me) =>
            {
                me.Saw("body, inside a hook " + HookThread.Inside + ", under the component's context "
                       + (SynchronizationContext.Current is RunnerContext));
                return Task.CompletedTask;
            });

            Assert.That(runner.EnterHook(IntPtr.Zero, HookKind.RunStarting), Is.EqualTo(Status.Ok));
            Assert.That(runner.Seen, Is.EqualTo(new[]
            {
                "run_starting", "body, inside a hook True, under the component's context True",
            }));
        }

        // In a running kernel the body starts on the component's thread, with the context OnRunStarting was handed,
        // and the first cycle comes after it.
        [Test]
        [Timeout(60000)]
        public void TheBodyRunsOnTheComponentsThreadWithTheContextOnRunStartingWasHanded()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                me.Saw("body, on the runner " + me.OnTheRunner + ", the same context "
                       + ReferenceEquals(context, me.Context));
                await context.NextCycle();
                me.Ready();
            });

            Assert.That(RunUntilReady(runner), Is.EqualTo(0));
            string[] seen = runner.Seen;
            Assert.That(seen.Length, Is.GreaterThan(2), runner.Describe());
            Assert.That(seen[0], Is.EqualTo("run_starting"), runner.Describe());
            Assert.That(seen[1], Is.EqualTo("body, on the runner True, the same context True"), runner.Describe());
            Assert.That(seen[2], Does.StartWith("cycle "), "the first cycle comes after the body started");
        }

        // A body that runs to its end leaves the component cycling until the kernel stops, with exit code 0.
        [Test]
        [Timeout(60000)]
        public void ABodyThatEndsLeavesTheComponentCyclingUntilTheKernelStops()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                await context.NextCycle();
                me.Saw("body ended");
            });
            runner.AtCycle = (me, number) =>
            {
                if (number == 20)
                {
                    me.Ready();
                }
            };

            Assert.That(RunUntilReady(runner), Is.EqualTo(0));
            string[] seen = runner.Seen;
            int ended = Array.IndexOf(seen, "body ended");
            Assert.That(ended, Is.GreaterThan(0), runner.Describe());
            Assert.That(seen.Skip(ended + 1).Count(s => s.StartsWith("cycle ", StringComparison.Ordinal)),
                        Is.GreaterThanOrEqualTo(18), "the cycles after the body ended: " + runner.Describe());
            Assert.That(seen.Last(), Is.EqualTo("run_ended"), runner.Describe());
        }

        // A throw from the body during the run fails the component in the cycle it threw in: OnCycle does not run in
        // that cycle, the kernel stops with exit code 1, and OnRunEnded never runs.
        [Test]
        [Timeout(60000)]
        public void ABodyThatThrowsDuringTheRunFailsTheComponentAndOnCycleDoesNotRunInThatCycle()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                for (int i = 0; i < 3; i++)
                {
                    Cycle cycle = await context.NextCycle();
                    me.Saw("body " + BodyRunner.Ns(cycle.Time));
                }
                throw new InvalidOperationException("the body failed on purpose");
            });

            Assert.That(RunUntilItStops(runner), Is.EqualTo(1), runner.Describe());
            string[] seen = runner.Seen;
            string[] bodies = seen.Where(s => s.StartsWith("body ", StringComparison.Ordinal)).ToArray();
            Assert.That(bodies.Length, Is.EqualTo(3), runner.Describe());
            string[] expected =
            {
                "run_starting",
                bodies[0], "cycle " + bodies[0].Substring(5),
                bodies[1], "cycle " + bodies[1].Substring(5),
                bodies[2],
            };
            Assert.That(seen, Is.EqualTo(expected), "no OnCycle after the throw, and no OnRunEnded");
        }

        // A body that OnCycle resumes, by completing the task it awaits, and that throws there fails the component in
        // that same cycle: no later cycle drains what OnCycle posted, which the count of the queue's leftovers shows.
        [Test]
        [Timeout(60000)]
        public void ABodyResumedInsideOnCycleThatThrowsThereFailsThatCycle()
        {
            TaskCompletionSource<bool> released = new TaskCompletionSource<bool>();
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                await released.Task;
                me.Saw("resumed");
                throw new InvalidOperationException("the body failed on purpose");
            });
            runner.AtCycle = (me, number) =>
            {
                if (number == 3)
                {
                    me.PostSaw("drained");
                    released.TrySetResult(true);
                }
            };

            List<string> warned = Logged("body", LogLevel.Warn,
                                         () => Assert.That(RunUntilItStops(runner), Is.EqualTo(1), runner.Describe()));

            string[] seen = runner.Seen;
            Assert.That(seen.Last(), Is.EqualTo("resumed"), runner.Describe());
            Assert.That(seen, Does.Not.Contain("drained"), "a later cycle ran: " + runner.Describe());
            Assert.That(warned, Is.EqualTo(new[] { "1 piece(s) of work queued for body did not run: it failed" }));
        }

        // A failure ends the run without OnRunEnded, and Stopping is canceled in the failing cycle, on the component's
        // thread: a callback registered on it runs there.
        [Test]
        [Timeout(60000)]
        public void AFailureCancelsStoppingOnTheComponentsThread()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                context.Stopping.Register(() => me.Saw("callback, on the runner " + me.OnTheRunner));
                await context.NextCycle();
                throw new InvalidOperationException("the body failed on purpose");
            });

            Assert.That(RunUntilItStops(runner), Is.EqualTo(1), runner.Describe());
            Assert.That(runner.Seen, Is.EqualTo(new[] { "run_starting", "callback, on the runner True" }),
                        runner.Describe());
        }

        // An OnCycle that throws while the body waits ends the run: Stopping is canceled on the component's thread, the
        // body's catch and finally never run, and the line counting the queue's leftovers says the component failed.
        [Test]
        [Timeout(60000)]
        public void AnOnCycleThatThrowsWhileTheBodyWaitsEndsTheRunWithoutTheBodysCatchOrFinally()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                context.Stopping.Register(() => me.Saw("callback, on the runner " + me.OnTheRunner));
                try
                {
                    while (true)
                    {
                        await context.NextCycle();
                    }
                }
                catch (OperationCanceledException)
                {
                    me.Saw("caught");
                }
                finally
                {
                    me.Saw("finally");
                }
            });
            runner.AtCycle = (me, number) =>
            {
                if (number == 3)
                {
                    throw new InvalidOperationException("OnCycle failed on purpose");
                }
            };

            List<string> warned = Logged("body", LogLevel.Warn,
                                         () => Assert.That(RunUntilItStops(runner), Is.EqualTo(1), runner.Describe()));

            string[] seen = runner.Seen;
            Assert.That(seen.Last(), Is.EqualTo("callback, on the runner True"), runner.Describe());
            Assert.That(seen, Does.Not.Contain("caught"), runner.Describe());
            Assert.That(seen, Does.Not.Contain("finally"), runner.Describe());
            Assert.That(seen, Does.Not.Contain("run_ended"), runner.Describe());
            Assert.That(warned, Is.EqualTo(new[] { "1 piece(s) of work queued for body did not run: it failed" }));
        }

        // A callback on Stopping that asks a stop with its own code as OnCycle throws leaves the exit code at 1: the
        // failure is reported before the callback runs, and the first stop asked for stands.
        [Test]
        [Timeout(60000)]
        public void AStopAskedByACallbackOnStoppingAsTheComponentFailsLeavesExitCodeOne()
        {
            BodyRunner runner = new BodyRunner("body", (context, me) =>
            {
                context.Stopping.Register(() => me.Saw("asked 7: " + Outcome(() => context.RequestStop(7))));
                return Task.CompletedTask;
            });
            runner.AtCycle = (me, number) =>
            {
                if (number == 3)
                {
                    throw new InvalidOperationException("OnCycle failed on purpose");
                }
            };

            Assert.That(RunUntilItStops(runner), Is.EqualTo(1), runner.Describe());
            Assert.That(runner.Seen, Does.Contain("asked 7: nothing thrown"), "the callback's stop was not asked");
        }

        // The same while a component of a later group is still being initialized, so the failure and the callback's
        // stop both come before Sen runs, when Sen drops a stop: the code it takes once it runs is still the first, 1.
        // OnCycle throws in the first cycle after the later component's first init call, and the calls counted then
        // show it was still being initialized, so Sen was not running.
        [Test]
        [Timeout(60000)]
        public void AStopAskedByACallbackOnStoppingBeforeSenRunsLeavesExitCodeOne()
        {
            ComponentOptions later = new ComponentOptions { Group = 2U, CycleTime = new Duration(2000000L) };
            Recorder late = new Recorder("late", later)
            {
                DelaysBeforeDone = 500,
                RetryAfter = new Duration(5000000L),
            };
            int initsAtTheFailure = -1;
            BodyRunner runner = new BodyRunner("body", (context, me) =>
            {
                context.Stopping.Register(() => me.Saw("asked 7: " + Outcome(() => context.RequestStop(7))));
                return Task.CompletedTask;
            });
            runner.AtCycle = (me, number) =>
            {
                int inits = late.Hooks.Count(hook => hook == "init");
                if (inits >= 1)
                {
                    Volatile.Write(ref initsAtTheFailure, inits);
                    throw new InvalidOperationException("OnCycle failed on purpose");
                }
            };

            Assert.That(RunUntilItStops(runner, late), Is.EqualTo(1), runner.Describe());
            Assert.That(runner.Seen, Does.Contain("asked 7: nothing thrown"), "the callback's stop was not asked");
            Assert.That(Volatile.Read(ref initsAtTheFailure), Is.InRange(1, late.DelaysBeforeDone),
                        "the later group was not still in its init calls when the component failed");
        }

        // A body canceled before the stop is a failure: the kernel stops with exit code 1 and OnCycle does not run in
        // that cycle.
        [Test]
        [Timeout(60000)]
        public void ABodyCanceledBeforeTheStopFailsTheComponent()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                await context.NextCycle();
                me.Saw("canceling");
                throw new OperationCanceledException("canceled on purpose");
            });

            Assert.That(RunUntilItStops(runner), Is.EqualTo(1), runner.Describe());
            Assert.That(runner.Seen, Is.EqualTo(new[] { "run_starting", "canceling" }), runner.Describe());
        }

        // The code after NextCycle runs in the next cycle on the component's thread, before that cycle's OnCycle, and
        // reads the same time as it. It runs from the queue, after work posted before the await, where code resumed
        // inline would run first. The first NextCycle, made in the run-starting hook, ends at the first cycle.
        [Test]
        [Timeout(60000)]
        public void TheCodeAfterNextCycleRunsInTheNextCycleBeforeItsOnCycle()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                for (int i = 0; i < 5; i++)
                {
                    me.PostSaw("posted " + i);
                    Cycle cycle = await context.NextCycle();
                    me.Saw("body " + BodyRunner.Ns(cycle.Time) + ", the context's time " + (context.Time == cycle.Time)
                           + ", on the runner " + me.OnTheRunner);
                }
                me.Ready();
            });

            Assert.That(RunUntilReady(runner), Is.EqualTo(0));
            string[] seen = runner.Seen;
            string all = runner.Describe();
            Assert.That(Array.FindIndex(seen, s => s.StartsWith("cycle ", StringComparison.Ordinal)),
                        Is.EqualTo(Array.FindIndex(seen, s => s.StartsWith("body ", StringComparison.Ordinal)) + 1),
                        "the first NextCycle ends at the first cycle: " + all);
            int bodies = 0;
            for (int i = 0; i < seen.Length; i++)
            {
                if (!seen[i].StartsWith("body ", StringComparison.Ordinal))
                {
                    continue;
                }
                string time = seen[i].Substring(5, seen[i].IndexOf(',') - 5);
                Assert.That(seen[i], Does.EndWith(", the context's time True, on the runner True"), all);
                Assert.That(seen[i - 1], Is.EqualTo("posted " + bodies),
                            "the work posted before the await ran first: " + all);
                Assert.That(i + 1, Is.LessThan(seen.Length), all);
                Assert.That(seen[i + 1], Is.EqualTo("cycle " + time), "the OnCycle right after: " + all);
                bodies++;
            }
            Assert.That(bodies, Is.EqualTo(5), all);
        }

        // The code after an await of NextCycle made with ConfigureAwait(false) leaves the component's thread.
        [Test]
        [Timeout(60000)]
        public void TheCodeAfterNextCycleAwaitedWithConfigureAwaitFalseRunsOffTheComponentsThread()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                await context.NextCycle();
                await context.NextCycle().ConfigureAwait(false);
                me.Saw("after ConfigureAwait(false), on the runner " + me.OnTheRunner);
                me.Ready();
            });

            Assert.That(RunUntilReady(runner), Is.EqualTo(0));
            Assert.That(runner.Seen, Does.Contain("after ConfigureAwait(false), on the runner False"),
                        runner.Describe());
        }

        // Delay ends at the first cycle whose time is at least the call's cycle time plus the duration, never in the
        // cycle it was called in; a zero duration ends at the next cycle. The cycle times are seen to grow before any
        // delay is checked, and the delay spans many cycles, so neither a still clock nor an early end goes unseen.
        [Test]
        [Timeout(60000)]
        public void DelayEndsAtTheFirstCycleItsDurationHasPassedAndNeverInTheCycleItWasCalledIn()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                Cycle called = await context.NextCycle();
                me.Saw("called " + BodyRunner.Ns(called.Time));
                Cycle delayed = await context.Delay(Wait);
                me.Saw("delayed " + BodyRunner.Ns(delayed.Time));
                me.Saw("called0 " + BodyRunner.Ns(context.Time));
                Cycle next = await context.Delay(new Duration(0L));
                me.Saw("delayed0 " + BodyRunner.Ns(next.Time));
                me.Ready();
            });

            Assert.That(RunUntilReady(runner), Is.EqualTo(0));
            string[] seen = runner.Seen;
            string all = runner.Describe();
            long[] cycles = seen.Where(s => s.StartsWith("cycle ", StringComparison.Ordinal))
                                .Select(s => ValueOf(s)).ToArray();
            for (int i = 1; i < cycles.Length; i++)
            {
                Assert.That(cycles[i], Is.GreaterThan(cycles[i - 1]), "Sen's clock moves from cycle to cycle: " + all);
            }

            int calledAt = Array.FindIndex(seen, s => s.StartsWith("called ", StringComparison.Ordinal));
            int delayedAt = Array.FindIndex(seen, s => s.StartsWith("delayed ", StringComparison.Ordinal));
            Assert.That(calledAt, Is.GreaterThan(0), all);
            Assert.That(delayedAt, Is.GreaterThan(calledAt), all);
            long call = ValueOf(seen[calledAt]);
            long due = call + Wait.Nanoseconds;
            long ended = ValueOf(seen[delayedAt]);
            Assert.That(seen[calledAt + 1], Is.EqualTo("cycle " + call), "the call's own cycle went by: " + all);
            for (int i = calledAt + 1; i < delayedAt; i++)
            {
                Assert.That(seen[i], Does.StartWith("cycle "), all);
                Assert.That(ValueOf(seen[i]), Is.LessThan(due), "a cycle the delay was due in went by: " + all);
            }
            Assert.That(ended, Is.GreaterThanOrEqualTo(due), "the delay ended before its duration passed: " + all);

            // The zero delay, called in the cycle the first one ended in, ends in the cycle after it.
            Assert.That(seen.Length, Is.GreaterThan(delayedAt + 4), all);
            Assert.That(seen[delayedAt + 1], Is.EqualTo("called0 " + ended), all);
            Assert.That(seen[delayedAt + 2], Is.EqualTo("cycle " + ended), "the code after Delay runs before OnCycle");
            Assert.That(seen[delayedAt + 3], Does.StartWith("delayed0 "), all);
            long next = ValueOf(seen[delayedAt + 3]);
            Assert.That(next, Is.GreaterThan(ended), "a zero delay ended in the cycle it was called in: " + all);
            Assert.That(seen[delayedAt + 4], Is.EqualTo("cycle " + next), all);
        }

        // Waits that end in the same cycle end in the order of their due times, and those due together in the order
        // they were made: NextCycle, due at the call, before two one-nanosecond delays made before it, in their order;
        // a long delay made between them ends later.
        [Test]
        [Timeout(60000)]
        public void WaitsEndingInOneCycleEndByDueTimeThenByCallOrder()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                Cycle called = await context.NextCycle();
                me.Saw("called " + BodyRunner.Ns(called.Time));
                Task<Cycle> tiny1 = context.Delay(new Duration(1L));
                Task<Cycle> longer = context.Delay(Wait);
                Task<Cycle> tiny2 = context.Delay(new Duration(1L));
                Task<Cycle> next = context.NextCycle();
                await Task.WhenAll(SawEnd(me, "tiny1", tiny1), SawEnd(me, "longer", longer), SawEnd(me, "tiny2", tiny2),
                                   SawEnd(me, "next", next));
                me.Ready();
            });

            Assert.That(RunUntilReady(runner), Is.EqualTo(0));
            string[] seen = runner.Seen;
            string all = runner.Describe();
            int calledAt = Array.FindIndex(seen, s => s.StartsWith("called ", StringComparison.Ordinal));
            Assert.That(calledAt, Is.GreaterThan(0), all);
            long call = ValueOf(seen[calledAt]);
            Assert.That(seen.Length, Is.GreaterThan(calledAt + 5), all);
            Assert.That(seen[calledAt + 1], Is.EqualTo("cycle " + call), all);
            long first = ValueOf(seen[calledAt + 2]);
            Assert.That(first, Is.GreaterThan(call), all);
            Assert.That(seen.Skip(calledAt + 2).Take(4), Is.EqualTo(new[]
            {
                "next " + first, "tiny1 " + first, "tiny2 " + first, "cycle " + first,
            }), "the waits that ended in the cycle after the call, in the order they ended: " + all);
            int longerAt = Array.FindIndex(seen, s => s.StartsWith("longer ", StringComparison.Ordinal));
            Assert.That(longerAt, Is.GreaterThan(calledAt + 5), all);
            Assert.That(ValueOf(seen[longerAt]), Is.GreaterThanOrEqualTo(call + Wait.Nanoseconds), all);
        }

        // During the run another thread is refused NextCycle and Delay, and a negative delay is refused on the
        // component's thread; after the run, from any thread, Stopping is canceled and both answer a canceled task.
        [Test]
        [Timeout(60000)]
        public void NextCycleAndDelayRefuseOtherThreadsAndNegativeDelaysAndAreCanceledAfterTheRun()
        {
            BodyRunner runner = new BodyRunner("body", (context, me) =>
            {
                me.Saw("NextCycle off the runner: " + Task.Run(() => Outcome(() => context.NextCycle())).Result);
                me.Saw("Delay off the runner: " + Task.Run(() => Outcome(() => context.Delay(Wait))).Result);
                me.Saw("a negative Delay: " + Outcome(() => context.Delay(new Duration(-1L))));
                me.Ready();
                return Task.CompletedTask;
            });

            Assert.That(RunUntilReady(runner), Is.EqualTo(0));
            Assert.That(runner.Seen, Does.Contain("NextCycle off the runner: WrongThreadException"), runner.Describe());
            Assert.That(runner.Seen, Does.Contain("Delay off the runner: WrongThreadException"), runner.Describe());
            Assert.That(runner.Seen, Does.Contain("a negative Delay: ArgumentOutOfRangeException"), runner.Describe());

            RunContext after = runner.Context;
            Assert.That(after.Stopping.IsCancellationRequested, Is.True, "Stopping, after the run");
            Assert.That(after.NextCycle().IsCanceled, Is.True, "NextCycle, after the run, from the test's thread");
            Assert.That(after.Delay(Wait).IsCanceled, Is.True, "Delay, after the run, from the test's thread");
            Assert.Throws<ArgumentOutOfRangeException>(() => after.Delay(new Duration(-1L)));
        }

        // The code after an await of Task.Delay or Task.Run, made on the component's thread, runs on that thread.
        [Test]
        [Timeout(60000)]
        public void TheCodeAfterTaskDelayAndTaskRunRunsOnTheComponentsThread()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                await Task.Delay(10);
                me.Saw("after Task.Delay, on the runner " + me.OnTheRunner);
                int ranOn = await Task.Run(() => Environment.CurrentManagedThreadId);
                me.Saw("Task.Run ran off the runner " + (ranOn != me.RunnerThread));
                me.Saw("after Task.Run, on the runner " + me.OnTheRunner);
                me.Ready();
            });

            Assert.That(RunUntilReady(runner), Is.EqualTo(0));
            string[] steps = runner.Seen.Where(s => !s.StartsWith("cycle ", StringComparison.Ordinal)).ToArray();
            Assert.That(steps, Is.EqualTo(new[]
            {
                "run_starting", "after Task.Delay, on the runner True", "Task.Run ran off the runner True",
                "after Task.Run, on the runner True", "run_ended",
            }), runner.Describe());
        }

        // A stop while the body waits cancels the wait: its catch, which sees Stopping canceled and the cancellation
        // carrying that token, and its finally run on the component's thread before OnRunEnded, and the exit code is
        // the stop's.
        [TestCase(Waiting.NextCycle)]
        [TestCase(Waiting.Delay)]
        [TestCase(Waiting.TaskDelayOnStopping)]
        [Timeout(60000)]
        public void AStopWhileTheBodyWaitsRunsItsCatchAndFinallyBeforeOnRunEndedAndKeepsTheExitCode(Waiting on)
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                await context.NextCycle();
                me.Ready();
                try
                {
                    switch (on)
                    {
                        case Waiting.NextCycle:
                            while (true)
                            {
                                await context.NextCycle();
                            }
                        case Waiting.Delay:
                            await context.Delay(Duration.FromSeconds(3600.0));
                            break;
                        default:
                            await Task.Delay(System.Threading.Timeout.Infinite, context.Stopping);
                            break;
                    }
                    me.Saw("the wait ended");
                }
                catch (OperationCanceledException canceled)
                {
                    me.Saw("caught, Stopping " + context.Stopping.IsCancellationRequested + ", its token "
                           + (canceled.CancellationToken == context.Stopping));
                }
                finally
                {
                    me.Saw("finally, on the runner " + me.OnTheRunner);
                }
            });

            Assert.That(RunUntilReady(runner, 5), Is.EqualTo(5), "the stop's exit code: " + runner.Describe());
            string[] seen = runner.Seen;
            Assert.That(seen.Skip(seen.Length - 3), Is.EqualTo(new[]
            {
                "caught, Stopping True, its token True", "finally, on the runner True", "run_ended",
            }), runner.Describe());
        }

        // A body that does not catch the stop's cancellation ends quietly: nothing is logged for it at any level, and
        // the exit code is the stop's.
        [Test]
        [Timeout(60000)]
        public void ABodyCanceledByTheStopEndsQuietly()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                await context.NextCycle();
                me.Ready();
                while (true)
                {
                    await context.NextCycle();
                }
            });

            int exitCode = -1;
            List<string> lines = Logged("body", null, () => exitCode = RunUntilReady(runner, 4));

            Assert.That(exitCode, Is.EqualTo(4), "the stop's exit code: " + runner.Describe());
            Assert.That(lines, Is.Empty);
            Assert.That(runner.Seen.Last(), Is.EqualTo("run_ended"), runner.Describe());
        }

        // At the stop each throw is logged under the component's name with its own kind and message: one from a
        // callback on Stopping, one from the body's finally, and one from work the finally posted. OnRunEnded still
        // runs and the exit code is the stop's.
        [Test]
        [Timeout(60000)]
        public void AThrowFromTheBodyAtTheStopIsLoggedAndLeavesTheExitCode()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                context.Stopping.Register(() => throw new InvalidOperationException("the callback failed on purpose"));
                await context.NextCycle();
                me.Ready();
                try
                {
                    while (true)
                    {
                        await context.NextCycle();
                    }
                }
                finally
                {
                    me.Saw("finally");
                    SynchronizationContext.Current.Post(
                        delegate { throw new InvalidOperationException("the posted work failed on purpose"); }, null);
                    throw new InvalidOperationException("the finally failed on purpose");
                }
            });

            int exitCode = 0;
            List<string> errors = Logged("body", LogLevel.Error, () => exitCode = RunUntilReady(runner, 3));

            Assert.That(exitCode, Is.EqualTo(3), "the stop's exit code: " + runner.Describe());
            Assert.That(runner.Seen.Skip(runner.Seen.Length - 2), Is.EqualTo(new[] { "finally", "run_ended" }),
                        runner.Describe());
            Assert.That(errors, Is.EquivalentTo(new[]
            {
                "work for body threw as its run ended: InvalidOperationException: the callback failed on purpose",
                "work for body threw as its run ended: InvalidOperationException: the posted work failed on purpose",
                "as body's run ended, RunAsync threw: InvalidOperationException: the finally failed on purpose",
            }));
        }

        // At the stop every wait ends even when reporting a callback's throw fails: the body's wait was canceled, so
        // the code after it was queued, and it is counted as the queue closes.
        [Test]
        [Timeout(60000)]
        public void EveryWaitEndsAtTheStopEvenWhenReportingACallbacksThrowFails()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                context.Stopping.Register(() => throw new InvalidOperationException("the callback failed on purpose"));
                await context.NextCycle();
                me.Ready();
                while (true)
                {
                    await context.NextCycle();
                }
            });

            List<string> warned = new List<string>();
            OwnedHooks.LogWatch = (logger, level, text) =>
            {
                if (logger != "body")
                {
                    return;
                }
                if (level == LogLevel.Error)
                {
                    throw new InvalidOperationException("the report failed on purpose");
                }
                lock (warned)
                {
                    warned.Add(text);
                }
            };
            try
            {
                Assert.That(RunUntilReady(runner), Is.EqualTo(0), runner.Describe());
            }
            finally
            {
                OwnedHooks.LogWatch = null;
            }

            lock (warned)
            {
                Assert.That(warned,
                            Is.EqualTo(new[] { "1 piece(s) of work queued for body did not run: its run had ended" }));
            }
        }

        // A callback registered on Stopping runs on the component's thread as the run ends, before OnRunEnded, and so
        // does one registered with useSynchronizationContext: true.
        [Test]
        [Timeout(60000)]
        public void ACallbackOnStoppingRunsOnTheComponentsThreadBeforeOnRunEnded()
        {
            BodyRunner runner = new BodyRunner("body", (context, me) =>
            {
                context.Stopping.Register(() => me.Saw("callback, on the runner " + me.OnTheRunner));
                context.Stopping.Register(() => me.Saw("callback through the context, on the runner " + me.OnTheRunner),
                                          useSynchronizationContext: true);
                me.Ready();
                return Task.CompletedTask;
            });

            Assert.That(RunUntilReady(runner), Is.EqualTo(0));
            string[] seen = runner.Seen;
            Assert.That(seen.Skip(seen.Length - 3), Is.EquivalentTo(new[]
            {
                "callback, on the runner True", "callback through the context, on the runner True", "run_ended",
            }), runner.Describe());
            Assert.That(seen.Last(), Is.EqualTo("run_ended"), runner.Describe());
        }

        // The stop runs eight rounds of queued work, and the body's finally resumes once a round; what is still queued
        // once OnRunEnded has run is dropped and counted in one line.
        [Test]
        [Timeout(60000)]
        public void WorkLeftAfterTheStopsLastRoundIsDroppedAndCountedInOneLine()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                await context.NextCycle();
                me.Ready();
                try
                {
                    while (true)
                    {
                        await context.NextCycle();
                    }
                }
                finally
                {
                    for (int i = 0; i < 20; i++)
                    {
                        await Task.Yield();
                        me.Saw("yield " + i);
                    }
                }
            });

            List<string> warned = Logged("body", LogLevel.Warn,
                                         () => Assert.That(RunUntilReady(runner), Is.EqualTo(0)));

            // The first round resumes the body from its canceled wait, and each later one from one yield.
            string[] yields = runner.Seen.Where(s => s.StartsWith("yield ", StringComparison.Ordinal)).ToArray();
            Assert.That(yields, Is.EqualTo(Enumerable.Range(0, 7).Select(i => "yield " + i).ToArray()),
                        runner.Describe());
            Assert.That(runner.Seen.Last(), Is.EqualTo("run_ended"), runner.Describe());
            Assert.That(warned,
                        Is.EqualTo(new[] { "1 piece(s) of work queued for body did not run: its run had ended" }));
        }

        // Work posted to the component's thread once its queue has closed stays out of the queue, and the first post
        // is logged at Warn, once.
        [Test]
        [Timeout(60000)]
        public void APostAfterTheQueueClosedIsDroppedAndLoggedOnce()
        {
            BodyRunner runner = new BodyRunner("body", (context, me) =>
            {
                me.Ready();
                return Task.CompletedTask;
            });

            List<string> warned = Logged("body", LogLevel.Warn, () =>
            {
                Assert.That(RunUntilReady(runner), Is.EqualTo(0));
                runner.Queue.Post(delegate { }, null);
                runner.Queue.Post(delegate { }, null);
            });

            Assert.That(runner.Core.Context.Pending, Is.EqualTo(0), "a post after the close was queued");
            Assert.That(warned.Count, Is.EqualTo(1), string.Join(" | ", warned));
            Assert.That(warned[0], Does.Contain("arrived after its run ended and did not run"));
        }

        // Under virtual time a delay of three cycles ends exactly three cycle times after the call: on Sen's clock,
        // whose cycles are seen one period apart, and in the cycle whose time is the due time itself.
        [Test]
        [Timeout(60000)]
        public void UnderVirtualTimeADelayEndsInTheCycleWhoseTimeItIsDue()
        {
            BodyRunner runner = new BodyRunner("body", async (context, me) =>
            {
                await context.NextCycle();
                me.Saw("virtual time " + context.IsVirtualTime);
                Cycle called = await context.NextCycle();
                me.Saw("called " + BodyRunner.Ns(called.Time));
                Cycle delayed = await context.Delay(new Duration(3L * BodyRunner.Period));
                me.Saw("delayed " + BodyRunner.Ns(delayed.Time));
                me.Ready();
            });

            Assert.That(RunUntilReady(runner, 0, VirtualYaml), Is.EqualTo(0));
            string[] seen = runner.Seen;
            string all = runner.Describe();
            Assert.That(seen, Does.Contain("virtual time True"), all);
            int calledAt = Array.FindIndex(seen, s => s.StartsWith("called ", StringComparison.Ordinal));
            Assert.That(calledAt, Is.GreaterThan(0), all);
            long call = ValueOf(seen[calledAt]);
            string[] expected =
            {
                "cycle " + call,
                "cycle " + (call + BodyRunner.Period),
                "cycle " + (call + (2L * BodyRunner.Period)),
                "delayed " + (call + (3L * BodyRunner.Period)),
            };
            Assert.That(seen.Skip(calledAt + 1).Take(4), Is.EqualTo(expected), all);
        }

        // Runs the kernel until the body is ready, then asks the stop with that exit code, and answers the join's.
        private static int RunUntilReady(BodyRunner runner, int exitCode = 0, string yaml = null)
        {
            using (KernelConfig config = KernelConfig.FromYamlString(yaml ?? Yaml))
            {
                config.Add(runner);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    bool ready = runner.WaitUntilReady(Patience);
                    kernel.RequestStop(exitCode);
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True,
                                "the kernel did not stop: " + runner.Describe());
                    Assert.That(ready, Is.True, "the body was not ready within " + Patience + ": " + runner.Describe());
                    return kernel.Stopped.Result;
                }
            }
        }

        // Runs the kernel until it stops by itself, as a failed component stops it; answers the exit code.
        private static int RunUntilItStops(BodyRunner runner, params Component[] others)
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(runner);
                foreach (Component other in others)
                {
                    config.Add(other);
                }
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True,
                                "the kernel did not stop by itself: " + runner.Describe());
                    return kernel.Stopped.Result;
                }
            }
        }

        // The lines the runtime writes for a component while the run goes: at one level, or at any for a null one.
        private static List<string> Logged(string component, LogLevel? level, Action run)
        {
            List<string> lines = new List<string>();
            OwnedHooks.LogWatch = (logger, at, text) =>
            {
                if (logger == component && (level == null || at == level))
                {
                    lock (lines)
                    {
                        lines.Add(text);
                    }
                }
            };
            try
            {
                run();
            }
            finally
            {
                OwnedHooks.LogWatch = null;
            }
            lock (lines)
            {
                return new List<string>(lines);
            }
        }

        // The end of one wait, written down from the code after it as "<name> <cycle time>".
        private static async Task SawEnd(BodyRunner me, string name, Task<Cycle> wait)
        {
            Cycle ended = await wait;
            me.Saw(name + " " + BodyRunner.Ns(ended.Time));
        }

        private static string Outcome(Action use)
        {
            try
            {
                use();
                return "nothing thrown";
            }
            catch (Exception e)
            {
                return e.GetType().Name;
            }
        }

        // The number after the first space of an entry, as BodyRunner writes a time.
        private static long ValueOf(string entry)
        {
            return long.Parse(entry.Substring(entry.IndexOf(' ') + 1), CultureInfo.InvariantCulture);
        }
    }
}
