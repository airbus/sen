// === TwoInterests.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using Airfield;
using Sen.Model.Tests;

namespace Sen.Harness.Host
{
    // Holds every aircraft another process publishes as its parent class, rpr.Aircraft, in a process that has not
    // linked airfield: the drones among them arrive as the closest class this kernel knows.
    internal sealed class AircraftHolder : Component
    {
        private const int Expected = 90;
        private const int HeldFor = 20;

        private Rpr.Aircraft.Subscription aircraft_;
        private int held_;
        private int cyclesHolding_;
        private volatile string failure_;

        internal AircraftHolder(string name)
            : base(name, new ComponentOptions { Group = 3U, CycleTime = new Duration(10000000L) })
        {
        }

        internal int Held
        {
            get { return Volatile.Read(ref held_); }
        }

        internal bool Holding
        {
            get { return Volatile.Read(ref cyclesHolding_) >= HeldFor; }
        }

        internal string Failure
        {
            get { return failure_; }
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                aircraft_ = Rpr.Aircraft.Subscribe(context, "SELECT rpr.Aircraft FROM sim.air");
            }
            catch (Exception e)
            {
                failure_ = e.ToString();
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (aircraft_ == null)
            {
                return;
            }
            Volatile.Write(ref held_, aircraft_.Count);
            if (aircraft_.Count >= Expected)
            {
                Volatile.Write(ref cyclesHolding_, cyclesHolding_ + 1);
            }
        }

        protected override void OnRunEnded()
        {
            aircraft_?.Dispose();
        }
    }

    // Uses the drone's own class for the first time once the holder holds every drone under another one: a
    // subscription to it, then a drone of its own. The kernel runs and has no type of airfield, so both are refused.
    internal sealed class LateDroneUser : Component
    {
        private const int WaitFor = 1500;
        private const int CyclesAfter = 30;

        private readonly ManualResetEventSlim done_ = new ManualResetEventSlim(false);
        private readonly AircraftHolder holder_;
        private RunContext context_;
        private int cyclesWaiting_;
        private int cyclesAfter_;
        private volatile string subscribed_;
        private volatile string built_;

        internal LateDroneUser(string name, AircraftHolder holder)
            : base(name, new ComponentOptions { Group = 4U, CycleTime = new Duration(10000000L) })
        {
            holder_ = holder;
        }

        internal bool WaitUntilDone(TimeSpan patience)
        {
            return done_.Wait(patience);
        }

        // One figure a line, read after the join by the test that started this process.
        internal string Report()
        {
            return "held " + holder_.Held + "\n" + "subscribed " + (subscribed_ ?? "not tried") + "\n" + "built "
                   + (built_ ?? "not tried") + "\n" + "failure "
                   + (holder_.Failure == null ? "none" : holder_.Failure.Replace('\n', ' ')) + "\n";
        }

        protected override void OnRunStarting(RunContext context)
        {
            context_ = context;
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (done_.IsSet)
            {
                return;
            }
            if (subscribed_ == null)
            {
                // Bounded, so a holder that never holds them all is a figure in the report and not a wait.
                if (!holder_.Holding && ++cyclesWaiting_ < WaitFor)
                {
                    return;
                }
                subscribed_ = Outcome(() => Drone.Subscribe(context_, "SELECT airfield.Drone FROM sim.air").Dispose());
                built_ = Outcome(() => new FleetDrone("late", "visible").Dispose());
                return;
            }
            // The process is still here some cycles after the refusals, the holder still reading its aircraft.
            if (++cyclesAfter_ >= CyclesAfter)
            {
                done_.Set();
            }
        }

        private static string Outcome(Action use)
        {
            try
            {
                use();
                return "taken";
            }
            catch (SenException e)
            {
                return e.Kind + ": " + e.Message.Replace('\n', ' ');
            }
            catch (Exception e)
            {
                return e.GetType().Name + ": " + e.Message.Replace('\n', ' ');
            }
        }
    }
}
