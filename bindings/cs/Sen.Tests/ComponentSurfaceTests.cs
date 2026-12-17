// === ComponentSurfaceTests.cs ========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using NUnit.Framework;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // What a C# component can read of its kernel, against what a C++ component reads of the same one. Every
    // assertion here is on a value a test can move.
    [TestFixture]
    public sealed class ComponentSurfaceTests
    {
        private static readonly string Yaml = ConfigYaml("sen_cs_surface", "surface.wire");

        // One component run for one cycle, whose readings several tests below check.
        private SurfaceRecorder seen_;

        [OneTimeSetUp]
        public void RunOneComponent()
        {
            seen_ = RunOneCycle(new SurfaceRecorder("surface", Options()));
        }

        private static SurfaceRecorder RunOneCycle(SurfaceRecorder recorder)
        {
            Assert.That(RunToFirstCycle(Yaml, recorder, recorder.WaitForFirstCycle), Is.EqualTo(0));
            Assert.That(recorder.Failure, Is.Null, "a read inside the cycle threw: " + recorder.Failure);
            return recorder;
        }

        // A component given no cycle time runs at Sen's default of 30 Hz, which Sen computes in single precision: a
        // default applied on this side from 30.0 would be 33333333 ns, and would skip the warning the library logs.
        [Test]
        [Timeout(60000)]
        public void AComponentBuiltFromItsNameAloneRunsAtSensDefaultRate()
        {
            Duration sensDefault = new Duration(33333336L);

            SurfaceRecorder unset = RunOneCycle(new SurfaceRecorder("cycle_unset", new ComponentOptions()));
            Assert.That(unset.TargetCycleTimeSeen, Is.EqualTo(sensDefault), "options that set no cycle");

            SurfaceRecorder byName = RunOneCycle(new SurfaceRecorder("by_name"));
            Assert.That(byName.TargetCycleTimeSeen, Is.EqualTo(sensDefault), "a component built from its name alone");
        }

        // A component reads the facts of its kernel a C++ component reads: the application's name, the configuration
        // file, the buses, its period, the clock, the transport, the stop and the sessions.
        [Test]
        public void AComponentReadsTheKernelFactsACppComponentReads()
        {
            Assert.That(seen_.AppNameSeen, Is.EqualTo("sen_cs_surface"),
                        "the name the configuration gave, not a default");
            Assert.That(seen_.ConfigPathSeen, Is.Empty, "a kernel configured from a string was built from no file");
            Assert.That(seen_.BusesSeen, Does.Contain("surface.wire"),
                        "spelled session.bus, the form a source is asked for by");
            Assert.That(seen_.TargetCycleTimeSeen, Is.EqualTo(ShortCycle), "the period this component was given");
            Assert.That(seen_.VirtualTimeSeen, Is.False, "this kernel runs on the clock on the wall");
            Assert.That(seen_.TransportVersionSeen, Is.Null,
                        "no transport is installed on a kernel that talks only to itself");
            Assert.That(seen_.StopRequestedInCycle, Is.False, "nobody asked for a stop before the first cycle");
            // Not only non-null: a member wired to the buses entry instead would pass that and fail this,
            // the configured bus being the one name the two lists cannot share.
            Assert.That(seen_.SessionsSeen, Is.Not.Null);
            Assert.That(seen_.SessionsSeen, Does.Not.Contain("surface.wire"),
                        "the sessions are not the configured buses");
        }

        // The loaded components list this component under its name, with the build identity Sen leaves for a
        // component added from code: every field at its default. The name and the last field decoding, with the
        // runtime's own check that the whole buffer was consumed, show the record was walked to its end.
        [Test]
        public void TheLoadedComponentsCarryThisComponentAndItsBuildIdentity()
        {
            Assert.That(seen_.PackagesSeen, Is.Empty, "no pipeline imported anything here");
            ComponentInfo self = Named(seen_.ComponentsSeen, "surface");
            Assert.That(self, Is.Not.Null, "the component's own name must come back through the wire encoding");
            Assert.That(self.BuildInfo.Maintainer, Is.Empty, "no build identity for a component added from code");
            Assert.That(self.BuildInfo.GitHash, Is.Empty, "a string after the first decodes too");
            Assert.That(self.BuildInfo.WordSize, Is.EqualTo(WordSize.Bits32), "an enum's first value is its default");
            Assert.That(self.BuildInfo.GitStatus, Is.EqualTo(GitStatus.Clean), "the last field of the record");
        }

        // A component that asks its own kernel to stop from its cycle ends the run with nothing else asking. Its post-
        // unload clean-up runs once, and a stop or a line asked afterwards, through the component or its context and
        // from the test's thread or a pool thread, reaches nothing freed.
        [Test]
        [Timeout(60000)]
        public void AComponentCanAskItsOwnKernelToStopFromInsideItsCycle()
        {
            Stopper recorder = new Stopper("stopper", Options());

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the first cycle");
                    Assert.That(recorder.Failure, Is.Null, "asking for the stop threw: " + recorder.Failure);

                    // Nothing here asks for the stop: the component's own call is what must end the run.
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }
            Assert.That(recorder.PostUnloadCleanups, Is.EqualTo(1));
            // StopRequested is not read after the component's own request: it reports the runner's flag, which Sen
            // sets as it shuts the runners down, so a read right after asking may still answer false.

            // The kernel is disposed, so the handle the component asked through is gone. A stop asked now has nothing
            // to stop, as Kernel.RequestStop leaves a stopped kernel, and reaches nothing freed.
            Assert.DoesNotThrow(() => recorder.RequestStopFromHere(), "a stop asked once the kernel is gone");
            Assert.DoesNotThrow(() => recorder.RequestStopThroughTheContextFromHere(), "the same through the context");

            // A thread of the author's, such as a timer's, can outlive the kernel: Sen's library stays loaded until the
            // process ends, so a line written and a stop asked from there reach it and do nothing harmful.
            Task late = Task.Run(delegate
            {
                recorder.LogThroughTheContextFromHere("a line from a thread that outlived the kernel");
                recorder.RequestStopThroughTheContextFromHere();
            });
            Assert.That(late.Wait(Patience), Is.True,
                        "a line and a stop from a pool thread after the disposal returned");
        }

        // One rule for a stop, whichever object asks it: once the run has ended, asking does nothing.
        [Test]
        [Timeout(60000)]
        public void AStopAskedAfterTheRunEndedDoesNothing()
        {
            Stopper recorder = new Stopper("late_stopper", Options()) { ExitCode = 3 };
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the first cycle");
                    Assert.That(JoinWithin(kernel), Is.EqualTo(3), "the component's own stop gave the exit code");

                    // The kernel has stopped and its handle is still there: Sen answers that it is not running.
                    Assert.DoesNotThrow(() => recorder.RequestStopFromHere(), "a stop asked after the join");
                    Assert.DoesNotThrow(() => recorder.RequestStopThroughTheContextFromHere(), "the same through the context");
                    Assert.DoesNotThrow(() => kernel.RequestStop(5), "the same through the kernel");
                }
            }
        }

        // The lists the kernel does not change are read once on the runner and kept: another thread then gets the same
        // list, where a read of the kernel from that thread would be refused.
        [Test]
        [Timeout(60000)]
        public void TheConfiguredBusesAreReadOnceAndKept()
        {
            SurfaceRecorder recorder = new SurfaceRecorder("kept", Options());
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the first cycle");
                    Assert.That(recorder.Failure, Is.Null, "a read inside the cycle threw: " + recorder.Failure);
                    Assert.That(recorder.ReadBusesFromHere(), Is.SameAs(recorder.BusesSeen),
                                "the list the runner read, and no second read of the kernel");
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }
        }

        // A component keeps a copy of its options, so a change made after it is built does not reach the kernel.
        [Test]
        [Timeout(60000)]
        public void AChangeToTheOptionsAfterTheComponentIsBuiltDoesNotReachIt()
        {
            ComponentOptions options = Options();
            SurfaceRecorder recorder = new SurfaceRecorder("copied", options);
            options.CycleTime = new Duration(5000000L);

            RunOneCycle(recorder);

            Assert.That(recorder.TargetCycleTimeSeen, Is.EqualTo(ShortCycle), "the period the options had at the build");
        }

        // A component's post-unload clean-up runs once, after its own unload.
        [Test]
        public void ThePostUnloadCleanupRunsOnceAfterTheUnload()
        {
            Assert.That(seen_.PostUnloadCleanups, Is.EqualTo(1), "once per component, whatever its group");
            Assert.That(seen_.UnloadsAtPostUnloadCleanup, Is.EqualTo(1), "after this component's unload, not before");
        }

        // Whether a level is logged follows what the kernel would write, from the run's context and from the
        // component's own logger before the run; a level Sen does not have and a logger with no name are refused.
        [Test]
        public void TheLoggedLevelQueryFollowsWhatTheKernelWouldWrite()
        {
            Assert.That(seen_.InfoLogged, Is.True, "info is at the default level");
            Assert.That(seen_.DebugLogged, Is.False,
                        "debug is below it, so a component that builds a debug message pays for nothing");
            Assert.That(seen_.InfoLoggedAtLoad, Is.True, "the component's own logger answers before the run");
            Assert.That(seen_.BadLevelAtLoad, Is.TypeOf<ArgumentOutOfRangeException>(), "a level Sen does not have");
            Assert.That(seen_.NullLoggerAtLoad, Is.TypeOf<ArgumentNullException>(), "a logger with no name");
        }

        // A component's parameters go to Sen's parser when it is added, so a document Sen refuses is refused there.
        // Reading the parameters back needs an entry the C library does not export, so the round trip ends here.
        [Test]
        [Timeout(60000)]
        public void ParametersReachSensOwnParser()
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                ComponentOptions options = Options();
                options.Parameters = "threshold: 3\nlabel: ordinary\n";
                Assert.DoesNotThrow(() => config.Add(new SurfaceRecorder("with_params", options)),
                                    "a document Sen can read is accepted");
            }

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                ComponentOptions options = Options();
                options.Parameters = "- a sequence, which is not a map of parameters\n";
                Assert.Throws<SenException>(() => config.Add(new SurfaceRecorder("bad_params", options)),
                                            "a document Sen parses and refuses comes back as a refusal, which is "
                                            + "what shows the text reached Sen and was not dropped");
            }
        }

        // A read of the kernel through the context from a thread that is not the component's is refused as a wrong
        // thread, in the C library's words. The check is the library's, not this runtime's.
        [Test]
        [Timeout(60000)]
        public void TheContextIsRefusedOffTheComponentsOwnThread()
        {
            SurfaceRecorder recorder = new SurfaceRecorder("checked", Options());
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(recorder);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the first cycle");
                    WrongThreadException refused = Assert.Throws<WrongThreadException>(() => recorder.ReadSessionsFromHere());
                    Assert.Throws<WrongThreadException>(() => recorder.ReadAppNameFromHere());
                    Assert.That(refused, Is.InstanceOf<InvalidOperationException>(),
                                "a call on the wrong thread is an invalid operation, as .NET names one");
                    Assert.That(refused.Message, Does.Contain("this is another thread"), "the library's own words");
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }
        }

        private static ComponentInfo Named(IReadOnlyList<ComponentInfo> infos, string name)
        {
            foreach (ComponentInfo info in infos)
            {
                if (info.Name == name)
                {
                    return info;
                }
            }
            return null;
        }
    }
}
