// === ExportDeath.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.IO;
using System.Threading;
using Airfield;

namespace Sen.Harness.Host
{
    // A pipeline builds a C# drone from its YAML entry whose hook or handler throws. Sen ends the process, as for a C++
    // object; each mode writes "still alive" only if the process outlives the throw.
    internal static class ExportDeath
    {
        // Long against the cycle, so the process has ended long before unless the throw did not end it.
        private static readonly TimeSpan Wait = TimeSpan.FromSeconds(30);

        // The drone's update throws.
        internal static int Run(string yaml)
        {
            return OutliveTheWait(yaml, (name, statics) => new ThrowingDrone(name, statics));
        }

        // A pipeline builds a C# drone that builds two of its own in Registered; at the stop the first one's
        // Unregistered throws, which ends the process once the second one's has run.
        internal static int RunChildDeath(string yaml)
        {
            using (KernelConfig config = Exporting(yaml, (name, statics) => new ParentDrone(name, statics)))
            using (Kernel kernel = Kernel.Create(config))
            {
                kernel.Start();
                if (!ChildDrone.WaitUntilBothRegistered(Wait))
                {
                    Console.WriteLine("the children were not registered within " + Wait);
                }
                kernel.RequestStop(0);
                kernel.Join();
                Console.WriteLine("still alive after the stop");
            }
            return 0;
        }

        // A pipeline builds a C# drone that registers for its own event and raises it; the handler throws, which ends
        // the process at the drone's next update.
        internal static int RunHandlerDeath(string yaml)
        {
            return OutliveTheWait(yaml, (name, statics) => new HandlerDrone(name, statics));
        }

        // A pipeline builds a C# drone that publishes a child under its own name; Sen refuses the child, and the
        // refusal callback throws, which ends the process at the drone's next update.
        internal static int RunRefusalDeath(string yaml)
        {
            return OutliveTheWait(yaml, (name, statics) => new RefusingDrone(name, statics));
        }

        // A pipeline builds a C# drone that builds one of its own in Registered; the child's Update throws, which ends
        // the process, as a C++ child's throw does.
        internal static int RunChildUpdateDeath(string yaml)
        {
            return OutliveTheWait(yaml, (name, statics) => new UpdatingParentDrone(name, statics));
        }

        private static int OutliveTheWait<T>(string yaml, Func<string, Drone.Statics, T> factory)
            where T : Drone.Base
        {
            using (KernelConfig config = Exporting(yaml, factory))
            using (Kernel kernel = Kernel.Create(config))
            {
                kernel.Start();
                Thread.Sleep(Wait);
                Console.WriteLine("still alive after " + Wait);
                kernel.RequestStop(0);
                kernel.Join();
            }
            return 0;
        }

        // The configuration's pipeline builds its entry from the class exported here.
        private static KernelConfig Exporting<T>(string yaml, Func<string, Drone.Statics, T> factory)
            where T : Drone.Base
        {
            KernelConfig config = KernelConfig.FromYamlString(File.ReadAllText(yaml));
            config.Link<Airfield.Fom.Package>();
            config.Link<Airfield.Package>().Drone.Export<T>(factory);
            return config;
        }
    }

    // A drone whose methods answer plainly, for the drones here that throw from a hook and need no method body.
    internal abstract class PlainDrone : Drone.Base
    {
        protected PlainDrone(string name, Drone.Statics statics)
            : base(name, statics.EntityType, statics.EntityIdentifier, statics.AlternateEntityType, statics.Model)
        {
        }

        protected override string DescribeImpl(string prefix, bool @fixed)
        {
            return prefix;
        }

        protected override bool TakeOffImpl(TimeStamp at)
        {
            return false;
        }
    }

    // Builds two drones of its own in Registered and publishes them on its bus: the first's Unregistered throws.
    internal sealed class ParentDrone : PlainDrone
    {
        private readonly Drone.Statics statics_;

        internal ParentDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
            statics_ = statics;
        }

        protected override void Registered(RunContext context)
        {
            Source source = context.Source("sim.childdeath");
            source.Add(new ChildDrone("thrower-child", statics_, true));
            source.Add(new ChildDrone("sibling-child", statics_, false));
        }
    }

    internal sealed class ChildDrone : PlainDrone
    {
        private static readonly CountdownEvent Registrations = new CountdownEvent(2);
        private readonly bool throws_;

        internal ChildDrone(string name, Drone.Statics statics, bool throws)
            : base(name, statics)
        {
            throws_ = throws;
        }

        // Both children are on their bus, so the stop removes both. The process runs this mode once.
        internal static bool WaitUntilBothRegistered(TimeSpan patience)
        {
            return Registrations.Wait(patience);
        }

        protected override void Registered(RunContext context)
        {
            Registrations.Signal();
        }

        protected override void Unregistered(RunContext context)
        {
            if (throws_)
            {
                throw new InvalidOperationException("the child's unregistered threw");
            }
            Console.WriteLine("the sibling's unregistered ran");
            Console.Out.Flush();
        }
    }

    // Builds one drone of its own in Registered, whose Update throws.
    internal sealed class UpdatingParentDrone : PlainDrone
    {
        private readonly Drone.Statics statics_;

        internal UpdatingParentDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
            statics_ = statics;
        }

        protected override void Registered(RunContext context)
        {
            context.Source("sim.childupdate").Add(new UpdateThrowingChild("update-thrower", statics_));
        }
    }

    internal sealed class UpdateThrowingChild : PlainDrone
    {
        internal UpdateThrowingChild(string name, Drone.Statics statics)
            : base(name, statics)
        {
        }

        protected override void Update(RunContext context)
        {
            throw new InvalidOperationException("the child's update threw");
        }
    }

    // Finds itself through its own subscription, registers for its arrivals with a handler that throws, and arrives.
    internal sealed class HandlerDrone : PlainDrone
    {
        private Drone.Subscription self_;
        private IDisposable arrivals_;

        internal HandlerDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
        }

        protected override void Update(RunContext context)
        {
            if (self_ == null)
            {
                self_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM sim.handlerdeath");
                return;
            }
            if (arrivals_ != null)
            {
                return;
            }
            foreach (Drone drone in self_.Objects)
            {
                arrivals_ = drone.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) =>
                    throw new InvalidOperationException("the drone's handler threw"));
                Arrived("runway", context.Time, Emit.OnCommit);
                return;
            }
        }
    }

    internal sealed class ThrowingDrone : PlainDrone
    {
        internal ThrowingDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
        }

        protected override void Update(RunContext context)
        {
            throw new InvalidOperationException("the drone's update threw");
        }
    }

    // Publishes a child under its own name on its own bus, which Sen refuses; the refusal callback throws.
    internal sealed class RefusingDrone : PlainDrone
    {
        private readonly Drone.Statics statics_;

        internal RefusingDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
            statics_ = statics;
        }

        protected override void Registered(RunContext context)
        {
            NativeObject[] namesake = { new Namesake(Name, statics_) };
            context.Source("sim.refusaldeath").Add(namesake, refusal =>
                throw new InvalidOperationException("the refusal callback threw"));
        }

        private sealed class Namesake : PlainDrone
        {
            internal Namesake(string name, Drone.Statics statics)
                : base(name, statics)
            {
            }
        }
    }
}
