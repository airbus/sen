// === SubscriptionRunner.cs ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;

namespace Sen.Tests
{
    // A component that reads, on its own runner, a subscription the test built on its own thread, so the two threads
    // differ and the read's outcome is the runner's.
    internal sealed class SubscriptionRunner : Component
    {
        private readonly object lock_ = new object();
        private readonly ManualResetEventSlim read_ = new ManualResetEventSlim(false);
        private TestSubscription sub_;
        private int runner_;
        private int count_ = -1;
        private string failure_;

        internal SubscriptionRunner(string name, ComponentOptions options)
            : base(name, options)
        {
        }

        /// <summary>Handed over before the kernel starts, so the cycle has something to read.</summary>
        internal TestSubscription Subscription
        {
            set
            {
                lock (lock_)
                {
                    sub_ = value;
                }
            }
        }

        internal bool WaitForRead(TimeSpan patience)
        {
            return read_.Wait(patience);
        }

        /// <summary>What Count answered on the runner, or -1 if the read threw.</summary>
        internal int CountOnRunner
        {
            get
            {
                lock (lock_)
                {
                    return count_;
                }
            }
        }

        /// <summary>The read's exception, named and messaged, or null if it did not throw.</summary>
        internal string Failure
        {
            get
            {
                lock (lock_)
                {
                    return failure_;
                }
            }
        }

        internal int Runner
        {
            get
            {
                lock (lock_)
                {
                    return runner_;
                }
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            TestSubscription sub;
            lock (lock_)
            {
                sub = sub_;
            }
            if (sub == null)
            {
                return;
            }

            int thread = Environment.CurrentManagedThreadId;
            int count = -1;
            string failure = null;
            // The outcome is recorded, not asserted: an assertion here runs on the kernel's thread, and a throw
            // there stops the run, leaving the test a dead kernel to read.
            try
            {
                count = sub.Count;
            }
            catch (Exception e)
            {
                failure = e.GetType().Name + ": " + e.Message;
            }

            lock (lock_)
            {
                runner_ = thread;
                count_ = count;
                failure_ = failure;
            }
            read_.Set();
        }
    }
}
