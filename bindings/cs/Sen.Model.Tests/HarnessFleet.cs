// === HarnessFleet.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using Airfield;
using Netn;
using Rpr;

namespace Sen.Model.Tests
{
    // What a run asks of the fleet: the C++ fleet's static properties.
    internal sealed class HarnessFleetSetup
    {
        internal string Bus { get; set; } = "sim.air";
        internal ulong ProducerId { get; set; } = 1;
        internal ulong Count { get; set; } = 60;
        internal ulong Visible { get; set; } = 20;
        internal ulong NetnCount { get; set; } = 30;
        internal ulong NetnVisible { get; set; } = 10;
        internal ulong PublishHz { get; set; } = 30;

        // A file whose appearance takes the visible drones off their source mid-run, for the tests of a call on a
        // removed object; null for none.
        internal string RemoveVisibleSignal { get; set; }
    }

    // The harness's fleet in C#: fleet.cpp, its drones owned here and its NETN aircraft built from the generated Base.
    // It publishes as its run starts, stages every object each cycle, and its counts are read once the kernel joined.
    internal sealed class HarnessFleet : Component
    {
        private const ushort VisibleEntityNumber = 1;
        private const ushort HiddenEntityNumber = 2;
        private const ulong RaiseEvery = 5UL;  // cycles between two raises of arrived on every drone

        private readonly object gate_ = new object();
        private readonly HarnessFleetSetup setup_;
        private readonly List<FleetDrone> drones_ = new List<FleetDrone>();
        private readonly List<NETNAircraft.Base> netn_ = new List<NETNAircraft.Base>();
        private Source bus_;
        private ulong cycle_;
        private ulong commits_;
        private ulong raises_;
        private ulong lastSequence_;  // staged before the add, so the first commit carries 0
        private ulong? requestAppliedAt_;
        private bool visibleRemoved_;
        private string failure_;

        internal HarnessFleet(string name, HarnessFleetSetup setup)
            : base(name, new ComponentOptions
            {
                Group = 3U, CycleTime = new Duration(1000000000L / (long)setup.PublishHz)
            })
        {
            setup_ = setup;
        }

        internal HarnessFleetSetup Setup
        {
            get { return setup_; }
        }

        internal string Failure
        {
            get { lock (gate_) { return failure_; } }
        }

        internal ulong Commits
        {
            get { lock (gate_) { return commits_; } }
        }

        internal ulong RaisesPerDrone
        {
            get { lock (gate_) { return raises_; } }
        }

        internal ulong? RequestAppliedAt
        {
            get { lock (gate_) { return requestAppliedAt_; } }
        }

        internal ulong DronesPublished
        {
            get { lock (gate_) { return (ulong)drones_.Count; } }
        }

        internal ulong NetnPublished
        {
            get { lock (gate_) { return (ulong)netn_.Count; } }
        }

        internal ulong RequestsSeen
        {
            get
            {
                lock (gate_)
                {
                    ulong seen = 0;
                    foreach (FleetDrone drone in drones_)
                    {
                        seen += drone.RequestsSeen;
                    }
                    return seen;
                }
            }
        }

        internal ulong RequestsRefused
        {
            get
            {
                lock (gate_)
                {
                    ulong refused = 0;
                    foreach (FleetDrone drone in drones_)
                    {
                        refused += drone.RequestsRefused;
                    }
                    return refused;
                }
            }
        }

        internal string Describe()
        {
            lock (gate_)
            {
                return cycle_ + " cycles, " + drones_.Count + " drones, " + netn_.Count + " NETN aircraft"
                       + (failure_ == null ? string.Empty : ", failed: " + failure_);
            }
        }

        // fleet.cpp's registered: everything staged for sequence 0 before the add, so the first commit carries it.
        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                lock (gate_)
                {
                    bus_ = context.Source(setup_.Bus);
                    for (ulong i = 0; i < setup_.Count; i++)
                    {
                        string name = setup_.ProducerId + "-" + i;
                        string model = i < setup_.Visible ? "visible" : "hidden";
                        FleetDrone drone = new FleetDrone(name, model);
                        StageSpatial(drone, i, 0);
                        drones_.Add(drone);
                    }
                    for (ulong i = 0; i < setup_.NetnCount; i++)
                    {
                        NETNAircraft.Base aircraft = NewAircraft(i);
                        StageSpatial(aircraft, i, 0);
                        StageNetn(aircraft, i, 0);
                        netn_.Add(aircraft);
                    }
                    bus_.Add(drones_, Refused);
                    bus_.Add(netn_, Refused);
                }
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }

