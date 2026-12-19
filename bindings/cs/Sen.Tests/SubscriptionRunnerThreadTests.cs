// === SubscriptionRunnerThreadTests.cs ================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using NUnit.Framework;
using Sen.Impl;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // A subscription owned by a component is read on the component's runner, not on the thread that built it. Built
    // here on the test's thread: the one arrangement where those two threads differ.
    [TestFixture]
    public sealed class SubscriptionRunnerThreadTests
    {
        private static readonly string Yaml = ConfigYaml("sen_cs_tests");

        // A subscription built on the test's thread before the run and owned by a component is read on the runner and
        // refused on the thread that built it.
        [Test]
        [Timeout(60000)]
        public void AnOwnedSubscriptionIsReadOnTheRunnerAndRefusedOnTheThreadThatBuiltIt()
        {
            using (StoreFixture store = new StoreFixture(1234U, 8U, 8192U, TestClass.Columns()))
            {
                SubscriptionRunner runner = new SubscriptionRunner("runner", Options());
                // Built here, on the test's thread, and owned by the component: the arrangement the rule is about.
                TestSubscription sub = new TestSubscription(new SubscriptionHandle(store, runner));
                runner.Subscription = sub;

                using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
                {
                    config.Add(runner);
                    using (Kernel kernel = Kernel.Create(config))
                    {
                        kernel.Start();
                        Assert.That(runner.WaitForRead(Patience), Is.True, "waiting for the cycle's read");
                        kernel.RequestStop(0);
                        JoinWithin(kernel);
                    }
                }

                Assert.Multiple(() =>
                {
                    // The runner's read is allowed, and the count is the empty store's own zero.
                    Assert.That(runner.Failure, Is.Null, "the runner's own read must not be refused");
                    Assert.That(runner.CountOnRunner, Is.EqualTo(0), "the empty store's count, read on the runner");

                    // The thread that built it is refused.
                    Assert.That(runner.Runner, Is.Not.EqualTo(Environment.CurrentManagedThreadId),
                        "the runner and the test's thread must differ, or this test proves nothing");
                    // One constraint, not a Throws whose result is then dereferenced: when nothing throws that
                    // result is null, and the NullReferenceException ends the block before any reason is printed.
                    Assert.That(() => { int unused = sub.Count; },
                        Throws.TypeOf<WrongThreadException>()
                            .With.Message.Contains("its component's runner")
                            .And.Message.Contains("the runner is " + runner.Runner));
                });

                // Nothing disposes the subscription, and that is the rule working: an owned one is disposed on
                // its runner, and this thread is not it. A real one is opened and disposed inside hooks.
            }
        }

        // A subscription owned by a component and built off its runner once the run has started is refused, since it
        // would join the list the runner walks each cycle from a second thread.
        [Test]
        [Timeout(60000)]
        public void AnOwnedSubscriptionBuiltOffTheRunnerOnceTheRunHasStartedIsRefused()
        {
            using (StoreFixture store = new StoreFixture(1234U, 8U, 8192U, TestClass.Columns()))
            {
                SubscriptionRunner runner = new SubscriptionRunner("runner", Options());
                Exception built = null;

                using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
                {
                    config.Add(runner);
                    using (Kernel kernel = Kernel.Create(config))
                    {
                        kernel.Start();
                        Assert.That(SpinWait.SpinUntil(() => runner.RunnerThread != 0, Patience), Is.True,
                                    "the run did not start within " + Patience);
                        try
                        {
                            GC.KeepAlive(new TestSubscription(new SubscriptionHandle(store, runner)));
                        }
                        catch (Exception e)
                        {
                            built = e;
                        }
                        kernel.RequestStop(0);
                        JoinWithin(kernel);
                    }
                }

                Assert.That(built, Is.TypeOf<WrongThreadException>()
                                     .With.Message.Contains("built on its component's runner"),
                            "an owned subscription built off the runner once the run has started");
            }
        }
    }
}
