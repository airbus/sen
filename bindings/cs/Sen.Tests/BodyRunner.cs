// === BodyRunner.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Threading;
using System.Threading.Tasks;

namespace Sen.Tests
{
    // A component whose body the test gives. Its hooks and what its body writes down are kept in one list, in order,
    // each OnCycle as "cycle <time>", so a test reads where the body's code ran against the cycles.
    internal sealed class BodyRunner : Component
    {
        /// <summary>The cycle time, in nanoseconds.</summary>
        internal const long Period = 2000000L;

        // A bound on the cycles written down, which a long run would otherwise grow for as long as it goes. What the
        // hooks and the body write down is always kept.
        private const int MostCycles = 2000;

        private readonly object lock_ = new object();
        private readonly List<string> seen_ = new List<string>();
        private readonly ManualResetEventSlim ready_ = new ManualResetEventSlim(false);
        private readonly Func<RunContext, BodyRunner, Task> body_;
        private int cycles_;

        internal BodyRunner(string name, Func<RunContext, BodyRunner, Task> body)
            : base(name, new ComponentOptions { Group = 1U, CycleTime = new Duration(Period) })
        {
            body_ = body;
        }

        /// <summary>Called by OnCycle with the cycle's number, from one, once the cycle is written down.</summary>
        internal Action<BodyRunner, int> AtCycle { get; set; }

        /// <summary>The context the run was handed, kept for a test to use after the join.</summary>
        internal RunContext Context { get; private set; }

        /// <summary>The context the hooks ran under, kept for a test to post to after the join.</summary>
        internal SynchronizationContext Queue { get; private set; }

        internal string[] Seen
        {
            get
            {
                lock (lock_)
                {
                    return seen_.ToArray();
                }
            }
        }

        internal bool OnTheRunner
        {
            get { return Environment.CurrentManagedThreadId == RunnerThread; }
        }

        internal static string Ns(TimeStamp time)
        {
            return time.NanosecondsSinceEpoch.ToString(CultureInfo.InvariantCulture);
        }

        internal void Saw(string what)
        {
            lock (lock_)
            {
                seen_.Add(what);
            }
        }

        /// <summary>Posted to the queue the code calling it runs under: only a drain writes it down.</summary>
        internal void PostSaw(string what)
        {
            SynchronizationContext.Current.Post(delegate { Saw(what); }, null);
        }

        internal void Ready()
        {
            ready_.Set();
        }

        internal bool WaitUntilReady(TimeSpan patience)
        {
            return ready_.Wait(patience);
        }

        internal string Describe()
        {
            lock (lock_)
            {
                return string.Join(" | ", seen_)
                       + (cycles_ > MostCycles ? " | and " + (cycles_ - MostCycles) + " cycle(s) more" : string.Empty);
            }
        }

        protected override void OnRunStarting(RunContext context)
        {
            Context = context;
            Queue = SynchronizationContext.Current;
            Saw("run_starting");
        }

        protected override Task RunAsync(RunContext context)
        {
            return body_(context, this);
        }

        protected override void OnCycle(Cycle cycle)
        {
            int number;
            lock (lock_)
            {
                number = ++cycles_;
                if (number <= MostCycles)
                {
                    seen_.Add("cycle " + Ns(cycle.Time));
                }
            }
            AtCycle?.Invoke(this, number);
        }

        protected override void OnRunEnded()
        {
            Saw("run_ended");
        }
    }
}
