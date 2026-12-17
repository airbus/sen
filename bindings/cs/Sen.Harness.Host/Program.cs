// === Program.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.IO;
using System.Threading;
using Sen.Model.Tests;

namespace Sen.Harness.Host
{
    // The C# side of the model tests that need a process of their own: by default the harness's C# fleet, which writes
    // its producer document once the stop file appears, and the modes the usage text lists.
    internal static class Program
    {
        private static readonly TimeSpan Look = TimeSpan.FromMilliseconds(100);
        private static readonly TimeSpan CallerPatience = TimeSpan.FromSeconds(60);

        internal static int Main(string[] args)
        {
            if (args.Length == 3 && args[0] == "--consume")
            {
                return Consume(args[1], args[2]);
            }
            if (args.Length == 3 && args[0] == "--two-interests")
            {
                return TwoInterests(args[1], args[2]);
            }
            if (args.Length == 2 && args[0] == "--export-death")
            {
                return ExportDeath.Run(args[1]);
            }
            if (args.Length == 2 && args[0] == "--export-child-death")
            {
                return ExportDeath.RunChildDeath(args[1]);
            }
            if (args.Length == 2 && args[0] == "--export-handler-death")
            {
                return ExportDeath.RunHandlerDeath(args[1]);
            }
            if (args.Length == 2 && args[0] == "--export-refusal-death")
            {
                return ExportDeath.RunRefusalDeath(args[1]);
            }
            if (args.Length == 2 && args[0] == "--export-child-update-death")
            {
                return ExportDeath.RunChildUpdateDeath(args[1]);
            }
            if (args.Length == 2 && args[0] == "--body-fault")
            {
                return BodyFault.Run(args[1]);
            }
            if (args.Length != 3 && args.Length != 4)
            {
                Console.Error.WriteLine("usage: Sen.Harness.Host <kernel.yaml> <producer.json> <stop file> "
                                        + "[remove file]\n       Sen.Harness.Host --consume <kernel.yaml> "
                                        + "<result file>\n       Sen.Harness.Host --two-interests <kernel.yaml> "
                                        + "<result file>\n       Sen.Harness.Host --export-death <kernel.yaml>\n"
                                        + "       Sen.Harness.Host --export-child-death <kernel.yaml>\n"
                                        + "       Sen.Harness.Host --export-handler-death <kernel.yaml>\n"
                                        + "       Sen.Harness.Host --export-refusal-death <kernel.yaml>\n"
                                        + "       Sen.Harness.Host --export-child-update-death <kernel.yaml>\n"
                                        + "       Sen.Harness.Host --body-fault <kernel.yaml>");
                return 2;
            }
            try
            {
                HarnessFleetSetup setup = new HarnessFleetSetup();
                setup.RemoveVisibleSignal = args.Length == 4 ? args[3] : null;
                HarnessFleet fleet = new HarnessFleet("fleet", setup);
                int joined;
                using (KernelConfig config = KernelConfig.FromYamlString(File.ReadAllText(args[0])))
                {
                    config.Link<Airfield.Fom.Package>();
                    config.Link<Airfield.Package>();
                    config.Add(fleet);
                    using (Kernel kernel = Kernel.Create(config))
                    {
                        kernel.Start();
                        while (!File.Exists(args[2]))
                        {
                            Thread.Sleep(Look);
                        }
                        kernel.RequestStop(0);
                        joined = kernel.Join();
                    }
                }
                HarnessFleetDocument.Write(args[1], fleet);
                Console.WriteLine("fleet: " + fleet.Describe() + "; the kernel joined with " + joined);
                return fleet.Failure == null && joined == 0 ? 0 : 1;
            }
            catch (Exception e)
            {
                Console.Error.WriteLine("the host failed: " + e);
                return 1;
            }
        }

        // The holder and the late user against another process's fleet, the FOM linked and airfield not: what they
        // saw, in the result file, written before the stop as well, so a stop that fails keeps the figures.
        private static int TwoInterests(string yaml, string result)
        {
            try
            {
                AircraftHolder holder = new AircraftHolder("holder");
                LateDroneUser reader = new LateDroneUser("user", holder);
                int joined;
                using (KernelConfig config = KernelConfig.FromYamlString(File.ReadAllText(yaml)))
                {
                    config.Link<Airfield.Fom.Package>();
                    config.Add(holder);
                    config.Add(reader);
                    using (Kernel kernel = Kernel.Create(config))
                    {
                        kernel.Start();
                        reader.WaitUntilDone(CallerPatience);
                        File.WriteAllText(result, reader.Report());
                        kernel.RequestStop(0);
                        joined = kernel.Join();
                    }
                }
                File.WriteAllText(result, reader.Report());
                Console.WriteLine("user: " + reader.Report().Replace('\n', ';') + " the kernel joined with "
                                  + joined);
                return joined == 0 ? 0 : 1;
            }
            catch (Exception e)
            {
                Console.Error.WriteLine("the host failed: " + e);
                return 1;
            }
        }

        // The caller beside the configuration's pipelines until it has its answers, then what it saw, in the result
        // file.
        private static int Consume(string yaml, string result)
        {
            try
            {
                LateLinkCaller caller = new LateLinkCaller("caller");
                int joined;
                using (KernelConfig config = KernelConfig.FromYamlString(File.ReadAllText(yaml)))
                {
                    config.Add(caller);
                    using (Kernel kernel = Kernel.Create(config))
                    {
                        kernel.Start();
                        caller.WaitUntilDone(CallerPatience);
                        kernel.RequestStop(0);
                        joined = kernel.Join();
                    }
                }
                File.WriteAllText(result, caller.Report());
                Console.WriteLine("caller: " + caller.Report().Replace('\n', ';') + " the kernel joined with "
                                  + joined);
                return joined == 0 ? 0 : 1;
            }
            catch (Exception e)
            {
                Console.Error.WriteLine("the host failed: " + e);
                return 1;
            }
        }
    }
}
