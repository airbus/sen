// === AcrossCaller.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using System.Threading.Tasks;
using Airfield;

namespace Sen.Model.Tests
{
    // Calls a visible drone, one call at a time, until a call fails: the owner removes the visible drones once this
    // caller has had an answer. Then calls a hidden drone the same way, until a call fails once the owner's process
    // has stopped.
    internal sealed class AcrossCaller : TestComponent
    {
        private const string HiddenQuery = "SELECT airfield.Drone FROM sim.air WHERE model = \"hidden\"";

        private readonly ManualResetEventSlim answer_ = new ManualResetEventSlim(false);
        private readonly ManualResetEventSlim removal_ = new ManualResetEventSlim(false);
        private readonly ManualResetEventSlim stop_ = new ManualResetEventSlim(false);
        private Drone.Subscription visible_;
        private Drone.Subscription hidden_;
        private Drone first_;
        private Drone other_;
        private bool holding_;
        private Task<string> call_;
        private int answered_;
        private int answeredBeforeRemoval_ = -1;
        private volatile string afterRemoval_;
        private volatile string afterStop_;

        internal AcrossCaller(string name)
            : base(name, new ComponentOptions { Group = 4U, CycleTime = new Duration(33333333L) })
        {
        }

        internal int Answered
        {
            get { return Volatile.Read(ref answered_); }
        }

        // The visible drone's answers, read when its first failure came: the hidden one's come after.
        internal int AnsweredBeforeRemoval
        {
            get { return Volatile.Read(ref answeredBeforeRemoval_); }
        }

        internal string AfterRemoval
        {
            get { return afterRemoval_; }
        }

        internal string AfterStop
        {
            get { return afterStop_; }
        }

        // Each wait also ends on a failure, which the test reads first.
        internal bool WaitForAnswer(TimeSpan patience)
        {
            return answer_.Wait(patience);
        }

        internal bool WaitForRemoval(TimeSpan patience)
        {
            return removal_.Wait(patience);
        }

        internal bool WaitForStop(TimeSpan patience)
        {
            return stop_.Wait(patience);
        }

        internal override string Describe()
        {
            string failure = Failure;
            return "caller: " + Answered + " answered; after the removal " + (afterRemoval_ ?? "nothing")
                   + "; after the stop " + (afterStop_ ?? "nothing")
                   + (failure == null ? string.Empty : "; " + failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            visible_ = Drone.Subscribe(context, CppFleet.VisibleQuery);
            hidden_ = Drone.Subscribe(context, HiddenQuery);
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (!holding_)
                {
                    if (visible_.Count == 0 || hidden_.Count == 0)
                    {
                        return;
                    }
                    first_ = visible_.Objects[0];
                    other_ = hidden_.Objects[0];
                    holding_ = true;
                }
                if (stop_.IsSet || (call_ != null && !call_.IsCompleted))
                {
                    return;
                }
                if (call_ != null)
                {
                    string outcome = Outcome(call_);
                    if (outcome == null)
                    {
                        Interlocked.Increment(ref answered_);
                        answer_.Set();
                    }
                    else if (afterRemoval_ == null)
                    {
                        Volatile.Write(ref answeredBeforeRemoval_, Answered);
                        afterRemoval_ = outcome;
                        removal_.Set();
                    }
                    else
                    {
                        afterStop_ = outcome;
                        stop_.Set();
                        return;
                    }
                }
                call_ = (afterRemoval_ == null ? first_ : other_).DescribeAsync("across: ", false,
                                                                                TestOptions.CallDeadline);
            }
            catch (Exception e)
            {
                Fail(e.ToString());
                answer_.Set();
                removal_.Set();
                stop_.Set();
            }
        }

        protected override void OnRunEnded()
        {
            visible_?.Dispose();
            hidden_?.Dispose();
        }

        // Null for an answer; otherwise the reason, with Sen's text for a body's failure.
        private static string Outcome(Task<string> ended)
        {
            if (ended.Status == TaskStatus.RanToCompletion)
            {
                return null;
            }
            CallFailedException failed = ended.Exception?.InnerException as CallFailedException;
            if (failed == null)
            {
                return ended.Status + ": " + ended.Exception;
            }
            return failed.Reason == CallFailureReason.BodyThrew ? "BodyThrew: " + failed.Message
                                                                : failed.Reason.ToString();
        }
    }
}
