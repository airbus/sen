// === DroneRequestTests.cs ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading.Tasks;
using NUnit.Framework;
using Airfield;

namespace Sen.Model.Tests
{
    // Generated requests beside the harness's C++ fleet, whose drones refuse a cruise speed over 500 in their hook and
    // over 700 by Speed's range. Written in the wrong byte order or as integers, both refused values would land inside
    // both limits and be accepted; every accepted value is read back through the row of the drone it was asked of.
    [TestFixture]
    public sealed class DroneRequestTests
    {
        // Requests over the hook and over Speed's range are refused with Sen's text, the others are accepted, and each
        // accepted value is read back through the row of the drone it was asked of and no other.
        [Test]
        [Timeout(120000)]
        public void RequestsReachTheirDroneAndReadBackThroughTheRow()
        {
            DroneRequester requester = new DroneRequester("requester");
            CppFleet.RunBeside(false, requester, requester.WaitUntilDone, requester.Describe);

            Assert.That(requester.Failure, Is.Null, requester.Failure);
            Assert.That(requester.Outcome(DroneRequester.OverHook).Refused, Is.True);
            Assert.That(requester.Outcome(DroneRequester.OverHook).Message,
                        Does.Contain("invalid value for property cruiseSpeed"));
            Assert.That(requester.Outcome(DroneRequester.OverRange).Refused, Is.True);
            Assert.That(requester.Outcome(DroneRequester.OverRange).Message, Does.Contain("is out of the range"));
            foreach (int accepted in new[] { DroneRequester.Speed, DroneRequester.Autopilot, DroneRequester.RtiId,
                                             DroneRequester.OtherSpeed, DroneRequester.OtherRtiId })
            {
                Assert.That(requester.Outcome(accepted).Accepted, Is.True, "request " + accepted);
            }
            Assert.That(requester.FirstReadBack, Is.EqualTo(DroneRequester.FirstAsked));
            Assert.That(requester.SecondReadBack, Is.EqualTo(DroneRequester.SecondAsked));
        }
    }

    // Asks both visible drones for values of their own once their rows show, and reads the values back.
    internal sealed class DroneRequester : TestComponent
    {
        internal const int OverHook = 0;
        internal const int OverRange = 1;
        internal const int Speed = 2;
        internal const int Autopilot = 3;
        internal const int RtiId = 4;
        internal const int OtherSpeed = 5;
        internal const int OtherRtiId = 6;
        private const int Requests = OtherRtiId + 1;
        internal static readonly (double Speed, bool Autopilot, string RtiId) FirstAsked = (250.0, true, "first-asked");
        internal static readonly (double Speed, bool Autopilot, string RtiId) SecondAsked =
            (300.0, false, "second-asked");
        private static readonly (double Speed, bool Autopilot, string RtiId) Defaults = (0.0, false, string.Empty);
        private const int RowsBeforeAsking = 3;

        private readonly object lock_ = new object();
        private readonly Task<RequestOutcome>[] asked_ = new Task<RequestOutcome>[Requests];
        private readonly RequestOutcome[] outcomes_ = new RequestOutcome[Requests];
        private Drone.Subscription drones_;
        private ObjectId first_;
        private ObjectId second_;
        private (double Speed, bool Autopilot, string RtiId) firstReadBack_;
        private (double Speed, bool Autopilot, string RtiId) secondReadBack_;
        private int cyclesWithRows_;
        private int cycles_;

        internal DroneRequester(string name)
            : base(name, 4U)
        {
        }

        internal (double Speed, bool Autopilot, string RtiId) FirstReadBack
        {
            get { lock (lock_) { return firstReadBack_; } }
        }

        internal (double Speed, bool Autopilot, string RtiId) SecondReadBack
        {
            get { lock (lock_) { return secondReadBack_; } }
        }

        internal RequestOutcome Outcome(int which)
        {
            lock (lock_)
            {
                return outcomes_[which];
            }
        }