        // fleet.cpp's update: the cycle's sequence staged on every object.
        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                lock (gate_)
                {
                    if (failure_ != null)
                    {
                        return;
                    }
                    cycle_++;
                    ulong sequence = cycle_;
                    if (!visibleRemoved_ && setup_.RemoveVisibleSignal != null
                        && File.Exists(setup_.RemoveVisibleSignal))
                    {
                        bus_.Remove(drones_.GetRange(0, (int)setup_.Visible));
                        visibleRemoved_ = true;
                    }
                    NoteAcceptedCommit();
                    for (int i = visibleRemoved_ ? (int)setup_.Visible : 0; i < drones_.Count; i++)
                    {
                        StageSpatial(drones_[i], (ulong)i, sequence);
                    }
                    for (int i = 0; i < netn_.Count; i++)
                    {
                        StageSpatial(netn_[i], (ulong)i, sequence);
                        StageNetn(netn_[i], (ulong)i, sequence);
                    }
                    Raise(cycle.Time);
                    commits_++;
                    lastSequence_ = sequence;
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        // fleet.cpp's noteAcceptedCommit: a drone's committed cruise speed is what the last commit carried, and that
        // commit carried lastSequence_.
        private void NoteAcceptedCommit()
        {
            if (requestAppliedAt_.HasValue)
            {
                return;
            }
            foreach (FleetDrone drone in drones_)
            {
                if (drone.CommittedCruiseSpeed == HarnessExpected.AcceptedSpeed)
                {
                    requestAppliedAt_ = lastSequence_;
                    return;
                }
            }
        }

        // fleet.cpp's raise: arrived on every drone every few cycles, the waypoint naming the drone and the raise's
        // number.
        private void Raise(TimeStamp now)
        {
            if (cycle_ % RaiseEvery != 0UL)
            {
                return;
            }
            raises_++;
            for (int i = visibleRemoved_ ? (int)setup_.Visible : 0; i < drones_.Count; i++)
            {
                drones_[i].RaiseArrived(drones_[i].Name + "#" + raises_, now);
            }
        }

        private NETNAircraft.Base NewAircraft(ulong i)
        {
            EntityIdentifierStruct identifier = new EntityIdentifierStruct(
                default(FederateIdentifierStruct), i < setup_.NetnVisible ? VisibleEntityNumber : HiddenEntityNumber);
            byte[] uuid = HarnessExpected.Uuid(setup_.ProducerId, i);
            string callsign = HarnessExpected.Callsign(setup_.ProducerId, i);
            return new NETNAircraft.Base(setup_.ProducerId + "-netn-" + i, default(EntityTypeStruct), identifier,
                                         default(EntityTypeStruct), new UuidArrayOfHLAbyte16(uuid), callsign);
        }

        // x carries the sequence, y the producer and z the object, so a row names where it came from.
        private void StageSpatial(Aircraft.Base aircraft, ulong index, ulong sequence)
        {
            WorldLocationStruct location = new WorldLocationStruct(sequence, setup_.ProducerId, index);
            OrientationStruct orientation = new OrientationStruct(HarnessExpected.Psi(sequence),
                                                                  HarnessExpected.Theta(sequence),
                                                                  HarnessExpected.Phi(sequence));
            VelocityVectorStruct velocity = new VelocityVectorStruct(HarnessExpected.XVelocity(sequence), 1.0F, 2.0F);
            aircraft.Spatial = SpatialVariantStruct.FromSpatialFPStruct1(
                new SpatialFPStruct(location, false, orientation, velocity));
        }

        // The NETN attributes that change with the sequence.
        private void StageNetn(NETNAircraft.Base aircraft, ulong i, ulong s)
        {
            aircraft.Status = (ActiveStatusEnum8)HarnessExpected.Status(s);

            byte[] source = HarnessExpected.SourceUnit(s, i);
            aircraft.SourceUnit = source == null
                                      ? default(MaybeUuidArrayOfHLAbyte16)
                                      : new MaybeUuidArrayOfHLAbyte16(new UuidArrayOfHLAbyte16(source));

            byte[][] embedded = HarnessExpected.EmbeddedUnitList(s);
            aircraft.EmbeddedUnitList = embedded == null ? default(MaybeArrayOfUuid)
                                                         : new MaybeArrayOfUuid(Uuids(embedded));

            ulong? activity = HarnessExpected.Activity(s);
            aircraft.Activity = activity.HasValue
                                    ? new MaybeAggregateMissionEnum16((AggregateMissionEnum16)(short)activity.Value)
                                    : default(MaybeAggregateMissionEnum16);

            aircraft.Route = Route(s, i);

            Alternative destination = HarnessExpected.Destination(s, i, setup_.ProducerId);
            aircraft.Destination = destination == null
                                       ? default(MaybePointVariantStruct)
                                       : new MaybePointVariantStruct(Point(destination));

            string symbol = HarnessExpected.SymbolId(s, i);
            aircraft.SymbolId = symbol == null ? default(Sen.Hla.MaybeString) : new Sen.Hla.MaybeString(symbol);
        }

        // netn_values.cpp's expectedRoute.
        private static MaybePathVariantStruct Route(ulong s, ulong i)
        {
            if (s % 7UL == 0)
            {
                return default(MaybePathVariantStruct);
            }
            if (s % 2UL == 0)
            {
                WorldLocationStruct[] waypoints = new WorldLocationStruct[(s % 3UL) + 1UL];
                for (ulong k = 0; k < (ulong)waypoints.Length; k++)
                {
                    waypoints[k] = new WorldLocationStruct(s, k, i);
                }
                return new MaybePathVariantStruct(
                    PathVariantStruct.FromArrayOfWorldLocationStruct(new ArrayOfWorldLocationStruct(waypoints)));
            }
            return new MaybePathVariantStruct(
                PathVariantStruct.FromUuidArrayOfHLAbyte16(new UuidArrayOfHLAbyte16(HarnessExpected.Uuid(s, i))));
        }

        private static PointVariantStruct Point(Alternative destination)
        {
            return destination.Key == 0U
                       ? PointVariantStruct.FromWorldLocationStruct(Location(destination.Locations[0]))
                       : PointVariantStruct.FromUuidArrayOfHLAbyte16(new UuidArrayOfHLAbyte16(destination.Uuid));
        }

        private static ArrayOfUuid Uuids(byte[][] list)
        {
            UuidArrayOfHLAbyte16[] items = new UuidArrayOfHLAbyte16[list.Length];
            for (int k = 0; k < list.Length; k++)
            {
                items[k] = new UuidArrayOfHLAbyte16(list[k]);
            }
            return new ArrayOfUuid(items);
        }

        private static WorldLocationStruct Location(double[] xyz)
        {
            return new WorldLocationStruct(xyz[0], xyz[1], xyz[2]);
        }

        private void Refused(PublicationRefusal refusal)
        {
            Fail("Sen refused the publication: " + refusal.Reason + ", " + refusal.Detail);
        }

        private void Fail(string what)
        {
            lock (gate_)
            {
                if (failure_ == null)
                {
                    failure_ = what;
                }
            }
        }
    }

