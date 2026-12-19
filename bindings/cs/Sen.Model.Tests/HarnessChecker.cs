// === HarnessChecker.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Threading.Tasks;
using NUnit.Framework;

namespace Sen.Model.Tests
{
    // The harness's checker (checker_main.cpp) as a program over a consumer's and a producer's document: its exit
    // status, its report, and the checks it failed as "row: assertion". The report gives each check a line, PASS or
    // FAIL, the row and the assertion, and its numbers on the indented line below.
    internal sealed class HarnessChecker
    {
        private HarnessChecker()
        {
        }

        internal int Status { get; private set; } = -1;

        internal string Report { get; private set; } = string.Empty;

        internal List<string> Failed { get; } = new List<string>();

        internal static HarnessChecker Run(string consumer, string producer)
        {
            HarnessChecker result = new HarnessChecker();
            ProcessStartInfo start = new ProcessStartInfo(KernelRun.Env("SEN_HARNESS_CHECKER"))
            {
                UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true
            };
            start.ArgumentList.Add(consumer);
            start.ArgumentList.Add(producer);
            using (Process checker = Process.Start(start))
            {
                Task<string> stdout = checker.StandardOutput.ReadToEndAsync();
                Task<string> stderr = checker.StandardError.ReadToEndAsync();
                if (!checker.WaitForExit(30000))
                {
                    checker.Kill(true);
                    Assert.Fail("the checker did not answer within 30 s");
                }
                result.Status = checker.ExitCode;
                result.Report = stdout.Result + stderr.Result;
            }
            foreach (string line in result.Report.Split('\n'))
            {
                if (line.StartsWith("FAIL  ", StringComparison.Ordinal))
                {
                    result.Failed.Add(line.Substring(6).TrimEnd('\r'));
                }
            }
            return result;
        }
    }
}
