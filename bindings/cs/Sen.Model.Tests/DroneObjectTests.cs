// === DroneObjectTests.cs =============================================================================================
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
    // A drone of the C++ fleet read as C++ reads one, through the object: its name, and every property the same
    // value its row holds, the fleet's own drone number being in both. One run of the reader serves every test here.
    [TestFixture]
    public sealed class DroneObjectTests
    {
        private ObjectReader reader_;

        [OneTimeSetUp]
        public void RunTheReaderBesideTheFleet()
        {
            reader_ = new ObjectReader("reader");
            CppFleet.RunBeside(false, reader_, reader_.WaitUntilDone, reader_.Describe);
            Assert.That(reader_.Failure, Is.Null, reader_.Failure);
        }

        // Each visible drone's object carries the name the fleet gave it and the values of its row, property by
        // property.
        [Test]
        public void AnObjectReadsItsNameAndItsPropertiesAsItsRowHoldsThem()
        {
            Assert.That(reader_.Names, Is.EquivalentTo(new[] { "7-0", "7-1" }),
                        "the fleet's names of its visible drones");
            Assert.That(reader_.Compared, Is.GreaterThan(0), "no object was compared with its row");
        }

        // An object kept from the first cycle it was seen in reads each later commit of its drone.
        [Test]
        public void AnObjectKeptAcrossCyclesReadsItsObjectsLatestValues()
        {
            Assert.That(reader_.KeptAdvances, Is.GreaterThanOrEqualTo(DroneReader.AdvancesWanted),
                        "the object kept from the first cycle never read a later commit");
        }

        // Each arrival's id finds its object, an id no object carries finds none, and the kept object is found again
        // by name as an equal object and the same dictionary key.
        [Test]
        public void AnArrivalsIdFindsItsObjectAndEqualObjectsAreOneKey()
        {
            Assert.That(reader_.Arrivals, Is.EquivalentTo(new[] { "7-0", "7-1" }), "each arrival, found by its id");
            Assert.That(reader_.FoundAgain, Is.GreaterThan(0), "the kept object was never found again by its name");
            Assert.That(reader_.UnknownFound, Is.False, "an id no object carries found one");
        }
    }

    // Reads the visible drones as objects every cycle, against their rows, until an object kept from the first cycle
    // has read enough later commits.
    internal sealed class ObjectReader : TestComponent
    {
        private readonly object lock_ = new object();
        private readonly HashSet<string> names_ = new HashSet<string>();
        private readonly List<string> arrivals_ = new List<string>();
        private readonly Dictionary<Drone, string> byObject_ = new Dictionary<Drone, string>();
        private Drone.Subscription drones_;
        private Drone kept_;
        private bool keeping_;
        private TimeStamp keptCommit_;
        private int compared_;
        private int keptAdvances_;
        private int foundAgain_;
        private bool unknownFound_;
        private int cycles_;

        internal ObjectReader(string name)
            : base(name, 4U)
        {
        }

        internal string[] Names { get { lock (lock_) { return new List<string>(names_).ToArray(); } } }

        internal string[] Arrivals { get { lock (lock_) { return arrivals_.ToArray(); } } }

        internal int Compared { get { lock (lock_) { return compared_; } } }

        internal int KeptAdvances { get { lock (lock_) { return keptAdvances_; } } }

        internal int FoundAgain { get { lock (lock_) { return foundAgain_; } } }

        internal bool UnknownFound { get { lock (lock_) { return unknownFound_; } } }

        internal override string Describe()
        {
            lock (lock_)
            {
                return cycles_ + " cycles, " + compared_ + " compared, " + names_.Count + " names, kept advanced "
                       + keptAdvances_ + (Failure == null ? string.Empty : ", failed: " + Failure);
            }
        }

        protected override void OnRunStarting(RunContext context)
        {
            drones_ = Drone.Subscribe(context, CppFleet.VisibleQuery);
        }

        protected override void OnCycle(Cycle cycle)
        {
            lock (lock_)
            {
                try
                {
                    cycles_++;
                    Arrive();
                    Compare();
                    Keep();
                }
                catch (Exception e)
                {
                    Fail("the read threw: " + e);
                }
                if (keptAdvances_ >= DroneReader.AdvancesWanted && names_.Count >= CppFleet.Visible)
                {
                    Done();
                }
            }
        }

        // Every id of this cycle's arrivals finds its object, and an id nothing carries finds none.
        private void Arrive()
        {
            foreach (ObjectId arrived in drones_.Added)
            {
                Drone drone;
                if (!drones_.TryGet(arrived, out drone) || drone.Id != arrived)
                {
                    Fail("the arrival " + arrived + " did not find its object");
                    return;
                }
                arrivals_.Add(drone.Name);
            }
            Drone none;
            unknownFound_ = unknownFound_ || drones_.TryGet(new ObjectId(0xFFFFFFF1U), out none);
        }

        // The object at each place against the row at the same place, property by property.
        private void Compare()
        {
            ReadOnlySpan<Drone.Row> rows = drones_.Rows;
            for (int i = 0; i < drones_.Objects.Count; i++)
            {
                Drone drone = drones_.Objects[i];
                ref readonly Drone.Row row = ref rows[i];
                double z = Z(row.Spatial);
                string expected = CppFleet.ProducerId + "-" + (int)z;
                if (drone.Name != expected || !drone.IsAlive)
                {
                    Fail("the drone numbered " + z + " is named " + drone.Name + ", alive " + drone.IsAlive);
                    return;
                }
                if (drone.Model != row.Model || drone.State != row.State
                    || drone.CruiseSpeed.Value != row.CruiseSpeed.Value || drone.Autopilot != row.Autopilot
                    || drone.LastCommitTime != row.CommitTime || Z(drone.Spatial) != z
                    || drone.Spatial.Kind != row.Spatial.Kind
                    || drone.EntityType.EntityKind != row.EntityType.EntityKind
                    || drone.ForceIdentifier != row.ForceIdentifier || drone.IsConcealed != row.IsConcealed)
                {
                    Fail(drone.Name + " and its row differ: model " + drone.Model + "/" + row.Model + ", state "
                         + drone.State + "/" + row.State + ", commit " + drone.LastCommitTime + "/" + row.CommitTime);
                    return;
                }
                names_.Add(drone.Name);
                compared_++;
            }
        }

        // One object kept from the first cycle it was seen in: found again by name as an equal object and the same
        // dictionary key, and reading later commits as its drone goes on.
        private void Keep()
        {
            if (!keeping_)
            {
                if (drones_.Objects.Count == 0)
                {
                    return;
                }
                kept_ = drones_.Objects[0];
                keptCommit_ = kept_.LastCommitTime;
                byObject_[kept_] = kept_.Name;
                keeping_ = true;
                return;
            }
            Drone again;
            string name;
            if (!drones_.TryGet(kept_.Name, out again) || again != kept_ || !again.Equals(kept_)
                || !byObject_.TryGetValue(again, out name) || name != kept_.Name)
            {
                Fail("the kept object was not found again as itself");
                return;
            }
            foundAgain_++;
            foreach (Drone other in drones_.Objects)
            {
                if (other.Id != kept_.Id && other == kept_)
                {
                    Fail("two different drones compare equal");
                    return;
                }
            }
            if (kept_.LastCommitTime != keptCommit_)
            {
                keptCommit_ = kept_.LastCommitTime;
                keptAdvances_++;
            }
        }

        private static double Z(SpatialVariantStruct spatial)
        {
            return spatial.Kind == SpatialVariantStruct.Kinds.SpatialFPStruct1
                     ? spatial.SpatialFPStruct1.WorldLocation.Z.Value
                     : spatial.SpatialStaticStruct.WorldLocation.Z.Value;
        }
    }
}
