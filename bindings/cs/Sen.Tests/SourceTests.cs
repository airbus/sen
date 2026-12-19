// === SourceTests.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using NUnit.Framework;
using Sen.Impl;
using Sen.Interop;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // A source from the run context and a subscription opened on the bus its query names, against logmaster's
    // loggers: what opens, what the cycle advances, and what the runtime drops when the author forgets.
    [TestFixture]
    public sealed class SourceTests
    {
        private static readonly string Yaml = LogmasterConfigYaml("sen_cs_source", "source.wire");

        private static string StepsOf(Subscriber subscriber)
        {
            return string.Join(" | ", subscriber.Steps);
        }

        // A subscription opened on the bus its query names sees the producer's objects; a query that names no bus
        // and a second subscription over one handle are refused.
        [Test]
        [Timeout(120000)]
        public void ASubscriptionOpenedOnItsQuerysBusSeesTheProducersObjects()
        {
            Subscriber subscriber = new Subscriber("subscriber", AfterLogmaster());

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(subscriber);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(subscriber.WaitForSeen(Patience), Is.True, "never saw: " + StepsOf(subscriber));
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }
            Assert.Multiple(delegate
            {
                Assert.That(subscriber.Seen, Is.GreaterThan(0),
                            "no logger reached the rows the cycle advances: " + StepsOf(subscriber));
                Assert.That(subscriber.FromStar, Is.TypeOf<SenException>()
                                                   .With.Property("Kind").EqualTo(SenErrorKind.Refused)
                                                   .And.Message.Contains("FROM *"),
                            "a query naming no bus opens nothing: " + StepsOf(subscriber));
                Assert.That(subscriber.SecondOverOneHandle, Is.TypeOf<InvalidOperationException>()
                                                              .With.Message.Contains("carries one subscription"),
                            "two subscriptions over one handle would patch the same rows: " + StepsOf(subscriber));
            });
        }

        // A source and a subscription the author never disposed are released on the author's runner as the run ends,
        // the source is marked released, and the author's own disposals afterwards do nothing.
        [Test]
        [Timeout(120000)]
        [Repeat(ReleaseRuns)]
        public void WhatTheAuthorForgotIsDroppedOnTheirRunnerAndTheirLaterDisposalDoesNothing()
        {
            int before = Handles.Live;
            Subscriber subscriber = new Subscriber("subscriber", AfterLogmaster());
            Counts counts;
            IntPtr sourceAfterJoin;

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(subscriber);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(subscriber.WaitForSeen(Patience), Is.True, "never saw: " + StepsOf(subscriber));
                    Assert.That(subscriber.Seen, Is.GreaterThan(0), "nothing held, so nothing checked: "
                                                                    + StepsOf(subscriber));
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                    counts = kernel.ReadCounts();
                    sourceAfterJoin = subscriber.Source.NativeHandle;
                }
            }
            Assert.Multiple(delegate
            {
                AssertNothingHeld(counts, "the ordinary path");
                Assert.That(Handles.Live, Is.EqualTo(before), "the runtime's own handle count");
                Assert.That(subscriber.ReleasedAtStop, Is.EqualTo(2), "the source and the subscription");
                Assert.That(subscriber.ReleaseThread, Is.EqualTo(subscriber.RunnerThread),
                            "a component that ran to its end has its release on its own runner");
                Assert.That(sourceAfterJoin, Is.EqualTo(IntPtr.Zero), "the release marks a forgotten source released");
            });
            // Off the runner and after the kernel is gone, so neither may reach the C library. Unmarked, the source's
            // disposal would reach a freed record, so it is only tried once the marking has held.
            Assert.That(() => subscriber.Subscription.Dispose(), Throws.Nothing);
            if (sourceAfterJoin == IntPtr.Zero)
            {
                Assert.That(() => subscriber.Source.Dispose(), Throws.Nothing);
            }
        }

        // A failed component's source and subscription are released at the join, off its runner, and the join does
        // not throw for it.
        [Test]
        [Timeout(120000)]
        [Repeat(ReleaseRuns)]
        public void AFailedComponentsSourceAndSubscriptionAreDroppedAtTheJoin()
        {
            int before = Handles.Live;
            Subscriber subscriber = new Subscriber("subscriber", AfterLogmaster()) { FailAfterSeeing = true };
            Counts counts;
            IntPtr sourceAfterJoin;

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(subscriber);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(subscriber.WaitForSeen(Patience), Is.True, "never saw: " + StepsOf(subscriber));
                    Assert.That(subscriber.Seen, Is.GreaterThan(0), "nothing held, so nothing checked: "
                                                                    + StepsOf(subscriber));
                    // The join must not throw: the release drops both on the joining thread, where a disposal
                    // would be refused as the wrong thread.
                    Assert.That(JoinWithin(kernel), Is.EqualTo(1), "a component that failed stops the kernel with one");
                    counts = kernel.ReadCounts();
                    sourceAfterJoin = subscriber.Source.NativeHandle;
                }
            }
            Assert.Multiple(delegate
            {
                AssertNothingHeld(counts, "the failure path");
                Assert.That(Handles.Live, Is.EqualTo(before), "the runtime's own handle count");
                Assert.That(subscriber.ReleasedAtStop, Is.EqualTo(2), "the source and the subscription");
                Assert.That(subscriber.ReleaseThread, Is.Not.EqualTo(subscriber.RunnerThread),
                            "a failed component's release runs at the join");
                Assert.That(sourceAfterJoin, Is.EqualTo(IntPtr.Zero), "the release marks a forgotten source released");
            });
        }

        // A subscription disposed during the run is not advanced after it: the component runs on for its cycles after
        // the disposal and does not fail.
        [Test]
        [Timeout(120000)]
        public void ASubscriptionDisposedMidRunIsNotAdvancedAfter()
        {
            Subscriber subscriber = new Subscriber("subscriber", AfterLogmaster()) { DisposeAfterSeeing = true };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(subscriber);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(subscriber.WaitForDone(Patience), Is.True, "never finished: " + StepsOf(subscriber));
                    kernel.RequestStop(0);
                    // A disposed subscription still advanced throws in the cycle, and the component fails with one.
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0),
                                "the component failed after its disposal: " + StepsOf(subscriber));
                }
            }
            Assert.That(subscriber.CyclesRunAfterDisposal, Is.GreaterThanOrEqualTo(Subscriber.CyclesAfterDisposal),
                        "the cycles after the disposal: " + StepsOf(subscriber));
        }

        // A source disposed off its runner is refused and stays held; disposed on the runner it reaches the C library,
        // which then answers a second, direct release as already done.
        [Test]
        [Timeout(120000)]
        public void ASourceIsReleasedOnItsRunnerAndARefusalOffItLeavesItHeld()
        {
            Subscriber subscriber = new Subscriber("subscriber", AfterLogmaster());
            Exception offRunner = null;

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(subscriber);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(subscriber.WaitForSeen(Patience), Is.True, "never saw: " + StepsOf(subscriber));
                    try
                    {
                        subscriber.Source.Dispose();
                    }
                    catch (Exception refused)
                    {
                        offRunner = refused;
                    }
                    subscriber.DisposeSourceOnRunner();
                    Assert.That(subscriber.WaitForDone(Patience), Is.True, "never disposed: " + StepsOf(subscriber));
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }
            Assert.Multiple(delegate
            {
                Assert.That(offRunner, Is.TypeOf<WrongThreadException>(), "a source is released on its runner");
                Assert.That(subscriber.RunnerDisposal, Is.Null, "the runner's own disposal");
                // Already released is what shows the runner's disposal reached the C library after the refusal.
                Assert.That(subscriber.ReleasedAgain, Is.EqualTo(Status.State),
                            "the runner's disposal did not reach the C library: " + StepsOf(subscriber));
            });
        }

        // Work posted from a cycle runs in the next cycle's drain and reads the rows that cycle's hook reads, including
        // in the cycle where a new logger's row arrives.
        [Test]
        [Timeout(120000)]
        public void AContinuationReadsTheRowsItsCycleWillRead()
        {
            Subscriber subscriber = new Subscriber("subscriber", AfterLogmaster()) { WatchTheDrain = true };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(subscriber);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(subscriber.WaitForDone(Patience), Is.True, "never finished: " + StepsOf(subscriber));
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }
            Dictionary<int, int> hook = subscriber.HookCounts;
            Dictionary<int, int> drain = subscriber.DrainCounts;
            string compared = string.Empty;
            bool changed = false;
            int mismatches = 0;
            foreach (KeyValuePair<int, int> cycle in hook)
            {
                int drained;
                if (!drain.TryGetValue(cycle.Key, out drained))
                {
                    continue;
                }
                compared += " " + cycle.Key + ":" + drained + "/" + cycle.Value;
                int earlier;
                changed |= hook.TryGetValue(cycle.Key - 1, out earlier) && earlier != cycle.Value;
                mismatches += drained == cycle.Value ? 0 : 1;
            }
            Assert.Multiple(delegate
            {
                Assert.That(changed, Is.True, "no cycle's rows changed, so the order was never tested:" + compared
                                              + " (" + StepsOf(subscriber) + ")");
                Assert.That(mismatches, Is.EqualTo(0),
                            "a continuation read rows older than its cycle's hook (cycle:drain/hook):" + compared);
            });
        }

        // Each refusal of a source or a subscription raises the exception and kind the runtime documents, on the
        // runner, off it, after the run and once the kernel is gone.
        [Test]
        [Timeout(120000)]
        public void EachRefusalRaisesWhatTheRuntimePromises()
        {
            Subscriber subscriber = new Subscriber("subscriber", AfterLogmaster()) { ProbeRefusals = true };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(subscriber);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(subscriber.WaitForSeen(Patience), Is.True, "never saw: " + StepsOf(subscriber));
                    RunContext context = subscriber.Context;
                    subscriber.Record("take off the runner", () => context.Source(LoggerFinder.Bus));
                    subscriber.Record("open off the runner", () => SubscriptionHandle.Open(
                        context, LoggerFinder.Query, LoggerFinder.LoggerClass, null));
                    Source source = subscriber.Source;
                    subscriber.Record("add no object", () => { source.Add((NativeObject)null); return null; });
                    subscriber.Record("remove no object", () => { source.Remove((NativeObject)null); return null; });
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
                subscriber.Record("take once the kernel is gone",
                                  () => subscriber.Context.Source(LoggerFinder.Bus));
            }
            Dictionary<string, Exception> thrown = subscriber.Refusals;
            Assert.Multiple(delegate
            {
                AssertKind(thrown, "unknown class", SenErrorKind.Refused);
                AssertKind(thrown, "class not selected", SenErrorKind.Refused);
                AssertKind(thrown, "malformed query", SenErrorKind.Internal);
                AssertKind(thrown, "malformed address", SenErrorKind.Refused);
                AssertKind(thrown, "open after the run", SenErrorKind.Detached);
                AssertKind(thrown, "take after the run", SenErrorKind.Detached);
                AssertKind(thrown, "take once the kernel is gone", SenErrorKind.State);
                Assert.That(Probed(thrown, "take off the runner"), Is.TypeOf<WrongThreadException>(),
                            "take off the runner");
                Assert.That(Probed(thrown, "open off the runner"), Is.TypeOf<WrongThreadException>(),
                            "open off the runner");
                // A null object is named by the overload's own parameter, before any thread or state is looked at.
                Assert.That(Probed(thrown, "add no object"), Is.TypeOf<ArgumentNullException>()
                                                                 .With.Property("ParamName").EqualTo("obj"), "add no object");
                Assert.That(Probed(thrown, "remove no object"), Is.TypeOf<ArgumentNullException>()
                                                                    .With.Property("ParamName").EqualTo("obj"), "remove no object");
                Assert.That(thrown.ContainsKey("second disposal") && thrown["second disposal"] == null, Is.True,
                            "a second disposal of a source does nothing: " + Probed(thrown, "second disposal"));
            });
        }

        private static Exception Probed(Dictionary<string, Exception> thrown, string probe)
        {
            Exception e;
            return thrown.TryGetValue(probe, out e) ? e : new InvalidOperationException("the probe never ran");
        }

        private static void AssertKind(Dictionary<string, Exception> thrown, string probe, SenErrorKind kind)
        {
            Assert.That(Probed(thrown, probe), Is.InstanceOf<SenException>().With.Property("Kind").EqualTo(kind),
                        probe);
        }
    }
}
