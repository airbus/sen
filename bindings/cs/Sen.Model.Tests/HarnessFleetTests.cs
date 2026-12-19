// === HarnessFleetTests.cs ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System.IO;
using NUnit.Framework;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // The C# fleet and the C# watcher in one kernel, both documents read by the harness's checker.
    [TestFixture]
    public sealed class HarnessFleetTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_fleet\n";

        // The C# watcher reads the C# fleet in one kernel, both documents pass every check, and the library holds
        // nothing once the kernel has joined.
        [Test]
        [Timeout(120000)]
        public void TheCSharpWatcherReadsTheCSharpFleetInOneKernel()
        {
            using (TemporaryDirectory dir = new TemporaryDirectory("sen-harness-fleet"))
            {
                HarnessFleet fleet = new HarnessFleet("fleet", new HarnessFleetSetup());
                HarnessWatcher watcher = new HarnessWatcher("watcher", new HarnessSetup { Processes = 1 });
                Counts counts = default(Counts);
                KernelRun.Run(Yaml, watcher, watcher.WaitUntilDone,
                              () => watcher.Describe() + "; fleet: " + fleet.Describe(),
                              config =>
                              {
                                  config.Link<Airfield.Fom.Package>();
                                  config.Link<Airfield.Package>();
                                  config.Add(fleet);
                              },
                              kernel => counts = kernel.ReadCounts());

                string consumer = Path.Combine(dir.Path, "consumer.json");
                string producer = Path.Combine(dir.Path, "producer.json");
                watcher.WriteDocument(consumer);
                HarnessFleetDocument.Write(producer, fleet);
                HarnessChecker result = HarnessChecker.Run(consumer, producer);
                TestContext.Progress.WriteLine(result.Report);

                Assert.Multiple(delegate
                {
                    Assert.That(fleet.Failure, Is.Null, fleet.Describe());
                    Assert.That(watcher.Failure, Is.Null, watcher.Describe());
                    Assert.That(watcher.Misrouted, Is.False, "a drone showed the value asked of the other");
                    Assert.That(counts.HeldUsers, Is.EqualTo(0UL), "held users");
                    Assert.That(counts.OwnedObjects, Is.EqualTo(0UL), "owned objects");
                    Assert.That(counts.Subscriptions, Is.EqualTo(0UL), "subscriptions");
                    Assert.That(counts.Registrations, Is.EqualTo(0UL), "registrations");
                    Assert.That(counts.PendingCalls, Is.EqualTo(0UL), "pending calls");
                    Assert.That(counts.MappedBytes, Is.EqualTo(0UL), "mapped bytes");
                    Assert.That(counts.DetachedHandles, Is.EqualTo(0UL), "detached handles");
                });
                Assert.That(result.Status, Is.EqualTo(0), result.Report);
                Assert.That(result.Failed, Is.Empty, result.Report);
            }
        }
    }
}
