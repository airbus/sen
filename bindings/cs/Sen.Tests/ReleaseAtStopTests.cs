// === ReleaseAtStopTests.cs ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using NUnit.Framework;
using Sen.Interop;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // What an author forgets to dispose, released by the runtime when the component stops, checked by the C library's
    // own counts. A real registration on a real object: one of logmaster's Loggers.
    [TestFixture]
    public sealed class ReleaseAtStopTests
    {
        private static readonly string Yaml = LogmasterConfigYaml("sen_cs_release", "release.wire");

        // A registration the author never disposed is released on the author's runner when the component stops, and
        // neither the C library nor the runtime holds anything after the join.
        [Test]
        [Timeout(120000)]
        [Repeat(ReleaseRuns)]
        public void ARegistrationTheAuthorNeverDisposedIsReleasedWhenTheComponentStops()
        {
            int before = Handles.Live;
            Forgetter forgetter = new Forgetter("forgetter", AfterLogmaster());
            Counts counts;

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(forgetter);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(forgetter.WaitForRegistration(Patience), Is.True,
                                "never registered: " + string.Join(" | ", forgetter.Steps));
                    Assert.That(forgetter.GaveUp, Is.False,
                                "no object to register on, so there is nothing to leak and nothing checked: "
                                + string.Join(" | ", forgetter.Steps));
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                    counts = kernel.ReadCounts();
                }
            }
            // In one block, so a fault that moves one count is reported beside the others and does not hide them.
            Assert.Multiple(delegate
            {
                AssertNothingHeld(counts, "the ordinary path");
                Assert.That(Handles.Live, Is.EqualTo(before),
                            "the runtime's own handle count agrees with the C library's");
                Assert.That(forgetter.ReleaseThread, Is.EqualTo(forgetter.RunnerThread),
                            "a component that ran to its end has its release on its own runner, not at the join");
            });
        }

        // The registration a failed component forgot is released at the join, and nothing is held after it.
        [Test]
        [Timeout(120000)]
        [Repeat(ReleaseRuns)]
        public void AFailedComponentsForgottenRegistrationIsReleasedAtTheJoin()
        {
            int before = Handles.Live;
            Forgetter forgetter = new Forgetter("forgetter", AfterLogmaster()) { FailAfterRegistering = true };
            Counts counts;

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(forgetter);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(forgetter.WaitForRegistration(Patience), Is.True,
                                "never registered: " + string.Join(" | ", forgetter.Steps));
                    Assert.That(forgetter.GaveUp, Is.False,
                                "no object to register on, so there is nothing to leak and nothing checked: "
                                + string.Join(" | ", forgetter.Steps));
                    Assert.That(JoinWithin(kernel), Is.EqualTo(1),
                                "a component that failed stops the kernel with one");
                    counts = kernel.ReadCounts();
                }
            }
            Assert.Multiple(delegate
            {
                AssertNothingHeld(counts, "the failure path");
                Assert.That(Handles.Live, Is.EqualTo(before),
                            "the runtime's own handle count agrees with the C library's");
            });
        }

        // A program that reads Stopped and never calls Join still finds nothing held: the release runs before it ends.
        [Test]
        [Timeout(120000)]
        [Repeat(ReleaseRuns)]
        public void StoppedEndsAfterTheReleaseHasRunWhatAFailedComponentHeld()
        {
            int before = Handles.Live;
            Forgetter forgetter = new Forgetter("forgetter", AfterLogmaster()) { FailAfterRegistering = true };
            Counts counts;
            int exitCode;

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(forgetter);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(forgetter.WaitForRegistration(Patience), Is.True,
                                "never registered: " + string.Join(" | ", forgetter.Steps));
                    Assert.That(forgetter.GaveUp, Is.False,
                                "no object to register on, so there is nothing to leak and nothing checked: "
                                + string.Join(" | ", forgetter.Steps));
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True,
                                "the failed component did not stop the kernel");
                    exitCode = kernel.Stopped.Result;
                    counts = kernel.ReadCounts();
                }
            }
            Assert.Multiple(delegate
            {
                Assert.That(exitCode, Is.EqualTo(1));
                AssertNothingHeld(counts, "read once Stopped had ended, no Join called");
                Assert.That(Handles.Live, Is.EqualTo(before),
                            "the runtime's own handle count agrees with the C library's");
            });
        }

        // An author who disposes their own registration leaves the runtime's release nothing to release, and one who
        // forgets in the same kernel has theirs released. Both end with nothing held, so the C library's counts alone
        // cannot tell them apart: what the release released is read per component.
        [Test]
        [Timeout(120000)]
        [Repeat(ReleaseRuns)]
        public void AnAuthorWhoDisposesTheirOwnLeavesTheReleaseNothingToDo()
        {
            Forgetter remembers = new Forgetter("remembers", AfterLogmaster()) { DisposeAtRunEnded = true };
            Forgetter forgets = new Forgetter("forgets", AfterLogmaster());

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(remembers);
                config.Add(forgets);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(remembers.WaitForRegistration(Patience), Is.True,
                                "remembers never registered: " + string.Join(" | ", remembers.Steps));
                    Assert.That(forgets.WaitForRegistration(Patience), Is.True,
                                "forgets never registered: " + string.Join(" | ", forgets.Steps));
                    Assert.That(remembers.GaveUp || forgets.GaveUp, Is.False,
                                "one of them found no object, so the release had nothing to do either way");
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));

                    AssertNothingHeld(kernel.ReadCounts(), "both authors");
                }
            }
            Assert.That(remembers.ReleasedAtStop, Is.EqualTo(0),
                        "the author's own OnRunEnded released it, so the release found nothing: " + string.Join(" | ", remembers.Steps));
            Assert.That(forgets.ReleasedAtStop, Is.EqualTo(1),
                        "the author forgot, so the release released it: " + string.Join(" | ", forgets.Steps));
        }

        // A throw from the author's own OnRunEnded does not stop the release that follows it, which still runs on the
        // author's runner: an author whose clean-up throws is the one most likely to have left something behind.
        [Test]
        [Timeout(120000)]
        [Repeat(ReleaseRuns)]
        public void AThrowFromTheAuthorsOwnRunEndedDoesNotStopTheReleaseThatFollowsIt()
        {
            int before = Handles.Live;
            Forgetter forgetter = new Forgetter("forgetter", AfterLogmaster()) { ThrowAtRunEnded = true };
            Counts counts;

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(forgetter);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(forgetter.WaitForRegistration(Patience), Is.True,
                                "never registered: " + string.Join(" | ", forgetter.Steps));
                    Assert.That(forgetter.GaveUp, Is.False,
                                "no object to register on, so there is nothing to leak and nothing checked: "
                                + string.Join(" | ", forgetter.Steps));
                    kernel.RequestStop(0);
                    JoinWithin(kernel);
                    counts = kernel.ReadCounts();
                }
            }
            Assert.Multiple(delegate
            {
                AssertNothingHeld(counts, "the author's hook threw");
                Assert.That(Handles.Live, Is.EqualTo(before),
                            "the runtime's own handle count agrees with the C library's");
                Assert.That(forgetter.ReleasedAtStop, Is.EqualTo(1),
                            "the author threw before disposing, so the release released it: "
                            + string.Join(" | ", forgetter.Steps));
                Assert.That(forgetter.ReleaseThread, Is.EqualTo(forgetter.RunnerThread),
                            "and it still ran on the author's runner, not at the join");
            });
        }

        // A kernel whose join is refused, as a kernel never started is, runs no release at its disposal: the release
        // frees what a stopped component held without the author's thread rule, and a refused join stopped nothing.
        [Test]
        [Timeout(60000)]
        public void AKernelWhoseJoinWasRefusedRunsNoReleaseAtItsDisposal()
        {
            Forgetter forgetter = new Forgetter("forgetter", AfterLogmaster());
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(forgetter);
                using (Kernel kernel = Kernel.Create(config))
                {
                    // No Start, so the join is refused and nothing of this component ever ran.
                }
            }
            Assert.That(forgetter.ReleaseThread, Is.EqualTo(0),
                        "the join was refused, so the components are still the library's and the release stays off");
            Assert.That(forgetter.ReleasedAtStop, Is.EqualTo(0));
        }

        // A failed component reaches none of its later managed hooks, which is what lets the runtime release what it
        // held at the join, off its runner.
        [Test]
        [Timeout(120000)]
        public void AFailedComponentReachesNoManagedHookAfterTheFailure()
        {
            Forgetter forgetter = new Forgetter("forgetter", AfterLogmaster()) { FailAfterRegistering = true };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(forgetter);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(forgetter.WaitForRegistration(Patience), Is.True,
                                "never registered: " + string.Join(" | ", forgetter.Steps));
                    Assert.That(forgetter.GaveUp, Is.False,
                                "no object to register on, so there is nothing to leak and nothing checked: "
                                + string.Join(" | ", forgetter.Steps));
                    JoinWithin(kernel);
                }
            }

            string all = string.Join(" | ", forgetter.Steps);
            Assert.That(forgetter.Steps, Does.Not.Contain("run_ended"), all);
            Assert.That(forgetter.Steps, Does.Not.Contain("unload"), all);
            Assert.That(forgetter.Steps, Does.Not.Contain("post_unload_cleanup"), all);
        }
    }
}
