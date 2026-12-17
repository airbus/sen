// === HarnessTests.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using NUnit.Framework;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // The harness across two processes: the C++ fleet in a `sen run` of its own with the C# watcher in this process's
    // kernel, then the C# fleet here with the C++ watcher in the `sen run`; ether between them through a discovery hub
    // on the loopback, and both documents read by the harness's checker.
    [TestFixture]
    public sealed class HarnessTests
    {
        private const ulong WatcherCycles = 600;  // the C++ watcher counts from its start, so these cover discovery
        private static readonly TimeSpan Patience = KernelRun.Patience;
        private static readonly TimeSpan SenRunBound = TimeSpan.FromSeconds(150);
        private static readonly Random Ports = new Random();

        // The C# watcher here reads the C++ fleet in a `sen run` of its own, and both documents pass every check.
        [Test]
        [Timeout(240000)]
        public void TheWatcherReadsTheFleetAcrossTwoProcesses()
        {
            Outcome outcome = Run();

            Assert.That(outcome.CheckerStatus, Is.EqualTo(0), outcome.Text);
            Assert.That(outcome.Failed, Is.Empty, outcome.Text);
            outcome.AssertTheRunEndedCleanly();
        }

        // The C# fleet in a process of its own with the C# watcher here: a C# caller of a C# owner across processes,
        // through the generated code on both sides, and the run read and checked as the C++ fleet's is.
        [Test]
        [Timeout(240000)]
        public void TheCSharpWatcherCallsTheCSharpFleetAcrossTwoProcesses()
        {
            Outcome outcome = Run(true);

            Assert.That(outcome.CheckerStatus, Is.EqualTo(0), outcome.Text);
            Assert.That(outcome.Failed, Is.Empty, outcome.Text);
            outcome.AssertTheRunEndedCleanly();
        }

        // A C# caller in a process that has linked no package, beside a C++ pipeline that imports airfield: its
        // subscription links airfield's glue on first use, its calls go through the generated code, and the C++ bodies
        // answer.
        [Test]
        [Timeout(240000)]
        public void ACallerThatNeverLinkedCallsThroughTheGeneratedCode()
        {
            using (TemporaryDirectory dir = new TemporaryDirectory("sen-late-link"))
            {
                string yaml = Path.Combine(dir.Path, "kernel.yaml");
                string result = Path.Combine(dir.Path, "result.txt");
                File.WriteAllText(yaml, LocalFleetYaml(Path.Combine(dir.Path, "producer.json")));
                string[] host = { KernelRun.Env("SEN_HARNESS_HOST"), "--consume", yaml, result };
                RunEnding ending;
                string output;
                using (SenRun caller = new SenRun("dotnet", host, yaml, SenRunBound))
                {
                    caller.WaitForExit(Patience);
                    ending = caller.Stop();
                    output = caller.Output;
                }
                Assert.That(ending, Is.EqualTo(RunEnding.OnItsOwn(0)), output);
                Dictionary<string, string> seen = Figures(result);
                Assert.That(seen["failure"], Is.EqualTo("none"), output);
                Assert.That(seen["calls"], Is.EqualTo("20"), output);
                Assert.That(seen["answeredByCpp"], Is.EqualTo("20"), "answers from the C++ fleet's bodies");
                Assert.That(seen["byNameUses"], Is.EqualTo("0"),
                            "calls that went by name: the subscription did not link the glue");
            }
        }

        // Two components of one process across from the C++ fleet in another, in a kernel given the FOM's types and
        // not airfield's: the first holds every aircraft as rpr.Aircraft; the second then uses airfield.Drone for the
        // first time, to subscribe and to build one. A class is not added to a running kernel, where it would meet
        // the drones already held as another class: both uses are refused with the remedy, and the process lives.
        [Test]
        [Timeout(240000)]
        public void AClassTheRunningKernelLacksIsRefusedAtItsFirstUseAndTheProcessLives()
        {
            using (TemporaryDirectory dir = new TemporaryDirectory("sen-two-interests"))
            {
                int port = FreePort();
                string fleetYaml = Path.Combine(dir.Path, "fleet.yaml");
                string hostYaml = Path.Combine(dir.Path, "host.yaml");
                string result = Path.Combine(dir.Path, "result.txt");
                File.WriteAllText(fleetYaml, FleetYaml(port, Path.Combine(dir.Path, "producer.json")));
                File.WriteAllText(hostYaml, "load:\n" + Ether(port, false));
                string[] host = { KernelRun.Env("SEN_HARNESS_HOST"), "--two-interests", hostYaml, result };
                RunEnding ending;
                string output;
                RunEnding fleetEnding;
                List<string> left;
                using (SenRun fleet = new SenRun(KernelRun.Env("SEN_BINARY"), fleetYaml, SenRunBound))
                {
                    using (SenRun reader = new SenRun("dotnet", host, hostYaml, SenRunBound))
                    {
                        reader.WaitForExit(Patience + Patience);
                        ending = reader.Stop();
                        output = reader.Output;
                    }
                    fleetEnding = fleet.Stop();
                    left = fleet.Reap();
                }
                string figures = File.Exists(result) ? File.ReadAllText(result).Replace('\n', ';') : "no result file";
                Assert.That(ending, Is.EqualTo(RunEnding.OnItsOwn(0)), figures + "\n" + output);
                // The C++ fleet's `sen run` stopped on request, as SIGTERM or Ctrl+Break asks it, with nothing left.
                Assert.That(fleetEnding, Is.EqualTo(RunEnding.OnRequest(0)), "the fleet's run");
                Assert.That(left, Is.Empty, "processes of the fleet's run still alive");
                Dictionary<string, string> seen = Figures(result);
                Assert.That(seen["failure"], Is.EqualTo("none"), output);
                Assert.That(seen["held"], Is.EqualTo("90"),
                            "aircraft the first component held as rpr.Aircraft, the drones among them");
                foreach (string use in new[] { "subscribed", "built" })
                {
                    Assert.That(seen[use], Does.StartWith("State: linking the airfield package: the kernel is running "
                                                          + "and does not hold airfield."), use);
                    Assert.That(seen[use], Does.EndWith("call config.Link<Airfield.Package>() before Kernel.Create"),
                                use);
                }
            }
        }

        // A call across processes on a drone its owner removed ends in a stated failure, and the fleet's process
        // ends cleanly. Which failure depends on how the removal and the call cross between the two processes, which
        // the test cannot order: ObjectGone when this process saw the removal first, "object was removed" from the
        // owner when the call reached it after the removal, and the deadline when Sen dropped an answer that came late.
        [Test]
        [Timeout(240000)]
        public void ACallAcrossProcessesOnARemovedObjectEndsInAStatedFailure()
        {
            Across outcome = RunAcross(false);

            Assert.That(outcome.Caller.AfterRemoval,
                        Is.EqualTo("ObjectGone")
                          .Or.EqualTo("BodyThrew: object was removed").Or.EqualTo("Deadline"),
                        outcome.Text);
            Assert.That(outcome.FleetEnding, Is.EqualTo(RunEnding.OnItsOwn(0)), outcome.Text);
        }

        // A call across processes on a drone whose owner's process stopped ends in a stated failure, and the fleet's
        // process ends cleanly. As above, the order of the stop and the call decides which: ObjectGone when the drone
        // was seen leaving first, ConnectionLost for a call sent or pending as the connection went, and the deadline.
        [Test]
        [Timeout(240000)]
        public void ACallAcrossProcessesOnAnOwnerWhoseProcessStoppedEndsInAStatedFailure()
        {
            Across outcome = RunAcross(true);

            Assert.That(outcome.Caller.AfterStop,
                        Is.EqualTo("ObjectGone").Or.EqualTo("ConnectionLost").Or.EqualTo("Deadline"),
                        outcome.Text);
            Assert.That(outcome.FleetEnding, Is.EqualTo(RunEnding.OnItsOwn(0)), outcome.Text);
        }

        // A C++ consumer across the network reads a C# owner as it reads a C++ one: the C++ watcher requests a drone
        // whose hook is C#, and stops its own run once its cycles are read.
        [Test]
        [Timeout(240000)]
        public void TheCppWatcherReadsTheCSharpFleetAcrossTwoProcesses()
        {
            using (TemporaryDirectory dir = new TemporaryDirectory("sen-harness-cs"))
            {
                int port = FreePort();
                string consumer = Path.Combine(dir.Path, "consumer.json");
                string producer = Path.Combine(dir.Path, "producer.json");
                string watcherYaml = Path.Combine(dir.Path, "watcher.yaml");
                File.WriteAllText(watcherYaml, WatcherYaml(port, consumer));
                HarnessFleet fleet = new HarnessFleet("fleet", new HarnessFleetSetup());
                List<string> running = new List<string>();
                RunEnding ending = null;
                string output = string.Empty;
                List<string> left = new List<string>();

                // The hub is this kernel's; the watcher's discovery beams until it answers.
                KernelEnd here = RunHere("load:\n" + Ether(port, true), fleet, delegate
                {
                    using (SenRun watcher = new SenRun(KernelRun.Env("SEN_BINARY"), watcherYaml, SenRunBound))
                    {
                        Stopwatch looked = Stopwatch.StartNew();
                        while (!running.Exists(alive => alive.EndsWith(" cli_run", StringComparison.Ordinal))
                               && looked.Elapsed < Patience && !watcher.WaitForExit(TimeSpan.FromMilliseconds(100)))
                        {
                            running = watcher.Alive();
                        }
                        bool ended = watcher.WaitForExit(Patience);
                        ending = watcher.Stop();
                        output = watcher.Output;
                        left = watcher.Reap();
                        return ended;
                    }
                });

                string text = "fleet: " + fleet.Describe() + "\nwatcher: " + ending + "; while it ran: "
                              + string.Join(", ", running) + "\nwatcher output:\n" + output;
                Assert.That(File.Exists(consumer), Is.True, "the watcher wrote no document\n" + text);
                HarnessFleetDocument.Write(producer, fleet);
                HarnessChecker result = HarnessChecker.Run(consumer, producer);
                text = result.Report + text;
                TestContext.Progress.WriteLine(text);

                Assert.That(result.Status, Is.EqualTo(0), text);
                Assert.That(result.Failed, Is.Empty, text);
                Assert.Multiple(delegate
                {
                    Assert.That(fleet.Failure, Is.Null, text);
                    Assert.That(here.Finished, Is.True, "the watcher's run did not stop itself within " + Patience);
                    Assert.That(ending, Is.EqualTo(RunEnding.OnItsOwn(0)), text);
                    Assert.That(running, Has.Some.EndsWith(" cli_run"), "the scan saw the watcher while it ran");
                    Assert.That(left, Is.Empty, "processes of the watcher's run still alive");
                    Assert.That(here.ExitCode, Is.EqualTo(0), "the kernel's exit");
                    Assert.That(here.Counts.HeldUsers, Is.EqualTo(0UL), "held users");
                    Assert.That(here.Counts.OwnedObjects, Is.EqualTo(0UL), "owned objects");
                    Assert.That(here.Counts.Subscriptions, Is.EqualTo(0UL), "subscriptions");
                    Assert.That(here.Counts.Registrations, Is.EqualTo(0UL), "registrations");
                    Assert.That(here.Counts.PendingCalls, Is.EqualTo(0UL), "pending calls");
                    Assert.That(here.Counts.MappedBytes, Is.EqualTo(0UL), "mapped bytes");
                    Assert.That(here.Counts.DetachedHandles, Is.EqualTo(0UL), "detached handles");
                });
            }
        }

        // The C# fleet in its own process removing its visible drones once the caller here has had an answer from one;
        // with ownerStopsFirst the fleet's process is stopped while this kernel still calls a hidden drone.
        private static Across RunAcross(bool ownerStopsFirst)
        {
            using (TemporaryDirectory dir = new TemporaryDirectory("sen-harness-gone"))
            {
                int port = FreePort();
                string fleetYaml = Path.Combine(dir.Path, "fleet.yaml");
                string stop = Path.Combine(dir.Path, "stop");
                string remove = Path.Combine(dir.Path, "remove");
                File.WriteAllText(fleetYaml, "load:\n" + Ether(port, true));
                Across outcome = new Across(new AcrossCaller("caller"));
                bool answered = false;
                bool removed = false;
                bool stopped = false;
                string[] host = { KernelRun.Env("SEN_HARNESS_HOST"), fleetYaml, Path.Combine(dir.Path, "producer.json"),
                                  stop, remove };
                using (SenRun fleet = new SenRun("dotnet", host, fleetYaml, SenRunBound))
                {
                    RunHere(KernelYaml(port), outcome.Caller, delegate
                    {
                        // The removal waits for this caller's first answer, so discovery's time cannot beat it.
                        answered = outcome.Caller.WaitForAnswer(Patience);
                        File.WriteAllText(remove, string.Empty);
                        removed = outcome.Caller.WaitForRemoval(Patience);
                        if (ownerStopsFirst)
                        {
                            File.WriteAllText(stop, string.Empty);
                            stopped = outcome.Caller.WaitForStop(Patience);
                        }
                        return removed && (stopped || !ownerStopsFirst);
                    });
                    File.WriteAllText(stop, string.Empty);
                    fleet.WaitForExit(Patience);
                    outcome.FleetEnding = fleet.Stop();
                    outcome.FleetOutput = fleet.Output;
                }

                TestContext.Progress.WriteLine(outcome.Text);
                Assert.That(outcome.Caller.Failure, Is.Null, outcome.Text);
                Assert.That(answered, Is.True, "no call answered within " + Patience + "\n" + outcome.Text);
                Assert.That(removed, Is.True, "no call failed after the removal\n" + outcome.Text);
                Assert.That(stopped || !ownerStopsFirst, Is.True, "no call failed after the stop\n" + outcome.Text);
                Assert.That(outcome.Caller.AnsweredBeforeRemoval, Is.GreaterThan(0),
                            "no call answered before the removal\n" + outcome.Text);
                return outcome;
            }
        }

        // The fleet is `sen run` over the C++ fleet, or with hostFleet the C# fleet's own host, which stops at a file.
        private static Outcome Run(bool hostFleet = false)
        {
            using (TemporaryDirectory dir = new TemporaryDirectory("sen-harness-cs"))
            {
                int port = FreePort();
                string fleetYaml = Path.Combine(dir.Path, "fleet.yaml");
                string producer = Path.Combine(dir.Path, "producer.json");
                string stop = Path.Combine(dir.Path, "stop");
                File.WriteAllText(fleetYaml,
                                  hostFleet ? "load:\n" + Ether(port, true) : FleetYaml(port, producer));
                HarnessWatcher watcher = new HarnessWatcher("watcher", new HarnessSetup());
                Outcome outcome = new Outcome(watcher, hostFleet);

                string[] host = { KernelRun.Env("SEN_HARNESS_HOST"), fleetYaml, producer, stop };
                using (SenRun fleet = hostFleet ? new SenRun("dotnet", host, fleetYaml, SenRunBound)
                                                : new SenRun(KernelRun.Env("SEN_BINARY"), fleetYaml, SenRunBound))
                {
                    try
                    {
                        outcome.Here = RunHere(KernelYaml(port), watcher, () => watcher.WaitUntilDone(Patience));
                    }
                    finally
                    {
                        outcome.Running = fleet.Alive();
                        if (hostFleet)
                        {
                            File.WriteAllText(stop, string.Empty);
                            fleet.WaitForExit(Patience);
                        }
                        outcome.FleetEnding = fleet.Stop();
                        outcome.FleetOutput = fleet.Output;
                        outcome.Left = fleet.Reap();
                    }
                }

                string consumer = Path.Combine(dir.Path, "consumer.json");
                watcher.WriteDocument(consumer);
                outcome.Check(consumer, producer);
                TestContext.Progress.WriteLine(outcome.Text);
                return outcome;
            }
        }

        // This process's kernel with the component under test, airfield linked here and not left to whichever test
        // linked first, since a link is the process's. work runs between the start and the stop; what it returned,
        // the exit code and the counts are kept for the test to assert beside the other process's output.
        private static KernelEnd RunHere(string yaml, Component component, Func<bool> work)
        {
            using (KernelConfig config = KernelConfig.FromYamlString(yaml))
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
                config.Add(component);
                Kernel kernel = Kernel.Create(config);
                bool stuck = false;
                try
                {
                    kernel.Start();
                    KernelEnd end = new KernelEnd { Finished = work() };
                    kernel.RequestStop(0);
                    int exitCode;
                    stuck = !KernelRun.JoinWithin(kernel, Patience, out exitCode);
                    Assert.That(stuck, Is.False, "the kernel did not stop within " + Patience);
                    end.ExitCode = exitCode;
                    end.Counts = kernel.ReadCounts();
                    return end;
                }
                finally
                {
                    if (!stuck)
                    {
                        kernel.Dispose();
                    }
                }
            }
        }

        // The C++ fleet's pipeline, as the watcher's setup expects it.
        private static string FleetPipeline(string output)
        {
            return "build:\n"
                   + "  - name: fleet\n"
                   + "    group: 3\n"
                   + "    freqHz: 30\n"
                   + "    imports: " + Imports() + "\n"
                   + "    objects:\n"
                   + "      - class: harness.FleetImpl\n"
                   + "        name: fleet\n"
                   + "        bus: sim.air\n"
                   + "        dronesBus: sim.air\n"
                   + "        producerId: 1\n"
                   + "        count: 60\n"
                   + "        visible: 20\n"
                   + "        netnCount: 30\n"
                   + "        netnVisible: 10\n"
                   + "        staticSpatial: false\n"
                   + "        output: '" + output + "'\n";
        }

        // The fleet runs the discovery hub on the loopback, and bus traffic goes over TCP: no multicast at all.
        private static string FleetYaml(int port, string output)
        {
            return "load:\n" + Ether(port, true) + FleetPipeline(output);
        }

        // The C++ fleet in a kernel of its own process, with no transport: the --consume caller runs beside it.
        private static string LocalFleetYaml(string output)
        {
            return "kernel:\n  appName: sen_cs_late_link\n" + FleetPipeline(output);
        }

        // The result file's figures, one "name value" a line.
        private static Dictionary<string, string> Figures(string path)
        {
            Dictionary<string, string> figures = new Dictionary<string, string>();
            foreach (string line in File.ReadAllLines(path))
            {
                int space = line.IndexOf(' ');
                if (space > 0)
                {
                    figures[line.Substring(0, space)] = line.Substring(space + 1);
                }
            }
            return figures;
        }

        // conformance_test.cpp's watcher, told it reads across processes.
        private static string WatcherYaml(int port, string output)
        {
            return "load:\n"
                   + Ether(port, false)
                   + "build:\n"
                   + "  - name: watcher\n"
                   + "    group: 3\n"
                   + "    freqHz: 60\n"
                   + "    imports: " + Imports() + "\n"
                   + "    objects:\n"
                   + "      - class: harness.WatcherImpl\n"
                   + "        name: watcher\n"
                   + "        bus: sim.air\n"
                   + "        query: '" + CppFleet.VisibleQuery + "'\n"
                   + "        netnQuery: 'SELECT netn.NETNAircraft FROM sim.air "
                   + "WHERE entityIdentifier.entityNumber = 1'\n"
                   + "        cycles: " + WatcherCycles + "\n"
                   + "        maxMissedFraction: 0.1\n"
                   + "        output: '" + output + "'\n"
                   + "        entitiesInWorld: 60\n"
                   + "        entitiesVisible: 20\n"
                   + "        netnInWorld: 30\n"
                   + "        netnVisible: 10\n"
                   + "        publishHz: 30\n"
                   + "        readHz: 60\n"
                   + "        processes: 2\n";
        }

        // A pipeline with no objects loads the model's packages, so the kernel holds the classes the rows read.
        private static string KernelYaml(int port)
        {
            return "load:\n"
                   + Ether(port, false)
                   + "build:\n"
                   + "  - name: types\n"
                   + "    group: 2\n"
                   + "    freqHz: 1\n"
                   + "    imports: " + Imports() + "\n"
                   + "    objects: []\n";
        }

        private static string Ether(int port, bool runsTheHub)
        {
            return "  - name: " + KernelRun.Env("SEN_TEST_ETHER") + "\n"
                   + "    group: 10\n"
                   + (runsTheHub ? "    runDiscoveryHub: " + port + "\n" : string.Empty)
                   + "    busConfig:\n"
                   + "      multicastDisabled: true\n"
                   + "    discovery:\n"
                   + "      type: TcpDiscovery\n"
                   + "      value:\n"
                   + "        beamPeriod: 200 ms\n"
                   + "        hubAddress:\n"
                   + "          host: 127.0.0.1\n"
                   + "          port: " + port + "\n";
        }

        private static string Imports()
        {
            return "['" + KernelRun.Env("SEN_TEST_AIRFIELD") + "', '" + KernelRun.Env("SEN_TEST_HARNESS") + "']";
        }

        // A port nothing listens on now, below the ephemeral ranges, Linux's and Windows', which ether's own sockets
        // draw from while the fleet starts. It is free again before the hub binds it; a process that took it in between
        // fails the hub's start with "Address already in use", so a collision reads as itself and is not retried.
        private static int FreePort()
        {
            while (true)
            {
                int port = Ports.Next(20000, 32000);
                TcpListener listener = new TcpListener(IPAddress.Any, port);
                try
                {
                    listener.Start();
                    return port;
                }
                catch (SocketException)
                {
                    continue;
                }
                finally
                {
                    listener.Stop();
                }
            }
        }

        // What a run of this process's kernel left for the test to assert.
        private sealed class KernelEnd
        {
            internal bool Finished { get; set; }

            internal int ExitCode { get; set; } = -1;

            internal Counts Counts { get; set; }
        }

        private sealed class Across
        {
            internal Across(AcrossCaller caller)
            {
                Caller = caller;
            }

            internal AcrossCaller Caller { get; }

            // Null until the fleet's process has been stopped.
            internal RunEnding FleetEnding { get; set; }

            internal string FleetOutput { get; set; } = string.Empty;

            internal string Text
            {
                get
                {
                    return Caller.Describe() + "\nfleet: "
                           + (FleetEnding == null ? "never stopped" : FleetEnding.ToString()) + "\n" + FleetOutput;
                }
            }
        }

        private sealed class Outcome
        {
            private readonly HarnessWatcher watcher_;
            private readonly bool hostFleet_;
            private string report_ = string.Empty;

            internal Outcome(HarnessWatcher watcher, bool hostFleet)
            {
                watcher_ = watcher;
                hostFleet_ = hostFleet;
            }

            internal KernelEnd Here { get; set; } = new KernelEnd();

            // Null until the fleet's process has been stopped.
            internal RunEnding FleetEnding { get; set; }

            internal string FleetOutput { get; set; } = string.Empty;

            internal List<string> Running { get; set; } = new List<string>();

            internal List<string> Left { get; set; } = new List<string>();

            internal int CheckerStatus { get; private set; } = -1;

            internal List<string> Failed { get; } = new List<string>();

            internal string Text
            {
                get
                {
                    return report_ + "watcher: " + watcher_.Describe()
                           + (Here.Finished ? string.Empty : ", not finished") + "\nfleet: "
                           + (FleetEnding == null ? "never stopped" : FleetEnding.ToString())
                           + "; before the stop: " + string.Join(", ", Running) + "\nwatcher's events:\n"
                           + watcher_.Events + "\nfleet output:\n" + FleetOutput;
                }
            }

            internal void Check(string consumer, string producer)
            {
                HarnessChecker result = HarnessChecker.Run(consumer, producer);
                CheckerStatus = result.Status;
                report_ = result.Report;
                Failed.AddRange(result.Failed);
            }

            // The watcher's own failures, the fleet stopped by the test and not before (the host at its stop file), no
            // process of it left where the same scan found the fleet running, and the C library holding nothing once
            // joined.
            internal void AssertTheRunEndedCleanly()
            {
                Assert.Multiple(delegate
                {
                    Assert.That(watcher_.Failure, Is.Null, Text);
                    Assert.That(watcher_.Misrouted, Is.False, "a drone showed the value asked of the other");
                    Assert.That(Here.Finished, Is.True, Text);
                    Assert.That(Here.ExitCode, Is.EqualTo(0), "the kernel's exit");
                    Assert.That(FleetEnding, Is.EqualTo(hostFleet_ ? RunEnding.OnItsOwn(0) : RunEnding.OnRequest(0)),
                                Text);
                    Assert.That(Running, Has.Some.EndsWith(hostFleet_ ? " dotnet" : " cli_run"),
                                "the scan saw the fleet while it ran");
                    Assert.That(Left, Is.Empty, "processes of the fleet's run still alive");
                    Assert.That(Here.Counts.HeldUsers, Is.EqualTo(0UL), "held users");
                    Assert.That(Here.Counts.OwnedObjects, Is.EqualTo(0UL), "owned objects");
                    Assert.That(Here.Counts.Subscriptions, Is.EqualTo(0UL), "subscriptions");
                    Assert.That(Here.Counts.Registrations, Is.EqualTo(0UL), "registrations");
                    Assert.That(Here.Counts.PendingCalls, Is.EqualTo(0UL), "pending calls");
                    Assert.That(Here.Counts.MappedBytes, Is.EqualTo(0UL), "mapped bytes");
                    Assert.That(Here.Counts.DetachedHandles, Is.EqualTo(0UL), "detached handles");
                });
            }
        }
    }
}
