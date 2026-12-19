// === KernelStoppedTests.cs ===========================================================================================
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
    // A kernel's Stopped task: what a program that must not block reads, waits on with a bound, or awaits.
    [TestFixture]
    public sealed class KernelStoppedTests
    {
        private static readonly string Yaml = ConfigYaml("sen_cs_tests");

        // Stopped is not completed while the kernel runs, and ends with the code the stop was asked with, which Join
        // then answers too.
        [Test]
        [Timeout(60000)]
        public void StoppedEndsWithTheCodeTheKernelWasStoppedWith()
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(new Recorder("running", Options()));
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(kernel.Stopped.IsCompleted, Is.False, "nobody has asked the kernel to stop");

                    kernel.RequestStop(7);
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True, "the kernel did not stop within " + Patience);
                    Assert.That(kernel.Stopped.Result, Is.EqualTo(7));
                    Assert.That(JoinWithin(kernel), Is.EqualTo(7), "Join answers the same code once it has stopped");
                }
            }
        }

        // A component that fails stops the kernel by itself, and Stopped ends with exit code 1.
        [Test]
        [Timeout(60000)]
        public void AComponentThatFailsEndsStoppedWithOneAndNobodyAskedForTheStop()
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(new Recorder("thrower", Options()) { ThrowFrom = "cycle" });
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True, "the kernel did not stop by itself");
                    Assert.That(kernel.Stopped.Result, Is.EqualTo(1),
                                "a component that failed stops the kernel with one");
                }
            }
        }

        // A start that failed ends Stopped with exit code 1, as a component that failed does, once Sen has shut down
        // what had come up.
        [Test]
        [Timeout(60000)]
        public void AStartThatFailedEndsStopped()
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(new Recorder("thrower", Options()) { ThrowFrom = "load" });
                using (Kernel kernel = Kernel.Create(config))
                {
                    Assert.Throws<SenException>(kernel.Start);
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True,
                                "Sen shut down what had come up, so it stopped");
                    Assert.That(kernel.Stopped.Result, Is.EqualTo(1), "a start that failed is a component that failed");
                    Assert.That(JoinWithin(kernel), Is.EqualTo(1));
                }
            }
        }

        // A component that fails stops the kernel by itself; a stop asked for after that is nothing to refuse.
        [Test]
        [Timeout(60000)]
        public void AStopAskedForAfterTheKernelStoppedByItselfDoesNothing()
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(new Recorder("thrower", Options()) { ThrowFrom = "cycle" });
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True, "the kernel did not stop by itself");
                    Assert.DoesNotThrow(delegate { kernel.RequestStop(0); });
                    Assert.That(kernel.Stopped.Result, Is.EqualTo(1), "the first exit code stands");
                }
            }
        }

        // Sen does not take a stop before it marks itself running, so the library keeps one asked for during the start
        // and asks again until the kernel takes it.
        [TestCase("load")]
        [TestCase("init")]
        [Timeout(60000)]
        public void AStopAskedForDuringTheStartIsKept(string hook)
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(new Recorder("stopper", Options()) { StopFrom = hook, StopWith = 4 });
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True, "the stop asked for during the start was lost");
                    Assert.That(kernel.Stopped.Result, Is.EqualTo(4));
                }
            }
        }

        // The library lets one join wait at a time. A Join asked while Start is still running must therefore wait
        // for that join, and not become it.
        [Test]
        [Timeout(60000)]
        public void AJoinAskedWhileTheStartIsStillRunningWaitsForTheStop()
        {
            Recorder slow = new Recorder("slow", Options()) { DelaysBeforeDone = 10, RetryAfter = new Duration(50000000L) };
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(slow);
                using (Kernel kernel = Kernel.Create(config))
                {
                    Task start = Task.Run(delegate { kernel.Start(); });
                    Assert.That(SpinWait.SpinUntil(() => Array.IndexOf(slow.Hooks, "init") >= 0, Patience), Is.True,
                                "the start never reached its init calls");
                    Task<int> join = Task.Run(() => kernel.Join());
                    Assert.That(start.Wait(Patience), Is.True, "the start did not end");

                    kernel.RequestStop(3);
                    Assert.That(join.Wait(Patience), Is.True, "the join did not end");
                    Assert.That(join.Result, Is.EqualTo(3));
                    Assert.That(kernel.Stopped.Wait(Patience), Is.True);
                    Assert.That(kernel.Stopped.Result, Is.EqualTo(3), "Stopped ended before the kernel stopped");
                }
            }
        }

        // Stopped wakes every waiter at once, so a program can dispose from two threads; only one releases.
        [Test]
        [Timeout(120000)]
        public void TwoThreadsDisposingAtOnceReleaseTheKernelOnce()
        {
            int before = Handles.Live;
            for (int round = 0; round < 10; round++)
            {
                Kernel kernel;
                using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
                {
                    config.Add(new Recorder("disposed", Options()));
                    kernel = Kernel.Create(config);
                }
                kernel.Start();
                kernel.RequestStop(0);
                Assert.That(kernel.Stopped.Wait(Patience), Is.True);

                using (Barrier together = new Barrier(2))
                {
                    Task first = Task.Run(delegate { together.SignalAndWait(); kernel.Dispose(); });
                    Task second = Task.Run(delegate { together.SignalAndWait(); kernel.Dispose(); });
                    Assert.That(Task.WaitAll(new[] { first, second }, Patience), Is.True, "round " + round);
                }
            }
            Assert.That(Handles.Live, Is.EqualTo(before), "every kernel and component let go once");
        }

        // Stopped can be awaited, and the await answers the exit code.
        [Test]
        [Timeout(60000)]
        public async Task StoppedCanBeAwaited()
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(new Recorder("awaited", Options()));
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    kernel.RequestStop(5);
                    Task first = await Task.WhenAny(kernel.Stopped, Task.Delay(Patience));
                    Assert.That(first, Is.SameAs(kernel.Stopped), "the kernel did not stop within " + Patience);
                    int exitCode = await kernel.Stopped;
                    Assert.That(exitCode, Is.EqualTo(5));
                }
            }
        }

        // Disposing a kernel that never started cancels Stopped, so an await on it ends.
        [Test]
        [Timeout(60000)]
        public void DisposingAKernelThatNeverStartedCancelsStopped()
        {
            Kernel kernel;
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(new Recorder("idle", Options()));
                kernel = Kernel.Create(config);
            }
            Assert.That(kernel.Stopped.IsCompleted, Is.False, "never started, so never stopped");
            kernel.Dispose();
            Assert.That(kernel.Stopped.IsCanceled, Is.True, "an await on it would otherwise wait for ever");
        }
    }
}
