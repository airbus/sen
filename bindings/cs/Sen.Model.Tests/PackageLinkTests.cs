// === PackageLinkTests.cs =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using NUnit.Framework;
using Airfield;
using Sen.Impl;

namespace Sen.Model.Tests
{
    // A model's glue, linked from C#: its classes reach a kernel whose configuration imports no package, and a model
    // assembly whose token is not its glue's is refused before anything is linked.
    [TestFixture]
    public sealed class PackageLinkTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_link\n";

        // A model linked from C# gives a kernel whose configuration imports no package its classes: a subscription to
        // one of them is taken.
        [Test]
        [Timeout(120000)]
        public void ALinkedModelsClassesReachAKernelThatImportsNothing()
        {
            DroneSubscriber subscriber = new DroneSubscriber("subscriber");
            KernelRun.Run(Yaml, subscriber, subscriber.WaitUntilDone, subscriber.Describe, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
            });
            Assert.That(subscriber.Failure, Is.Null, subscriber.Failure);
        }

        // A model assembly whose contract token is not the one its glue was generated with is refused at Link.
        [Test]
        public void AModelWhoseTokenIsNotItsGluesIsRefused()
        {
            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                SenException refused = Assert.Throws<SenException>(() => config.Link<Mismatched>());
                Assert.That(refused.Kind, Is.EqualTo(SenErrorKind.Refused));
                Assert.That(refused.Message, Does.Contain("not the one this package's glue was generated with"));
            }
        }

        // The airfield package under a token one bit away from the one its assembly carries.
        private sealed class Mismatched : ModelPackage
        {
            public override string PackageName
            {
                get { return "airfield"; }
            }

            public override ulong ContractToken
            {
                get { return new Airfield.Package().ContractToken ^ 1UL; }
            }
        }
    }

    // Opens a subscription to airfield.Drone as the run starts. The C library refuses one to a class the kernel
    // lacks, so it is taken only when the link gave the kernel the class.
    internal sealed class DroneSubscriber : TestComponent
    {
        private Drone.Subscription drones_;
        private volatile bool subscribed_;

        internal DroneSubscriber(string name)
            : base(name, 4U)
        {
        }

        internal override string Describe()
        {
            return Failure ?? (subscribed_ ? "subscribed" : "not subscribed yet");
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM link.air");
                subscribed_ = true;
                Done();
            }
            catch (Exception e)
            {
                Fail("the subscription was refused: " + e.Message);
            }
        }

        protected override void OnRunEnded()
        {
            drones_?.Dispose();
        }
    }
}
