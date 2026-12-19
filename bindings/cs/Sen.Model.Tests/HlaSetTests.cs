// === HlaSetTests.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using NUnit.Framework;

namespace Sen.Model.Tests
{
    // The HLA set every FOM model shares is one assembly's, Sen.Hla. A project that links two FOM models names its
    // types once, and the root class reads the objects of whichever linked model publishes them.
    [TestFixture]
    public sealed class HlaSetTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_hla_set\n";

        // The optional string of the HLA set is Sen.Hla's alone, though this project links two FOM models, Airfield.Fom
        // and SiteExtension: a copy of the set in each would define it twice and this file would not compile.
        [Test]
        public void TwoFomModelsShareOneOptionalString()
        {
            Sen.Hla.MaybeString value = new Sen.Hla.MaybeString("present");

            Assert.That(value.HasValue, Is.True);
            Assert.That(typeof(Sen.Hla.MaybeString).Assembly.GetName().Name, Is.EqualTo("Sen.Hla"));
        }

        // The C# fleet's drones and NETN aircraft are FOM objects; a subscription to the root class reads every one,
        // its package found at run time among the linked models.
        [Test]
        [Timeout(120000)]
        public void TheRootClassReadsTheObjectsOfALinkedFomModel()
        {
            HarnessFleetSetup setup = new HarnessFleetSetup();
            HarnessFleet fleet = new HarnessFleet("fleet", setup);
            RootReader reader = new RootReader("reader", setup.Bus, (int)(setup.Count + setup.NetnCount));

            KernelRun.Run(Yaml, reader, reader.WaitUntilDone, () => reader.Describe() + "; fleet: " + fleet.Describe(),
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                              config.Add(fleet);
                          });

            Assert.That(fleet.Failure, Is.Null, fleet.Describe());
            Assert.That(reader.Failure, Is.Null, reader.Describe());
        }

        // Reads the root class's subscription until it holds every object the fleet publishes.
        private sealed class RootReader : TestComponent
        {
            private readonly string bus_;
            private readonly int expected_;
            private Sen.Hla.ObjectRoot.Subscription roots_;
            private int count_;

            internal RootReader(string name, string bus, int expected)
                : base(name, 4U)
            {
                bus_ = bus;
                expected_ = expected;
            }

            internal override string Describe()
            {
                return "root objects read " + Volatile.Read(ref count_) + " of " + expected_
                       + (Failure == null ? string.Empty : ", failed: " + Failure);
            }

            protected override void OnRunStarting(RunContext context)
            {
                roots_ = Sen.Hla.ObjectRoot.Subscribe(context, "SELECT hla.ObjectRoot FROM " + bus_);
            }

            protected override void OnCycle(Cycle cycle)
            {
                try
                {
                    Volatile.Write(ref count_, roots_.Objects.Count);
                    if (roots_.Objects.Count == expected_)
                    {
                        Done();
                    }
                }
                catch (Exception failure)
                {
                    Fail(failure.ToString());
                }
            }
        }
    }
}
