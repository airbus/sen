// === Program.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// ======================================================================================================================

using System;
using CsConsumer;
using Sen;

namespace CsConsumerProgram
{
    // One component owns a counter of the test's model and a second reads it back, both against an installed Sen.
    internal static class Program
    {
        private static int Main()
        {
            using (KernelConfig config = KernelConfig.FromYamlString("kernel:\n  appName: cs_consumer\n"))
            {
                config.Link<CsConsumer.Package>();
                config.Add(new Owner("owner"));
                config.Add(new Reader("reader"));
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    return kernel.Join();
                }
            }
        }
    }

    internal sealed class CounterImpl : Counter.Base
    {
        internal CounterImpl(string name)
            : base(name)
        {
        }

        protected override void Update(RunContext context)
        {
            Value = Value + 1;
        }
    }

    internal sealed class Owner : Component
    {
        private Source _bus;

        internal Owner(string name)
            : base(name, new ComponentOptions { Group = 3U, CycleTime = Duration.FromHertz(20.0) })
        {
        }

        protected override void OnRunStarting(RunContext context)
        {
            _bus = context.Source("local.consumer");
            _bus.Add(new CounterImpl("counter"));
        }
    }

    internal sealed class Reader : Component
    {
        private Counter.Subscription _counters;
        private bool _done;

        internal Reader(string name)
            : base(name, new ComponentOptions { Group = 4U, CycleTime = Duration.FromHertz(20.0) })
        {
        }

        protected override void OnRunStarting(RunContext context)
        {
            _counters = Counter.Subscribe(context, "SELECT cs_consumer.Counter FROM local.consumer");
        }

        protected override void OnCycle(Cycle cycle)
        {
            Counter counter;
            if (!_done && _counters.TryGet("counter", out counter) && counter.Value >= 3)
            {
                _done = true;
                Console.WriteLine(Name + ": the counter reached 3");
                RequestStop(0);
            }
        }
    }
}
