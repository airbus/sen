// === LogmasterProbeTests.cs ==========================================================================================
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
    // A shipped Sen component, logmaster, as the producer a C# test reads: what must hold for any test here to reach a
    // real object.
    [TestFixture]
    public sealed class LogmasterProbeTests
    {
        private static readonly string Yaml = LogmasterConfigYaml("sen_cs_logmaster", "probe.wire");

        // logmaster loads into a kernel a C# test configures, the C library describes its Logger class without the
        // class's glue, and a subscription to that class holds Loggers and nothing else.
        [Test]
        [Timeout(120000)]
        public void LogmastersLoggersReachASubscriptionOpenedFromCSharp()
        {
            LogmasterProbe probe = new LogmasterProbe("probe", AfterLogmaster());

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(probe);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(probe.WaitForLook(Patience), Is.True, "the probe did not finish looking");
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }

            Assert.That(probe.LoadedComponents, Does.Contain("logmaster"),
                        "logmaster did not load into a kernel a C# test configured");
            Assert.That(probe.SourceStatus, Is.EqualTo(Status.Ok), "taking the source on " + LoggerFinder.Bus);
            Assert.That(probe.SubscriptionStatus, Is.EqualTo(Status.Ok),
                        "the C library could not describe " + LoggerFinder.LoggerClass + " without its glue");
            Assert.That(probe.GaveUp, Is.Null, "the probe gave up");
            Assert.That(probe.Count, Is.GreaterThan(0), "the subscription held no object");
            Assert.That(probe.ClassNames, Is.Not.Empty.And.All.EqualTo(LoggerFinder.LoggerClass),
                        "an object of another class arrived in the set laid out from Logger");
        }
    }
}
