// === KernelRunTests.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using NUnit.Framework;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // A kernel's Run: the start, the wait and the exit code in one call. Its Ctrl+C and SIGTERM handlers have no test
    // here: a signal raised in the test host ends the whole run whenever a handler is missing.
    [TestFixture]
    public sealed class KernelRunTests
    {
        private static readonly string Yaml = ConfigYaml("sen_cs_tests");

        // Nothing but the component's own cycle asks the stop, so Run started the kernel and waited for that stop.
        [Test]
        [Timeout(60000)]
        public void RunAnswersTheExitCodeAComponentStoppedTheKernelWith()
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(new Stopper("stopper", Options()) { ExitCode = 6 });
                using (Kernel kernel = Kernel.Create(config))
                {
                    Assert.That(OnItsOwnThread("the kernel's Run", () => kernel.Run()), Is.EqualTo(6),
                                "the code the component's cycle asked the stop with");
                    Assert.That(kernel.Stopped.IsCompleted, Is.True, "Run answered before the kernel stopped");
                }
            }
        }

        // Run starts the kernel through Start, so a kernel already started refuses it as it refuses a second Start.
        [Test]
        [Timeout(60000)]
        public void RunOnAKernelAlreadyStartedThrowsAsStartDoes()
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(new Recorder("running", Options()));
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    SenException fromStart = Assert.Throws<SenException>(kernel.Start);
                    SenException fromRun = Assert.Throws<SenException>(delegate { kernel.Run(); });
                    Assert.That(fromRun.Kind, Is.EqualTo(fromStart.Kind));
                    Assert.That(fromRun.Message, Is.EqualTo(fromStart.Message));
                }
            }
        }
    }
}
