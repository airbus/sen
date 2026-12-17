// === BodyFault.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.IO;
using System.Threading.Tasks;

namespace Sen.Harness.Host
{
    // Two kernels in turn, each with a component whose body fails: one throws in its third cycle, the other's RunAsync
    // returns null. Sen logs each failure with the body's text and each kernel stops by itself; this writes the exit
    // code each stopped with, and answers 0 once both have.
    internal static class BodyFault
    {
        private static readonly TimeSpan Patience = TimeSpan.FromSeconds(60);

        internal static int Run(string yaml)
        {
            string configuration = File.ReadAllText(yaml);
            return RunOne(configuration, new Faulty("faulty")) && RunOne(configuration, new Empty("empty")) ? 0 : 1;
        }

        private static bool RunOne(string configuration, Component component)
        {
            int joined;
            using (KernelConfig config = KernelConfig.FromYamlString(configuration))
            {
                config.Add(component);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    if (!kernel.Stopped.Wait(Patience))
                    {
                        Console.WriteLine(component.Name + ": the kernel did not stop by itself within " + Patience);
                        return false;
                    }
                    joined = kernel.Stopped.Result;
                }
            }
            Console.WriteLine(component.Name + ": the kernel joined with " + joined);
            return true;
        }

        private sealed class Faulty : Component
        {
            internal Faulty(string name)
                : base(name, new ComponentOptions { CycleTime = new Duration(10000000L) })
            {
            }

            protected override async Task RunAsync(RunContext context)
            {
                for (int i = 0; i < 3; i++)
                {
                    await context.NextCycle();
                }
                throw new InvalidOperationException("the body failed on purpose");
            }
        }

        private sealed class Empty : Component
        {
            internal Empty(string name)
                : base(name, new ComponentOptions { CycleTime = new Duration(10000000L) })
            {
            }

            protected override Task RunAsync(RunContext context)
            {
                return null;
            }
        }
    }
}
