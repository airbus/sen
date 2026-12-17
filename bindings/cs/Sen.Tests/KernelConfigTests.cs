// === KernelConfigTests.cs ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.IO;
using NUnit.Framework;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // A kernel configuration read from a YAML file through Sen's own loader, as the examples read theirs.
    [TestFixture]
    public sealed class KernelConfigTests
    {
        // A null path is refused by the runtime and named by its parameter.
        [Test]
        public void ANullPathIsRefused()
        {
            ArgumentNullException thrown = Assert.Throws<ArgumentNullException>(() => KernelConfig.FromYamlFile(null));
            Assert.That(thrown.ParamName, Is.EqualTo("path"));
        }

        // A file that is not there is refused as Internal with Sen's own message, which names the file.
        [Test]
        public void AMissingFileIsRefusedWithSensMessage()
        {
            string name = "sen_cs_no_such_config_" + Guid.NewGuid().ToString("N") + ".yaml";
            SenException thrown =
                Assert.Throws<SenException>(() => KernelConfig.FromYamlFile(Path.Combine(Path.GetTempPath(), name)));
            Assert.That(thrown.Kind, Is.EqualTo(SenErrorKind.Internal));
            // The name alone: Sen writes the path with forward slashes on every platform.
            Assert.That(thrown.Message, Does.Contain("error opening file").And.Contain(name));
        }

        // A kernel configured from a file runs with what the file says, and a component reads the file's path as
        // the configuration's.
        [Test]
        [Timeout(60000)]
        public void AKernelConfiguredFromAFileRunsWithItAndAComponentReadsItsPath()
        {
            string path = Path.Combine(Path.GetTempPath(), "sen_cs_config_" + Guid.NewGuid().ToString("N") + ".yaml");
            File.WriteAllText(path, ConfigYaml("sen_cs_from_file", "file.wire"));
            try
            {
                SurfaceRecorder recorder = new SurfaceRecorder("from_file", Options());
                using (KernelConfig config = KernelConfig.FromYamlFile(path))
                {
                    config.Add(recorder);
                    using (Kernel kernel = Kernel.Create(config))
                    {
                        kernel.Start();
                        Assert.That(recorder.WaitForFirstCycle(Patience), Is.True, "waiting for the first cycle");
                        kernel.RequestStop(0);
                        Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                    }
                }
                Assert.That(recorder.Failure, Is.Null, "a read inside the cycle threw: " + recorder.Failure);
                Assert.That(recorder.AppNameSeen, Is.EqualTo("sen_cs_from_file"), "the name the file gave");
                Assert.That(recorder.BusesSeen, Does.Contain("file.wire"), "the bus the file gave");
                Assert.That(recorder.ConfigPathSeen, Is.EqualTo(path), "the file the kernel was configured from");
            }
            finally
            {
                File.Delete(path);
            }
        }
    }
}
