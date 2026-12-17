// === SpatialWriterTests.cs ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using NUnit.Framework;
using Rpr;
using Sen.Impl;
using Sen.Util;

namespace Sen.Model.Tests
{
    // The RPR spatial as the C# writer writes it, every alternative, against bytes built here by hand: Sen's variant is
    // a u32 key then its alternative, a struct its fields in the RPR file's order, a bool one byte, numbers
    // little-endian. Each is then staged on a drone and read back as Sen's own writer writes what it took.
    [TestFixture]
    public sealed class SpatialWriterTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_spatial_writer\n";

        // Each of the nine alternatives is written as the bytes Sen encodes it as.
        [Test]
        public void EveryAlternativeIsWrittenAsSenEncodesIt()
        {
            for (uint key = 0; key < SpatialValues.Alternatives; key++)
            {
                WireWriter wire = new WireWriter(64);
                SpatialValues.Alternative(key).WriteTo(ref wire);
                Assert.That(wire.ToArray(), Is.EqualTo(SpatialValues.Encoded(key)), "alternative " + key);
            }
        }

        // Each alternative staged on a published drone reads back, as the C library stored it, byte for byte.
        [Test]
        [Timeout(120000)]
        public void EveryAlternativeStagesOnADroneAndReadsBackUnchanged()
        {
            SpatialStager owner = new SpatialStager("stager");
            KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
            });

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            for (uint key = 0; key < SpatialValues.Alternatives; key++)
            {
                Assert.That(owner.ReadBack(key), Is.EqualTo(SpatialValues.Encoded(key)), "alternative " + key);
            }
        }
    }

    // A drone whose staged spatial a test reads as bytes.
    internal sealed class SpatialDrone : FleetDrone
    {
        internal SpatialDrone(string name)
            : base(name, "visible")
        {
        }

        internal byte[] StagedBytes(uint propertyId)
        {
            return Staged(propertyId);
        }
    }

    // Publishes one drone, stages one alternative a cycle and reads it back in the same cycle.
    internal sealed class SpatialStager : TestComponent
    {
        private readonly object lock_ = new object();
        private readonly Dictionary<uint, byte[]> readBack_ = new Dictionary<uint, byte[]>();
        private SpatialDrone drone_;
        private uint spatial_;
        private uint next_;

        internal SpatialStager(string name)
            : base(name, 3U)
        {
        }

        internal byte[] ReadBack(uint key)
        {
            lock (lock_)
            {
                byte[] bytes;
                return readBack_.TryGetValue(key, out bytes) ? bytes : null;
            }
        }

        internal override string Describe()
        {
            return next_ + " alternatives staged" + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                spatial_ = MemberIds.Property(NativeApi, "spatial");
                drone_ = new SpatialDrone("s-1");
                context.Source("local.spatial").Add(drone_);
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
                if (next_ >= SpatialValues.Alternatives || Failure != null)
                {
                    return;
                }
                drone_.Spatial = SpatialValues.Alternative(next_);
                lock (lock_)
                {
                    readBack_[next_] = drone_.StagedBytes(spatial_);
                }
                if (++next_ == SpatialValues.Alternatives)
                {
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }
    }
}
