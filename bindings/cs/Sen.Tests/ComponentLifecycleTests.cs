// === ComponentLifecycleTests.cs ======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Sen.Interop;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // A component's hooks against a running kernel, and the context its hooks and their continuations run under.
    [TestFixture]
    public sealed class ComponentLifecycleTests
    {
        private static readonly string Yaml = ConfigYaml("sen_cs_tests");

        // One component run once, to its first cycle and its stop, which several tests below read.
        private Recorder ran_;
        private int runnerThreadBeforeTheRun_;
        private int exitCode_;

        [OneTimeSetUp]
        public void RunOneComponent()
        {
            ran_ = new Recorder("recorder", Options());
            runnerThreadBeforeTheRun_ = ran_.RunnerThread;
            exitCode_ = RunToFirstCycle(Yaml, ran_, ran_.WaitForFirstCycle);
        }

        // A component runs through every hook, once each and in Sen's order, and is unloaded at the join, which
        // answers the exit code the stop was asked with.
        [Test]
        public void AComponentRunsThroughEveryHookAndIsUnloadedAtTheJoin()
        {
            Assert.That(exitCode_, Is.EqualTo(0));
            Assert.That(ran_.Hooks, Is.EqualTo(new[]
            {
                "preload", "load", "init", "run_starting", "cycle", "run_ended", "unload",
            }));
        }

        // The runner's thread is recorded in the run-starting hook, and the cycles run on that thread, which is one
        // of the kernel's and not the test's.
        [Test]
        public void TheRunStartingHookIsWhereTheRunnersThreadIsRecorded()
        {
            Assert.That(runnerThreadBeforeTheRun_, Is.EqualTo(0), "nothing is recorded before the run starts");
            Assert.That(ran_.RunStartingThread, Is.Not.EqualTo(0));
            Assert.That(ran_.RunnerThread, Is.EqualTo(ran_.RunStartingThread));
            Assert.That(ran_.CycleThread, Is.EqualTo(ran_.RunStartingThread), "the cycle is on the same thread");
            Assert.That(ran_.RunStartingThread, Is.Not.EqualTo(Environment.CurrentManagedThreadId),
                        "the kernel turns the cycles on a thread of its own, not the test's");
        }

        // A hook runs under the runtime's own synchronization context, so an await inside it comes back to the runner.
        [Test]
        public void AHookRunsUnderTheRuntimesOwnContext()
        {
            Assert.That(ran_.ContextInsideCycle, Is.InstanceOf<RunnerContext>());
        }

        // A component keeps what one run gave it, its thread, its release thread and its queue, so a second
        // configuration refuses a component that was added to one before.
        [Test]
        [Timeout(60000)]
        public void AComponentThatWasAddedOnceIsRefusedByASecondConfiguration()
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                SenException refused = Assert.Throws<SenException>(() => config.Add(ran_));
                Assert.That(refused.Kind, Is.EqualTo(SenErrorKind.State), refused.ToString());
                Assert.That(refused.Message, Does.Contain("'recorder' was added to a configuration before"));
            }
        }

        // The runtime holds a component from the moment it is added, and the join runs the free callback that lets
        // go of every component.
        [Test]
        [Timeout(60000)]
        [Repeat(ReleaseRuns)]
        public void EveryHandleTheLibraryCouldCallBackThroughIsLetGoAtTheJoin()
        {
            int before = Handles.Live;
            Recorder recorder = new Recorder("recorder", Options());

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                Assert.That(Handles.Live, Is.EqualTo(before + 1), "the component is held from the moment it is added");
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the first cycle");
                    kernel.RequestStop(0);
                    JoinWithin(kernel);
                    Assert.That(Handles.Live, Is.EqualTo(before),
                                "the join runs the free callback for every component");
                }
            }
            Assert.That(Handles.Live, Is.EqualTo(before));
        }

        // Once the join has returned, the C library itself holds nothing for the kernel's components. Asserted alone,
        // where no other assertion can fail first and hide it.
        [Test]
        [Timeout(60000)]
        [Repeat(ReleaseRuns)]
        public void TheLibraryItselfHoldsNothingOfOursAfterTheJoin()
        {
            Recorder recorder = new Recorder("recorder", Options());
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the first cycle");
                    kernel.RequestStop(0);
                    JoinWithin(kernel);
                    AssertNothingHeld(kernel.ReadCounts(), "after the join");
                }
            }
        }

        // The handle a hook is given is the one the configuration answered when the component was added. It is read
        // before the run, because afterwards it is the same field the hook wrote.
        [Test]
        [Timeout(60000)]
        public void TheHandleAHookIsGivenIsTheOneTheConfigurationAnswered()
        {
            Recorder recorder = new Recorder("recorder", Options());
            IntPtr answered;
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                answered = recorder.NativeHandle;
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the first cycle");
                    kernel.RequestStop(0);
                    JoinWithin(kernel);
                }
            }
            Assert.That(answered, Is.Not.EqualTo(IntPtr.Zero));
            Assert.That(recorder.HookHandle, Is.EqualTo(answered), "the hook is given the configuration's handle");
        }

        // A hook puts back the synchronization context its thread had when it leaves. The hook is entered directly,
        // since a test cannot set the context of the threads the kernel makes.
        [Test]
        [Timeout(60000)]
        public void AHookPutsTheThreadsOwnContextBackWhenItLeaves()
        {
            Recorder recorder = new Recorder("recorder", Options());
            SynchronizationContext mine = new SynchronizationContext();
            SynchronizationContext before = SynchronizationContext.Current;
            SynchronizationContext.SetSynchronizationContext(mine);
            try
            {
                Assert.That(recorder.EnterHook(IntPtr.Zero, HookKind.Preload), Is.EqualTo(Status.Ok));
                Assert.That(SynchronizationContext.Current, Is.SameAs(mine), "the thread's own context is put back");
                Assert.That(recorder.Hooks, Is.EqualTo(new[] { "preload" }), "the hook really ran");
            }
            finally
            {
                SynchronizationContext.SetSynchronizationContext(before);
            }
        }

        // An init that answers Delay is called again after the delay, until it answers Done.
        [Test]
        [Timeout(60000)]
        public void AnInitThatAsksForADelayIsCalledAgain()
        {
            Recorder recorder = new Recorder("recorder", Options())
            {
                DelaysBeforeDone = 2,
                RetryAfter = new Duration(1000000L)
            };
            RunToFirstCycle(Yaml, recorder, recorder.WaitForFirstCycle);

            int asked = 0;
            foreach (string hook in recorder.Hooks)
            {
                if (hook == "init")
                {
                    asked++;
                }
            }
            Assert.That(asked, Is.EqualTo(3), "two answers of Delay, then Done");
        }

        // A drain runs every queued continuation even when one of them throws, reports the throw, and empties the
        // queue whatever happened.
        [Test]
        [Timeout(60000)]
        public void ADrainRunsEveryContinuationEvenWhenOneOfThemThrows()
        {
            RunnerContext context = new RunnerContext();
            int ran = 0;
            context.Post(delegate { ran++; }, null);
            context.Post(delegate { throw new InvalidOperationException("this one fails"); }, null);
            context.Post(delegate { ran++; }, null);
            Assert.That(context.Pending, Is.EqualTo(3));

            AggregateException failed = Assert.Throws<AggregateException>(context.Drain);

            Assert.That(ran, Is.EqualTo(2), "the item after the failing one still ran");
            Assert.That(failed.InnerExceptions.Count, Is.EqualTo(1));
            Assert.That(context.Pending, Is.EqualTo(0), "the batch was taken whatever happened to it");
        }

        // Send from a thread that is not the runner's is refused, and its work is neither run nor queued.
        [Test]
        [Timeout(60000)]
        public void SendIsRefusedFromAThreadThatIsNotTheRunners()
        {
            RunnerContext context = new RunnerContext();
            bool ran = false;
            Assert.Throws<WrongThreadException>(delegate { context.Send(delegate { ran = true; }, null); });
            Assert.That(ran, Is.False, "refused, and not queued and reported as done");
        }

        // Send runs its work at once under a context over the same queue, and is refused under a runner's context with
        // a queue of its own.
        [Test]
        [Timeout(60000)]
        public void SendRunsUnderAContextOverTheSameQueueAndIsRefusedUnderAnotherQueuesContext()
        {
            RunnerContext context = new RunnerContext();
            SynchronizationContext before = SynchronizationContext.Current;
            int ran = 0;
            try
            {
                SynchronizationContext.SetSynchronizationContext(new RunnerContext(context));
                context.Send(delegate { ran++; }, null);
                Assert.That(ran, Is.EqualTo(1), "under a context over the same queue");

                SynchronizationContext.SetSynchronizationContext(new RunnerContext());
                Assert.Throws<WrongThreadException>(delegate { context.Send(delegate { ran++; }, null); });
                Assert.That(ran, Is.EqualTo(1), "refused under another queue's context, and not run");
            }
            finally
            {
                SynchronizationContext.SetSynchronizationContext(before);
            }
        }

        // A copy of the context, which .NET Framework and Mono take when they capture an execution context, posts to
        // the same queue.
        [Test]
        [Timeout(60000)]
        public void ACopyOfTheContextPostsToTheSameQueue()
        {
            RunnerContext context = new RunnerContext();

            context.CreateCopy().Post(delegate { }, null);

            Assert.That(context.Pending, Is.EqualTo(1), "the copy's post did not reach the queue");
        }

        // An await made under the context, whose task completes while a copy of it is current, does not resume inside
        // the completion: the code after it is queued.
        [Test]
        [Timeout(60000)]
        public void AnAwaitMadeUnderTheContextDoesNotResumeInlineUnderACopyOfIt()
        {
            RunnerContext context = new RunnerContext();
            TaskCompletionSource<bool> released = new TaskCompletionSource<bool>();
            bool resumed = false;
            SynchronizationContext before = SynchronizationContext.Current;
            try
            {
                SynchronizationContext.SetSynchronizationContext(context);
                Task waiting = Resume(released.Task, () => resumed = true);
                SynchronizationContext.SetSynchronizationContext(context.CreateCopy());

                released.SetResult(true);

                Assert.That(resumed, Is.False, "the code after the await ran inside the completion");
                Assert.That(context.Pending, Is.EqualTo(1), "the code after the await was not queued");
                Assert.That(waiting.IsCompleted, Is.False);
            }
            finally
            {
                SynchronizationContext.SetSynchronizationContext(before);
            }
        }

        // Closing the queue drops what waits in it and counts it, and a second close finds nothing. A post after the
        // close, through either context over the queue, is dropped, and only the first drop is told.
        [Test]
        [Timeout(60000)]
        public void ClosingTheQueueCountsWhatItDropsAndTellsTheFirstLaterDropOnce()
        {
            RunnerContext context = new RunnerContext();
            RunnerContext sibling = new RunnerContext(context);
            int told = 0;
            context.Dropped = () => told++;
            context.Post(delegate { }, null);
            sibling.Post(delegate { }, null);

            Assert.That(context.Close(), Is.EqualTo(2), "what waited, counted");
            Assert.That(context.Close(), Is.EqualTo(0), "a second close finds nothing");
            sibling.Post(delegate { }, null);
            context.Post(delegate { }, null);
            Assert.That(context.Pending, Is.EqualTo(0), "a post after the close was queued");
            Assert.That(told, Is.EqualTo(1));
        }

        // A post that the owner's check holds while the queue closes is dropped once the check lets it go: the closed
        // queue stays empty, and the drop is told.
        [Test]
        [Timeout(60000)]
        public void APostHeldByTheOwnersCheckWhileTheQueueClosesIsDropped()
        {
            RunnerContext context = new RunnerContext();
            ManualResetEventSlim atTheCheck = new ManualResetEventSlim(false);
            ManualResetEventSlim release = new ManualResetEventSlim(false);
            int told = 0;
            context.Accepts = () =>
            {
                atTheCheck.Set();
                return release.Wait(Patience);
            };
            context.Dropped = () => Interlocked.Increment(ref told);
            Task posting = Task.Run(() => context.Post(delegate { }, null));
            Assert.That(atTheCheck.Wait(Patience), Is.True, "the post never reached the check");

            context.Close();
            release.Set();

            Assert.That(posting.Wait(Patience), Is.True, "the post never returned");
            Assert.That(context.Pending, Is.EqualTo(0), "the post landed in the closed queue");
            Assert.That(Volatile.Read(ref told), Is.EqualTo(1));
        }

        private static async Task Resume(Task awaited, Action after)
        {
            await awaited;
            after();
        }
    }
}
