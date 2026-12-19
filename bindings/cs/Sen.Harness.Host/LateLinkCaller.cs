// === LateLinkCaller.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using Airfield;

namespace Sen.Harness.Host
{
    // Calls the visible drones of the C++ fleet its kernel runs, through their generated handle, in a process that has
    // linked no package: the subscription links airfield's glue on first use. Reads the C library's count of calls and
    // registrations made by name before and after the calls, which calls through the generated code leave where it was.
    internal sealed class LateLinkCaller : Component
    {
        private const int Visible = 20;
        private static readonly Deadline Bound = Deadline.Of(Duration.FromSeconds(5.0));

        private readonly ManualResetEventSlim done_ = new ManualResetEventSlim(false);
        private readonly List<Task<string>> described_ = new List<Task<string>>();
        private Drone.Subscription drones_;
        private ulong byNameBefore_;
        private ulong byNameAfter_;
        private int answered_;
        private int answeredByCpp_;
        private string failure_;

        internal LateLinkCaller(string name)
            : base(name, new ComponentOptions { Group = 4U, CycleTime = new Duration(10000000L) })
        {
        }

        internal bool WaitUntilDone(TimeSpan patience)
        {
            return done_.Wait(patience);
        }

        // One figure a line, read after the join by the test that started this process.
        internal string Report()
        {
            return "calls " + described_.Count + "\n" + "answered " + answered_ + "\n" + "answeredByCpp "
                   + answeredByCpp_ + "\n" + "byNameUses " + (byNameAfter_ - byNameBefore_) + "\n" + "failure "
                   + (failure_ == null ? "none" : failure_.Replace('\n', ' ')) + "\n";
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM sim.air WHERE model = \"visible\"");
            }
            catch (Exception e)
            {
                failure_ = e.ToString();
                done_.Set();
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (done_.IsSet)
            {
                return;
            }
            try
            {
                if (described_.Count == 0)
                {
                    if (drones_.Count < Visible)
                    {
                        return;
                    }
                    byNameBefore_ = NativeApi.ReadCounts().ByNameUses;
                    foreach (Drone drone in drones_.Objects)
                    {
                        described_.Add(drone.DescribeAsync("late: ", false, Bound));
                    }
                    return;
                }
                if (!described_.TrueForAll(task => task.IsCompleted))
                {
                    return;
                }
                byNameAfter_ = NativeApi.ReadCounts().ByNameUses;
                foreach (Task<string> answer in described_)
                {
                    if (answer.Status != TaskStatus.RanToCompletion)
                    {
                        failure_ = failure_ ?? "a call ended " + answer.Status + ": " + answer.Exception;
                        continue;
                    }
                    answered_++;
                    if (answer.Result.EndsWith(" (c++)", StringComparison.Ordinal))
                    {
                        answeredByCpp_++;
                    }
                }
                done_.Set();
            }
            catch (Exception e)
            {
                failure_ = failure_ ?? e.ToString();
                done_.Set();
            }
        }

        protected override void OnRunEnded()
        {
            drones_?.Dispose();
        }
    }
}
