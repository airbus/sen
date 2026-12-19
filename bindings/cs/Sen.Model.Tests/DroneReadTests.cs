// === DroneReadTests.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using NUnit.Framework;
using Airfield;
using Rpr;

namespace Sen.Model.Tests
{
    // The harness's C++ fleet and a C# reader in one kernel: the reader checks each row it reads against the functions
    // of the drone and the cycle the fleet stages (see CppFleet).
    [TestFixture]
    public sealed class DroneReadTests
    {
        // The visible query selects the fleet's visible drones and no other, and each reads through the generated row
        // as the fleet staged it, cycle after cycle.
        [Test]
        [Timeout(120000)]
        public void TheFleetsDronesReadThroughTheGeneratedRows()
        {
            DroneReader reader = Run(false);

            Assert.That(reader.Failure, Is.Null, reader.Failure);
            Assert.That(reader.MostSeen, Is.EqualTo(CppFleet.Visible),
                        "the query selects the visible drones and no other");
            Assert.That(reader.ZSeen, Is.EquivalentTo(new[] { 0.0, 1.0 }), "each visible drone, by its index");
            Assert.That(reader.KindsSeen, Is.EquivalentTo(new[] { SpatialVariantStruct.Kinds.SpatialFPStruct1 }));
            Assert.That(reader.FewestAdvances, Is.GreaterThanOrEqualTo(DroneReader.AdvancesWanted),
                        "every drone's sequence moved on while it was read");
        }

        // The other alternative, which the fleet stages when it is built with staticSpatial: the key-0 alternative
        // decodes into its own field, so the kind is read from the wire and not assumed.
        [Test]
        [Timeout(120000)]
        public void TheStaticAlternativeReadsAsItself()
        {
            DroneReader reader = Run(true);

            Assert.That(reader.Failure, Is.Null, reader.Failure);
            Assert.That(reader.MostSeen, Is.EqualTo(CppFleet.Visible));
            Assert.That(reader.KindsSeen, Is.EquivalentTo(new[] { SpatialVariantStruct.Kinds.SpatialStaticStruct }));
            Assert.That(reader.FewestAdvances, Is.GreaterThanOrEqualTo(DroneReader.AdvancesWanted));
        }

        private static DroneReader Run(bool staticSpatial)
        {
            DroneReader reader = new DroneReader("reader");
            CppFleet.RunBeside(staticSpatial, reader, reader.WaitUntilDone, reader.Describe);
            return reader;
        }
    }

    // Reads the visible drones every cycle until each one's sequence moved on often enough, checking every row.
    internal sealed class DroneReader : TestComponent
    {
        // How many commits of each drone a reader of the fleet sees before it is done.
        internal const int AdvancesWanted = 5;

        private readonly object lock_ = new object();
        private readonly Dictionary<double, ulong> lastSequence_ = new Dictionary<double, ulong>();
        private readonly Dictionary<double, int> advances_ = new Dictionary<double, int>();
        private readonly HashSet<SpatialVariantStruct.Kinds> kinds_ = new HashSet<SpatialVariantStruct.Kinds>();
        private Drone.Subscription drones_;
        private int mostSeen_;
        private int cycles_;

        internal DroneReader(string name)
            : base(name, 4U)
        {
        }

        internal int MostSeen { get { lock (lock_) { return mostSeen_; } } }

        internal double[] ZSeen { get { lock (lock_) { return new List<double>(lastSequence_.Keys).ToArray(); } } }

        internal SpatialVariantStruct.Kinds[] KindsSeen
        {
            get { lock (lock_) { return new List<SpatialVariantStruct.Kinds>(kinds_).ToArray(); } }
        }

        internal int FewestAdvances
        {
            get
            {
                lock (lock_)
                {
                    int fewest = advances_.Count < CppFleet.Visible ? 0 : int.MaxValue;
                    foreach (int count in advances_.Values)
                    {
                        fewest = Math.Min(fewest, count);
                    }
                    return fewest;
                }
            }
        }

