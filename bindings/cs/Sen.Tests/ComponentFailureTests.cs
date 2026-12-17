// === ComponentFailureTests.cs ========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using NUnit.Framework;
using Sen.Interop;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // What a component that throws, or that the configuration refuses, does to its kernel, and what disposing a kernel
    // in each state frees.
    [TestFixture]
    public sealed class ComponentFailureTests
    {
        private static readonly string Yaml = ConfigYaml("sen_cs_tests");

        // A throw from a start-up hook fails the start with a SenException(Internal) carrying the exception as its
        // inner one, and the kernel is still joined, with exit code 1, and disposed, which lets the component go.
        [Test]
        [Timeout(60000)]
        [Repeat(ReleaseRuns)]
        public void AThrowFromAStartUpHookFailsTheStartWithItsMessage()
        {
            int before = Handles.Live;
            Recorder recorder = new Recorder("thrower", Options()) { ThrowFrom = "load" };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                using (Kernel kernel = Kernel.Create(config))
                {
                    SenException failure = Assert.Throws<SenException>(kernel.Start);
                    Assert.That(failure.Message, Does.Contain("the load hook failed on purpose"));
                    Assert.That(failure.Message, Does.Contain("InvalidOperationException"),
                                "the exception's own kind reaches the message");
                    Assert.That(failure.Kind, Is.EqualTo(SenErrorKind.Internal), "an error Sen raised for the component");
                    Assert.That(failure.InnerException, Is.TypeOf<InvalidOperationException>(),
                                "the exception itself, with its stack, is the inner exception");
                    Assert.That(failure.InnerException.Message, Is.EqualTo("the load hook failed on purpose"));

                    // A kernel whose start threw is still ours to join and to dispose, and that is what frees
                    // the one-kernel slot for the next. A failed start answers 1, as Kernel.Stopped says.
                    Assert.That(JoinWithin(kernel), Is.EqualTo(1), "the join of a start that failed");
                }
            }
            Assert.That(Handles.Live, Is.EqualTo(before), "a failed start still lets the component go");
        }

        // A throw from the cycle hook stops the kernel with exit code 1, and nothing of the component is held after
        // the join, by the runtime or by the C library.
        [Test]
        [Timeout(60000)]
        [Repeat(ReleaseRuns)]
        public void AThrowFromTheCycleHookStopsTheKernelAndNothingIsHeldAfter()
        {
            int before = Handles.Live;
            Recorder recorder = new Recorder("thrower", Options()) { ThrowFrom = "cycle" };

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the cycle that throws");
                    Assert.That(JoinWithin(kernel), Is.EqualTo(1), "a component that failed stops the kernel with one");
                    Assert.That(Handles.Live, Is.EqualTo(before));
                    AssertNothingHeld(kernel.ReadCounts(), "after a component failed");
                }
            }
        }

        // A component that failed in its cycle sees none of its later hooks: neither OnRunEnded nor OnUnload.
        [Test]
        [Timeout(60000)]
        public void AComponentThatFailedSeesNoneOfItsLaterHooks()
        {
            Recorder recorder = new Recorder("thrower", Options()) { ThrowFrom = "cycle" };
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the cycle that throws");
                    JoinWithin(kernel);
                }
            }
            Assert.That(recorder.Hooks, Does.Not.Contain("run_ended"));
            Assert.That(recorder.Hooks, Does.Not.Contain("unload"));
            Assert.That(recorder.Hooks, Does.Contain("cycle"));
        }

        // A component in group 0 is refused when it is added, with Sen's message, which names the zero.
        [Test]
        [Timeout(60000)]
        public void GroupZeroIsRefusedAndTheMessageIsSens()
        {
            Recorder recorder = new Recorder("zero", new ComponentOptions { Group = 0U, CycleTime = ShortCycle });
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                SenException failure = Assert.Throws<SenException>(delegate { config.Add(recorder); });
                Assert.That(failure.Message, Does.Contain("zero"));
            }
        }

        // A component with a negative cycle time is refused when it is added.
        [Test]
        [Timeout(60000)]
        public void AComponentIsRefusedANegativeCycle()
        {
            Recorder recorder = new Recorder("below_zero", new ComponentOptions { CycleTime = new Duration(-1L) });
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                Assert.Throws<SenException>(delegate { config.Add(recorder); });
            }
        }

        // A component whose OnRunStarting throws is marked as failed and still comes up, so Start returns.
        [Test]
        [Timeout(60000)]
        public void AThrowFromRunStartingFailsTheComponentAfterTheStartReturned()
        {
            Recorder recorder = new Recorder("thrower", Options()) { ThrowFrom = "run_starting" };
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                using (Kernel kernel = Kernel.Create(config))
                {
                    Assert.DoesNotThrow(kernel.Start);
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True, "the failed component did not stop the kernel");
                    Assert.That(kernel.Stopped.Result, Is.EqualTo(1));
                }
            }
        }

        // A throw from OnRunEnded leaves the exit code the stop was asked with.
        [Test]
        [Timeout(60000)]
        public void AThrowFromRunEndedLeavesTheExitCode()
        {
            Recorder recorder = new Recorder("thrower", Options()) { ThrowFrom = "run_ended" };
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    kernel.RequestStop(0);
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True);
                    Assert.That(kernel.Stopped.Result, Is.EqualTo(0));
                    Assert.That(recorder.Hooks, Does.Contain("run_ended"), "the hook that threw was reached");
                }
            }
        }

        // A component with an empty or null name is refused by its constructor, before the C library sees it.
        [Test]
        [Timeout(60000)]
        public void AComponentWithNoNameIsRefusedBeforeTheLibrarySeesIt()
        {
            Assert.Throws<ArgumentException>(delegate { new Recorder(string.Empty, Options()); });
            Assert.Throws<ArgumentException>(delegate { new Recorder(null, Options()); });
        }

        // A configuration made into a kernel refuses a component added after, as a state the caller can correct.
        [Test]
        [Timeout(60000)]
        public void AConfigurationMadeIntoAKernelTakesNoMoreComponents()
        {
            KernelConfig config = KernelConfig.FromYamlString(Yaml);
            using (Kernel kernel = Kernel.Create(config))
            {
                SenException failure = Assert.Throws<SenException>(
                    delegate { config.Add(new Recorder("late", Options())); });
                Assert.That(failure.Kind, Is.EqualTo(SenErrorKind.State));
            }
            config.Dispose();
        }

        // Disposing a running kernel asks it to stop and returns, and frees the process for the next kernel.
        [Test]
        [Timeout(60000)]
        public void DisposingARunningKernelStopsItInsteadOfWaitingForAStopNobodyAsked()
        {
            Recorder recorder = new Recorder("runner", Options());
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                Kernel kernel = Kernel.Create(config);
                kernel.Start();
                Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the first cycle");

                OnItsOwnThread("disposing a running kernel", delegate { kernel.Dispose(); });
            }
            AssertNoKernelIsAlive("after the running kernel was disposed");
        }

        // Disposing a kernel whose start failed, with no join asked, frees the process for the next kernel.
        [Test]
        [Timeout(60000)]
        public void DisposingAKernelWhoseStartFailedFreesTheProcessForTheNext()
        {
            Recorder bad = new Recorder("thrower", Options()) { ThrowFrom = "load" };
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(bad);
                using (Kernel kernel = Kernel.Create(config))
                {
                    Assert.Throws<SenException>(kernel.Start);
                }
            }

            // Nothing else joined that kernel, so if disposing did not, the next one is refused.
            AssertNoKernelIsAlive("after the kernel whose start failed was disposed");
        }

        // A second kernel is refused while one is alive and gives back the component it was handed; once the first is
        // disposed, the next is taken. A configuration is consumed on every path of Kernel.Create, the refused one
        // included, so each attempt has its own.
        [Test]
        [Timeout(60000)]
        public void ASecondKernelIsRefusedWhileOneIsAliveAndTakenAfterwards()
        {
            int before = Handles.Live;
            using (KernelConfig first = KernelConfig.FromYamlString(Yaml))
            using (KernelConfig refused = KernelConfig.FromYamlString(Yaml))
            using (KernelConfig retry = KernelConfig.FromYamlString(Yaml))
            {
                // The refused kernel carries a component of its own: without one the handle count cannot move,
                // and a count that cannot move says nothing about the path being tested.
                refused.Add(new Recorder("refused", Options()));
                Assert.That(Handles.Live, Is.EqualTo(before + 1));
                Kernel one = Kernel.Create(first);
                Kernel stray = null;
                try
                {
                    Assert.Throws<SenException>(delegate { stray = Kernel.Create(refused); });
                }
                finally
                {
                    // A kernel taken where one should have been refused would hold the C library for every later test.
                    try
                    {
                        stray?.Dispose();
                    }
                    finally
                    {
                        one.Dispose();
                    }
                }
                // The slot is free again once the first is released, which is what an editor's play mode meets.
                Assert.DoesNotThrow(delegate { Kernel.Create(retry).Dispose(); }, "the kernel after the first");
                Assert.That(Handles.Live, Is.EqualTo(before),
                            "a kernel the library refused gives back the component it was handed");
            }
        }

        // One kernel at a time, and one C library for every kernel of the process: a second kernel is refused while the
        // first lives, and the next kernel, after the first is disposed, uses the library the first loaded.
        [Test]
        [Timeout(60000)]
        public void TheLibraryStaysLoadedBetweenTwoKernels()
        {
            NativeApi first;
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                Kernel one = Kernel.Create(config);
                Kernel stray = null;
                try
                {
                    first = NativeApi.Get();
                    using (KernelConfig refused = KernelConfig.FromYamlString(Yaml))
                    {
                        Assert.Throws<SenException>(delegate { stray = Kernel.Create(refused); });
                    }
                }
                finally
                {
                    try
                    {
                        stray?.Dispose();
                    }
                    finally
                    {
                        one.Dispose();
                    }
                }
            }

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            using (Kernel two = Kernel.Create(config))
            {
                Assert.That(NativeApi.Get(), Is.SameAs(first), "the second kernel uses the library the first loaded");
                Assert.That(first.AbiVersion(), Is.EqualTo(Abi.Version), "and its entries still answer");
            }
        }
    }
}
