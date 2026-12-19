// === KernelDisposalTests.cs ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using NUnit.Framework;
using Sen.Interop;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // Ending the kernel from inside one of the author's own hooks. The library refuses on both threads a hook
    // is entered on, so the runtime refuses first and leaves the kernel exactly as it was. The mark a hook sets is
    // per thread, and NUnit runs a fixture's tests on one thread, so a test that reads it runs on a thread of its own.
    [TestFixture]
    public sealed class KernelDisposalTests
    {
        private static readonly string Yaml = ConfigYaml("sen_cs_disposal");

        // A kernel disposed from a component's cycle is refused as a wrong thread: the runner goes on turning, no stop
        // is asked, the kernel stays readable, and once it is disposed from the test the next kernel can be taken.
        [Test]
        [Timeout(120000)]
        public void AKernelDisposedFromACycleIsRefusedAndNothingOfItMoves()
        {
            Disposer disposer = new Disposer("disposer", Options()) { From = Disposer.Route.Cycle };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(disposer);
                using (Kernel kernel = Kernel.Create(config))
                {
                    disposer.Keep(kernel);
                    kernel.Start();
                    Assert.That(disposer.WaitForAttempt(Patience), Is.True, "the cycle never tried to dispose");
                    Assert.That(disposer.WaitForCycleAfterAttempt(Patience), Is.True,
                                "the runner stopped turning after the refusal");

                    Assert.Multiple(delegate
                    {
                        Assert.That(disposer.Attempts, Is.EqualTo(1), "one attempt is what is checked");
                        Assert.That(disposer.Caught, Is.InstanceOf<WrongThreadException>(),
                                    "a disposal from the runner is refused as a thread mistake, not as a state one");
                        // The stop is the one thing a refused disposal could still have done: it is asked for
                        // before the join, so a guard that fires late leaves the kernel stopping.
                        Assert.That(disposer.StopSeenAfterAttempt, Is.False,
                                    "the refused disposal asked the kernel to stop");
                        // The handle is still good and the object is not disposed, which is the rest of "nothing
                        // moves": a Kernel that had been through Dispose would throw ObjectDisposedException here.
                        Assert.That(kernel.ReadCounts().Size, Is.GreaterThan(0U),
                                    "the kernel is still readable, so the refused disposal released nothing");
                    });

                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }

            // The refusal left the slot taken, and the disposal that was allowed to run freed it.
            AssertNoKernelIsAlive("after the refused disposal and the one that ran");
        }

        // A kernel disposed from a load hook is refused as a wrong thread, and an author who catches the refusal lets
        // the start complete. Load runs on the C library's own thread, the one a join waits for, so without the
        // refusal this disposal would wait for itself.
        [Test]
        [Timeout(120000)]
        public void AKernelDisposedFromALoadHookIsRefusedAndCatchingItLetsTheStartComplete()
        {
            Disposer disposer = new Disposer("disposer", Options()) { From = Disposer.Route.Load };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(disposer);
                using (Kernel kernel = Kernel.Create(config))
                {
                    disposer.Keep(kernel);
                    kernel.Start();

                    Assert.Multiple(delegate
                    {
                        Assert.That(disposer.Attempts, Is.EqualTo(1), "the load hook never tried");
                        Assert.That(disposer.Caught, Is.InstanceOf<WrongThreadException>(),
                                    "a disposal from the kernel's own thread is refused as a thread mistake");
                        Assert.That(kernel.ReadCounts().Size, Is.GreaterThan(0U),
                                    "the kernel came up and is still readable");
                    });

                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }
        }

        // A join asked from a component's cycle is refused as a wrong thread, not as a state.
        [Test]
        [Timeout(120000)]
        public void AJoinFromACycleIsARefusedThreadAndNotARefusedState()
        {
            Disposer disposer = new Disposer("joiner", Options())
                                {
                                    From = Disposer.Route.Cycle, Which = Disposer.Entry.Join
                                };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(disposer);
                using (Kernel kernel = Kernel.Create(config))
                {
                    disposer.Keep(kernel);
                    kernel.Start();
                    Assert.That(disposer.WaitForAttempt(Patience), Is.True, "the cycle never tried to join");
                    Assert.That(disposer.Caught, Is.InstanceOf<WrongThreadException>(),
                                "the library said wrong thread and the runtime said state: " + disposer.Caught);

                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }
        }

        // A refused disposal leaves the kernel undisposed, so a second disposal from the same hook is refused again.
        [Test]
        [Timeout(120000)]
        public void ASecondRefusedDisposalThrowsAgain()
        {
            Disposer disposer = new Disposer("twice", Options())
                                {
                                    From = Disposer.Route.Cycle, Twice = true
                                };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(disposer);
                using (Kernel kernel = Kernel.Create(config))
                {
                    disposer.Keep(kernel);
                    kernel.Start();
                    Assert.That(disposer.WaitForAttempt(Patience), Is.True, "the cycle never tried to dispose");
                    Assert.Multiple(delegate
                    {
                        Assert.That(disposer.Caught, Is.InstanceOf<WrongThreadException>(),
                                    "the first refusal: " + disposer.Caught);
                        Assert.That(disposer.CaughtAgain, Is.InstanceOf<WrongThreadException>(),
                                    "the second call was served or answered otherwise: " + disposer.CaughtAgain);
                    });

                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }
        }

        // A start asked from a component's cycle is refused as a wrong thread, not as a state the caller could correct.
        [Test]
        [Timeout(120000)]
        public void AStartFromACycleIsARefusedThread()
        {
            AnEntryFromACycleIsARefusedThread(Disposer.Entry.Start);
        }

        private static void AnEntryFromACycleIsARefusedThread(Disposer.Entry which)
        {
            Disposer disposer = new Disposer("reacher", Options())
                                {
                                    From = Disposer.Route.Cycle, Which = which
                                };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(disposer);
                using (Kernel kernel = Kernel.Create(config))
                {
                    disposer.Keep(kernel);
                    kernel.Start();
                    Assert.That(disposer.WaitForAttempt(Patience), Is.True, "the cycle never reached " + which);
                    Assert.That(disposer.Caught, Is.InstanceOf<WrongThreadException>(),
                                which + " from a runner did not read as a thread mistake: " + disposer.Caught);

                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }
        }

        // A refused disposal that the author lets escape a load hook fails the start, as any throw from that hook does.
        [Test]
        [Timeout(120000)]
        public void AnUncaughtRefusalFromALoadHookFailsTheStart()
        {
            Disposer disposer = new Disposer("escaper", Options())
                                {
                                    From = Disposer.Route.Load, LetItEscape = true
                                };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(disposer);
                using (Kernel kernel = Kernel.Create(config))
                {
                    disposer.Keep(kernel);
                    // Before the run, so the failure is not a stop: the kernel is still being configured and the
                    // library carries it out as the start's own failure.
                    Exception thrown = Assert.Catch(delegate { kernel.Start(); });

                    Assert.Multiple(delegate
                    {
                        Assert.That(thrown, Is.InstanceOf<SenException>(),
                                    "the start failed as " + thrown.GetType().Name + ": " + thrown.Message);
                        Assert.That(disposer.Attempts, Is.EqualTo(1), "the load hook never tried");
                        Assert.That(disposer.Caught, Is.InstanceOf<WrongThreadException>(),
                                    "the disposal was refused for something other than the thread");
                    });
                }
            }
        }

        // A refused disposal that the author lets escape a cycle fails the component, which stops the kernel with exit
        // code 1 without anyone asking for the stop.
        [Test]
        [Timeout(120000)]
        public void AnUncaughtRefusalFromACycleStopsTheKernelWithExitCodeOne()
        {
            Disposer disposer = new Disposer("escaper", Options())
                                {
                                    From = Disposer.Route.Cycle, LetItEscape = true
                                };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(disposer);
                using (Kernel kernel = Kernel.Create(config))
                {
                    disposer.Keep(kernel);
                    kernel.Start();
                    Assert.That(disposer.WaitForAttempt(Patience), Is.True, "the cycle never tried to dispose");
                    Assert.That(disposer.Caught, Is.InstanceOf<WrongThreadException>(),
                                "the disposal was refused for something other than the thread");
                    // Nobody asks for this stop: the component failed, and on a runner that is what failing
                    // does. No RequestStop of the test's own stands between the throw and the exit code.
                    Assert.That(JoinWithin(kernel), Is.EqualTo(1),
                                "the uncaught refusal did not stop the kernel with the failure's exit code");
                }
            }
        }

        // An event delivery, which runs the author's code with no hook around it, runs marked as a hook, so a Dispose
        // from an event handler is refused, and the mark ends with the delivery. Driven through the C library's own
        // function pointer.
        [Test]
        [Timeout(60000)]
        public void ADeliveryRunsMarkedAsAHookAndStopsBeingAfterwards()
        {
            bool insideDuringDelivery = false;
            OnItsOwnThread("the delivery", delegate
            {
                RegistrationRecord record = new RegistrationRecord();
                record.Deliver = delegate(byte[] payload, EventInfo info)
                {
                    insideDuringDelivery = HookThread.Inside;
                };

                IntPtr user = Handles.Hold(record);
                try
                {
                    Registrations.EventFn raise =
                      Marshal.GetDelegateForFunctionPointer<Registrations.EventFn>(Registrations.Event);
                    Assert.That(HookThread.Inside, Is.False, "the marker was set before the delivery ran");
                    raise(user, IntPtr.Zero, IntPtr.Zero, UIntPtr.Zero, 0L);

                    Assert.Multiple(delegate
                    {
                        Assert.That(insideDuringDelivery, Is.True,
                                    "the delivery ran unmarked, so a Dispose from an event handler is let through");
                        Assert.That(HookThread.Inside, Is.False, "the marker outlived the delivery");
                    });
                }
                finally
                {
                    Handles.Release(user);
                }
            });
        }

        // A call's completion runs marked as a hook, so a Dispose from a continuation is refused, and the mark ends
        // with the completion. Driven through the C library's own function pointer.
        [Test]
        [Timeout(60000)]
        public void ACallCompletionRunsMarkedAsAHookAndStopsBeingAfterwards()
        {
            bool insideDuringCompletion = false;
            OnItsOwnThread("the completion", delegate
            {
                CallRecord<int> record = new CallRecord<int>(delegate(byte[] payload)
                {
                    insideDuringCompletion = HookThread.Inside;
                    return 1;
                });

                IntPtr user = Handles.Hold(record);
                try
                {
                    Calls.DoneFn done = Marshal.GetDelegateForFunctionPointer<Calls.DoneFn>(Calls.Done);
                    Assert.That(HookThread.Inside, Is.False, "the marker was set before the completion ran");
                    done(user, IntPtr.Zero, (int)CallOutcome.Ok, IntPtr.Zero, UIntPtr.Zero, IntPtr.Zero);

                    Assert.Multiple(delegate
                    {
                        Assert.That(insideDuringCompletion, Is.True,
                                    "the completion ran unmarked, so a Dispose from a continuation is let through");
                        Assert.That(HookThread.Inside, Is.False, "the marker outlived the completion");
                        Assert.That(record.Task.Status, Is.EqualTo(TaskStatus.RanToCompletion),
                                    "the completion never settled the task, so it reached no author code");
                    });
                }
                finally
                {
                    Handles.Release(user);
                }
            });
        }

        // The runtime's mark that a hook is running is set inside a hook and cleared when it leaves.
        [Test]
        [Timeout(120000)]
        public void TheRuntimeKnowsItIsInsideAHookAndStopsKnowingAfterwards()
        {
            OnItsOwnThread("the hook", delegate
            {
                Disposer probe = new Disposer("marked", Options());

                Assert.That(HookThread.Inside, Is.False, "the marker was set before any hook ran");
                Assert.That(probe.EnterHook(IntPtr.Zero, HookKind.Load), Is.EqualTo(Status.Ok));
                Assert.Multiple(delegate
                {
                    Assert.That(probe.InsideDuringHook, Is.True, "the hook ran and the marker was not set");
                    Assert.That(HookThread.Inside, Is.False, "the marker outlived the hook on this thread");
                });
            });
        }
    }
}