        internal override string Describe()
        {
            lock (lock_)
            {
                return cycles_ + " cycles, " + cyclesWithRows_ + " with every visible drone, read back "
                       + firstReadBack_ + " and " + secondReadBack_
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
                lock (lock_)
                {
                    cycles_++;
                    if (drones_.Count != CppFleet.Visible)
                    {
                        return;
                    }
                    cyclesWithRows_++;
                    if (asked_[0] == null)
                    {
                        if (cyclesWithRows_ >= RowsBeforeAsking)
                        {
                            Ask();
                        }
                        return;
                    }
                    Watch();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        // Both drones are asked, each for values of its own, so a request that reaches the other's slot shows.
        private void Ask()
        {
            Drone first = drones_.Objects[0];
            Drone second = drones_.Objects[1];
            first_ = first.Id;
            second_ = second.Id;
            if (Values(first_) != Defaults || Values(second_) != Defaults)
            {
                Fail("the drones start at " + Values(first_) + " and " + Values(second_) + ", not at their defaults");
                return;
            }

            Deadline deadline = TestOptions.CallDeadline;
            asked_[OverHook] = first.SetNextCruiseSpeedAsync(600.0, deadline);
            asked_[OverRange] = first.SetNextCruiseSpeedAsync(800.0, deadline);
            asked_[Speed] = first.SetNextCruiseSpeedAsync(FirstAsked.Speed, deadline);
            asked_[Autopilot] = first.SetNextAutopilotAsync(FirstAsked.Autopilot, deadline);
            asked_[RtiId] = first.SetNextRtiIdAsync(FirstAsked.RtiId, deadline);
            asked_[OtherSpeed] = second.SetNextCruiseSpeedAsync(SecondAsked.Speed, deadline);
            asked_[OtherRtiId] = second.SetNextRtiIdAsync(SecondAsked.RtiId, deadline);
        }

        private void Watch()
        {
            (double Speed, bool Autopilot, string RtiId) first = Values(first_);
            (double Speed, bool Autopilot, string RtiId) second = Values(second_);
            if (!Allowed(first, FirstAsked) || !Allowed(second, SecondAsked))
            {
                Fail("the drones read " + first + " and " + second + ", asked " + FirstAsked + " and " + SecondAsked);
                return;
            }
            for (int i = 0; i < asked_.Length; i++)
            {
                if (!asked_[i].IsCompleted)
                {
                    return;
                }
                if (asked_[i].Status != TaskStatus.RanToCompletion)
                {
                    Fail("request " + i + " ended " + asked_[i].Status + ": " + asked_[i].Exception);
                    return;
                }
                outcomes_[i] = asked_[i].Result;
            }
            firstReadBack_ = first;
            secondReadBack_ = second;
            if (first == FirstAsked && second == SecondAsked)
            {
                Done();
            }
        }

        // A drone shows, field by field, its default or what was asked of it; anything else was asked of the other.
        private static bool Allowed((double Speed, bool Autopilot, string RtiId) seen,
                                    (double Speed, bool Autopilot, string RtiId) asked)
        {
            return (seen.Speed == Defaults.Speed || seen.Speed == asked.Speed)
                   && (seen.Autopilot == Defaults.Autopilot || seen.Autopilot == asked.Autopilot)
                   && (seen.RtiId == Defaults.RtiId || seen.RtiId == asked.RtiId);
        }

        // The three requested properties of one drone as its row holds them this cycle.
        private (double Speed, bool Autopilot, string RtiId) Values(ObjectId id)
        {
            ObjectList<Drone> handles = drones_.Objects;
            for (int i = 0; i < handles.Count; i++)
            {
                if (handles[i].Id == id)
                {
                    Drone.Row row = drones_.Rows[i];
                    return (row.CruiseSpeed.Value, row.Autopilot, row.RtiId.ToString());
                }
            }
            return (double.NaN, false, "absent");
        }
    }
}