    // DroneImpl in C#: its hook refuses a cruise speed above HookLimit, which the range allows, so a refusal from here
    // is the owner's and not the range's.
    internal class FleetDrone : Drone.Base
    {
        internal const double HookLimit = 500.0;

        private long requestsSeen_;
        private long requestsRefused_;
        private double committedCruiseSpeed_;

        internal FleetDrone(string name, string model)
            : base(name, default(EntityTypeStruct), default(EntityIdentifierStruct), default(EntityTypeStruct), model)
        {
        }

        internal void RaiseArrived(string waypoint, TimeStamp at)
        {
            Arrived(waypoint, at);
        }

        internal ulong RequestsSeen
        {
            get { return (ulong)Interlocked.Read(ref requestsSeen_); }
        }

        internal ulong RequestsRefused
        {
            get { return (ulong)Interlocked.Read(ref requestsRefused_); }
        }

        // What the last commit carried, read before the drain stages a request over it.
        internal double CommittedCruiseSpeed
        {
            get { return committedCruiseSpeed_; }
        }

        protected override void PreDrain()
        {
            committedCruiseSpeed_ = CruiseSpeed.Value;
        }

        protected override bool CruiseSpeedAcceptsSet(Speed value)
        {
            Interlocked.Increment(ref requestsSeen_);
            bool accepted = value.Value <= HookLimit;
            if (!accepted)
            {
                Interlocked.Increment(ref requestsRefused_);
            }
            return accepted;
        }

        protected override string DescribeImpl(string prefix, bool @fixed)
        {
            return prefix + Model + (@fixed ? " (fixed)" : string.Empty) + " (c#)";
        }

        protected override bool TakeOffImpl(TimeStamp at)
        {
            State = FlightState.Airborne;
            return true;
        }
    }
}