        internal override string Describe()
        {
            lock (lock_)
            {
                return cycles_ + " cycles, at most " + mostSeen_ + " drones, fewest advances " + FewestAdvances
                       + (Failure == null ? string.Empty : ", failed: " + Failure);
            }
        }

        protected override void OnRunStarting(RunContext context)
        {
            drones_ = Drone.Subscribe(context, CppFleet.VisibleQuery);
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                Look();
            }
            catch (Exception e)
            {
                Fail("the read threw: " + e);
            }
        }

        private void Look()
        {
            lock (lock_)
            {
                cycles_++;
                mostSeen_ = Math.Max(mostSeen_, drones_.Count);
                ReadOnlySpan<Drone.Row> rows = drones_.Rows;
                for (int i = 0; i < rows.Length; i++)
                {
                    Check(in rows[i]);
                }
                if (Failure != null || FewestAdvances >= AdvancesWanted)
                {
                    Done();
                }
            }
        }

        private void Check(in Drone.Row row)
        {
            if (row.Model != "visible")
            {
                Fail("a row of the visible query carries the model \"" + row.Model + "\"");
                return;
            }
            SpatialVariantStruct spatial = row.Spatial;
            kinds_.Add(spatial.Kind);
            WorldLocationStruct location;
            switch (spatial.Kind)
            {
                case SpatialVariantStruct.Kinds.SpatialFPStruct1:
                    location = spatial.SpatialFPStruct1.WorldLocation;
                    CheckMotion(spatial.SpatialFPStruct1, (ulong)location.X.Value);
                    break;
                case SpatialVariantStruct.Kinds.SpatialStaticStruct:
                    location = spatial.SpatialStaticStruct.WorldLocation;
                    break;
                default:
                    Fail("the fleet stages no alternative " + spatial.Kind);
                    return;
            }

            double x = location.X.Value;
            ulong sequence = (ulong)x;
            if (x != sequence || location.Y.Value != CppFleet.ProducerId || location.Z.Value < 0.0
                || location.Z.Value >= CppFleet.Visible || location.Z.Value != Math.Floor(location.Z.Value))
            {
                Fail("a world location the fleet never staged: " + x + ", " + location.Y.Value + ", "
                     + location.Z.Value);
                return;
            }

            double z = location.Z.Value;
            ulong last;
            if (lastSequence_.TryGetValue(z, out last))
            {
                if (sequence < last)
                {
                    Fail("drone " + z + " went back from " + last + " to " + sequence);
                    return;
                }
                if (sequence > last)
                {
                    int count;
                    advances_.TryGetValue(z, out count);
                    advances_[z] = count + 1;
                }
            }
            lastSequence_[z] = sequence;
        }

        // The fleet's functions of the sequence, as bindings/test/harness/src/document.cpp computes them.
        private void CheckMotion(in SpatialFPStruct moving, ulong sequence)
        {
            float psi = (sequence % 4096UL) / 4096.0F;
            float theta = ((sequence * 3UL) % 4096UL) / 4096.0F;
            float phi = ((sequence * 7UL) % 4096UL) / 4096.0F;
            float xVelocity = sequence % 256UL;
            if (moving.Orientation.Psi.Value != psi || moving.Orientation.Theta.Value != theta
                || moving.Orientation.Phi.Value != phi)
            {
                Fail("orientation at sequence " + sequence + " is " + moving.Orientation.Psi.Value + ", "
                     + moving.Orientation.Theta.Value + ", " + moving.Orientation.Phi.Value);
            }
            if (moving.VelocityVector.XVelocity.Value != xVelocity || moving.VelocityVector.YVelocity.Value != 1.0F
                || moving.VelocityVector.ZVelocity.Value != 2.0F)
            {
                Fail("velocity at sequence " + sequence + " is " + moving.VelocityVector.XVelocity.Value + ", "
                     + moving.VelocityVector.YVelocity.Value + ", " + moving.VelocityVector.ZVelocity.Value);
            }
        }
    }
}
