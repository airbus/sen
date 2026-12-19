// === HarnessHostRun.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.IO;
using NUnit.Framework;

namespace Sen.Model.Tests
{
    // One mode of the harness host, in a process of its own, over a configuration written to a folder of its own: how
    // the process ended and what it wrote, which the test's progress shows. A process that does not end fails the test.
    internal sealed class HarnessHostRun
    {
        private HarnessHostRun(RunEnding ending, string output)
        {
            Ending = ending.ToString();
            EndingKind = ending.Kind;
            Status = ending.Status;
            Output = output;
        }

        // How the process ended, in SenRun's words, for messages.
        internal string Ending { get; }

        internal RunEndingKind EndingKind { get; }

        // The process's exit status; null when it was killed.
        internal int? Status { get; }

        internal string Output { get; }

        internal static HarnessHostRun Of(string mode, string yaml, string folder)
        {
            using (TemporaryDirectory dir = new TemporaryDirectory(folder))
            {
                string path = Path.Combine(dir.Path, "kernel.yaml");
                File.WriteAllText(path, yaml);
                string[] host = { KernelRun.Env("SEN_HARNESS_HOST"), mode, path };
                using (SenRun run = new SenRun("dotnet", host, path, TimeSpan.FromSeconds(150)))
                {
                    bool ended = run.WaitForExit(TimeSpan.FromSeconds(120));
                    RunEnding ending = run.Stop();
                    string output = run.Output;
                    run.Reap();
                    TestContext.Progress.WriteLine("the host " + ending + ":\n" + output);
                    Assert.That(ended, Is.True, "the host did not end: " + ending + "\n" + output);
                    return new HarnessHostRun(ending, output);
                }
            }
        }
    }
}
