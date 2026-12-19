// === OwnedCurrentTests.cs ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using NUnit.Framework;
using Sen.Impl;

namespace Sen.Model.Tests
{
    // The runtime's own read of an owned object's current value, what extrapolating the published value starts from:
    // the last commit's value while a next one is staged, the staged one once the owner has committed.
    [TestFixture]
    public sealed class OwnedCurrentTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_owned_current\n";

        // While a new cruise speed is staged the current value is the add's commit, the property reads the staged
        // one, and after the owner's commit the current value is the staged one; a static reads its one value.
        [Test]
        [Timeout(120000)]
        public void TheCurrentValueIsTheLastCommitWhileTheNextIsStaged()
        {
            CurrentReader owner = new CurrentReader("owner");
            KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
            });

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(owner.CurrentWhileStaged, Is.EqualTo(120.0), "the add's commit published 120");
            Assert.That(owner.NextWhileStaged, Is.EqualTo(300.0), "the property reads what this cycle staged");
            Assert.That(owner.CurrentAfterCommit, Is.EqualTo(300.0), "the owner's commit published the 300");
            Assert.That(owner.Model, Is.EqualTo("visible"), "a static property reads its one value");
        }
    }

    // Publishes one drone at 120, stages 300 in its second cycle and reads both values there, then the current one
    // in its third.
    internal sealed class CurrentReader : TestComponent
    {
        private FleetDrone drone_;
        private uint cruiseSpeed_;
        private uint model_;
        private int cycles_;

        internal CurrentReader(string name)
            : base(name, 3U)
        {
        }

        internal double CurrentWhileStaged { get; private set; } = double.NaN;

        internal double NextWhileStaged { get; private set; } = double.NaN;

        internal double CurrentAfterCommit { get; private set; } = double.NaN;

        internal string Model { get; private set; }

        internal override string Describe()
        {
            return cycles_ + " cycles" + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                cruiseSpeed_ = MemberIds.Property(NativeApi, "cruiseSpeed");
                model_ = MemberIds.Property(NativeApi, "model");
                drone_ = new FleetDrone("d-1", "visible");
                drone_.CruiseSpeed = 120.0;
                context.Source("local.own").Add(drone_);
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                cycles_++;
                if (cycles_ == 2)
                {
                    drone_.CruiseSpeed = 300.0;
                    CurrentWhileStaged = Float64(drone_.Current(cruiseSpeed_));
                    NextWhileStaged = drone_.CruiseSpeed.Value;
                    Model = Decode.Utf8(drone_.Current(model_));
                }
                else if (cycles_ == 3)
                {
                    CurrentAfterCommit = Float64(drone_.Current(cruiseSpeed_));
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        private static double Float64(byte[] bytes)
        {
            WireCursor wire = new WireCursor(bytes, 0, bytes.Length);
            return wire.ReadFloat64();
        }
    }
}
