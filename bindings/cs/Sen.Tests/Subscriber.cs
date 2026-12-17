// === Subscriber.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Tests
{
    // A row over logmaster's Logger that stores nothing: these tests are about what opens, advances and is
    // released, and the rows' contents are the subscription section's.
    internal struct LoggerRow
    {
        public TimeStamp CommitTime { get; internal set; }
    }

    internal sealed class LoggerSubscription : Subscription<LoggerRow, PlainObject>
    {
        internal LoggerSubscription(SubscriptionHandle handle)
            : base(handle)
        {
        }

        protected override void ReadCell(ref LoggerRow row, uint propertyId, in Cell cell)
        {
        }

        protected override void SetCommitTime(ref LoggerRow row, TimeStamp at)
        {
            row.CommitTime = at;
        }

        protected override PlainObject MakeObject(in ObjectCore core)
        {
            return new PlainObject(in core);
        }
    }

    // A component that reaches logmaster's loggers through the runtime's own paths: a source from its run
    // context, and a subscription opened on the bus its query names. What it does after that is set per test.
    internal sealed class Subscriber : Component
    {
        /// <summary>How many cycles a subscriber runs on after disposing its subscription.</summary>
        internal const int CyclesAfterDisposal = 5;

        // How many cycles a watch goes on once the rows have changed.
        private const int CyclesAfterTheChange = 5;

        private readonly object lock_ = new object();
        private readonly ManualResetEventSlim seen_ = new ManualResetEventSlim(false);
        private readonly ManualResetEventSlim done_ = new ManualResetEventSlim(false);
        private readonly List<string> steps_ = new List<string>();

        private readonly Dictionary<int, int> hookCounts_ = new Dictionary<int, int>();
        private readonly Dictionary<int, int> drainCounts_ = new Dictionary<int, int>();
        private readonly Dictionary<string, Exception> refusals_ = new Dictionary<string, Exception>();

        private readonly string addedLogger_ = "sen_cs_watched_" + Guid.NewGuid().ToString("N");

        private RunContext context_;
        private int countWhenSeen_ = -1;
        private int watchedAfterTheChange_;
        private LoggerSubscription subscription_;
        private Source source_;
        private IntPtr sourceTaken_;
        private int cycles_;
        private int cyclesAfterDisposal_ = -1;
        private bool disposeSourceOnRunner_;

        internal Subscriber(string name, ComponentOptions options)
            : base(name, options)
        {
        }

        /// <summary>Set to have it dispose its subscription once it has seen an object, and run on.</summary>
        internal bool DisposeAfterSeeing { get; set; }

        /// <summary>Set to have it throw from the cycle once it has seen an object, holding what it took.</summary>
        internal bool FailAfterSeeing { get; set; }

        /// <summary>Set to record each cycle's count as the hook reads it and as its continuation read it.</summary>
        internal bool WatchTheDrain { get; set; }

        /// <summary>
        /// Set to try each refusal once on the runner, and the open and the take again after the run.
        /// </summary>
        internal bool ProbeRefusals { get; set; }

        internal RunContext Context { get { lock (lock_) { return context_; } } }

        /// <summary>By cycle, the count the hook read.</summary>
        internal Dictionary<int, int> HookCounts
        {
            get { lock (lock_) { return new Dictionary<int, int>(hookCounts_); } }
        }

        /// <summary>By cycle, the count that cycle's continuation read in the drain before the hook.</summary>
        internal Dictionary<int, int> DrainCounts
        {
            get { lock (lock_) { return new Dictionary<int, int>(drainCounts_); } }
        }

        /// <summary>What each probe threw, or null where it threw nothing.</summary>
        internal Dictionary<string, Exception> Refusals
        {
            get { lock (lock_) { return new Dictionary<string, Exception>(refusals_); } }
        }

        internal string[] Steps { get { lock (lock_) { return steps_.ToArray(); } } }

        /// <summary>How many cycles ran after the subscription was disposed; -1 if it never was.</summary>
        internal int CyclesRunAfterDisposal { get { lock (lock_) { return cyclesAfterDisposal_; } } }

        internal int Seen { get; private set; }

        internal LoggerSubscription Subscription { get { lock (lock_) { return subscription_; } } }

        internal Source Source { get { lock (lock_) { return source_; } } }

        internal Exception FromStar { get; private set; }

        internal Exception SecondOverOneHandle { get; private set; }

        /// <summary>
        /// The C library's answer to a direct release of the source's handle after the runner's Dispose.
        /// </summary>
        internal Status ReleasedAgain { get; private set; }

        internal Exception RunnerDisposal { get; private set; }

        internal bool WaitForSeen(TimeSpan patience)
        {
            return seen_.Wait(patience);
        }

        internal bool WaitForDone(TimeSpan patience)
        {
            return done_.Wait(patience);
        }

        /// <summary>Has the runner dispose the source at its next cycle, then release its handle directly.</summary>
        internal void DisposeSourceOnRunner()
        {
            lock (lock_)
            {
                disposeSourceOnRunner_ = true;
            }
        }

        private void Say(string step)
        {
            lock (lock_)
            {
                steps_.Add(step);
            }
        }

        protected override void OnRunStarting(RunContext context)
        {
            lock (lock_)
            {
                context_ = context;
            }
            Source source = context.Source(LoggerFinder.Bus);
            lock (lock_)
            {
                source_ = source;
            }
            // Kept apart from the source, so a test can ask the C library whether the disposal really reached it.
            sourceTaken_ = source.NativeHandle;
            Say("source " + source.Address);
        }

        protected override void OnCycle(Cycle cycle)
        {
            cycles_++;
            DisposeSourceIfAsked();
            if (subscription_ == null)
            {
                // Retried every cycle: logmaster's class reaches the registry some cycles after this component
                // runs, and until it does the class is refused as unknown.
                if (!Open())
                {
                    GiveUpIfOutOfCycles("no subscription");
                    return;
                }
            }
            if (WatchTheDrain)
            {
                Watch();
            }
            if (cyclesAfterDisposal_ >= 0)
            {
                lock (lock_)
                {
                    cyclesAfterDisposal_++;
                }
                if (cyclesAfterDisposal_ == CyclesAfterDisposal)
                {
                    Say(CyclesAfterDisposal + " cycles after the disposal");
                    done_.Set();
                }
                return;
            }
            if (Seen > 0)
            {
                return;
            }
            Seen = subscription_.Count;
            if (Seen == 0)
            {
                GiveUpIfOutOfCycles("no object seen");
                return;
            }
            Say("seen " + Seen + " at cycle " + cycles_);
            if (ProbeRefusals)
            {
                Probe();
            }
            seen_.Set();
            if (DisposeAfterSeeing)
            {
                subscription_.Dispose();
                lock (lock_)
                {
                    cyclesAfterDisposal_ = 0;
                }
            }
            if (FailAfterSeeing)
            {
                throw new InvalidOperationException(
                    "the cycle hook failed on purpose, holding a source and a subscription");
            }
        }

        // The continuation posted here runs in the next cycle's drain, before that cycle's hook, so it is
        // recorded under the next cycle's number.
        private void Watch()
        {
            int count = subscription_.Count;
            lock (lock_)
            {
                hookCounts_[cycles_] = count;
            }
            if (Seen > 0 && countWhenSeen_ < 0)
            {
                // A line to a logger nobody has used creates it, and logmaster publishes each new logger, so the rows
                // change in a later cycle whatever logmaster had published before.
                countWhenSeen_ = count;
                Log(LogLevel.Info, addedLogger_, "a logger for logmaster to publish");
                Say("added the logger " + addedLogger_ + " at cycle " + cycles_ + ", with " + count + " row(s)");
            }
            else if (countWhenSeen_ >= 0 && count != countWhenSeen_)
            {
                if (++watchedAfterTheChange_ == CyclesAfterTheChange)
                {
                    done_.Set();
                }
            }
            else if (countWhenSeen_ >= 0)
            {
                GiveUpIfOutOfCycles("the rows did not change after the logger was added");
            }
            SynchronizationContext.Current.Post(delegate
            {
                int drained = subscription_.Count;
                lock (lock_)
                {
                    drainCounts_[cycles_ + 1] = drained;
                }
            }, null);
        }

        private void Probe()
        {
            Record("unknown class", () => SubscriptionHandle.Open(
                context_, "SELECT no.such.Nobody FROM " + LoggerFinder.Bus, "no.such.Nobody", null));
            Record("class not selected", () => SubscriptionHandle.Open(
                context_, "SELECT * FROM " + LoggerFinder.Bus, LoggerFinder.LoggerClass, null));
            Record("malformed query", () => SubscriptionHandle.Open(
                context_, "SELECT FROM", LoggerFinder.LoggerClass, null));
            Record("malformed address", () => context_.Source("nodot"));
            Source twice = context_.Source("local.probe");
            twice.Dispose();
            Record("second disposal", () => { twice.Dispose(); return null; });
        }

        protected override void OnRunEnded()
        {
            if (!ProbeRefusals)
            {
                return;
            }
            Record("open after the run", () => SubscriptionHandle.Open(
                context_, LoggerFinder.Query, LoggerFinder.LoggerClass, null));
            Record("take after the run", () => context_.Source(LoggerFinder.Bus));
        }

        internal void Record(string probe, Func<object> attempt)
        {
            Exception thrown = null;
            try
            {
                attempt();
            }
            catch (Exception e)
            {
                thrown = e;
            }
            lock (lock_)
            {
                refusals_[probe] = thrown;
            }
        }

        private bool Open()
        {
            SubscriptionHandle handle;
            try
            {
                handle = SubscriptionHandle.Open(context_, LoggerFinder.Query, LoggerFinder.LoggerClass, null);
            }
            catch (SenException refused)
            {
                if (cycles_ >= LoggerFinder.CycleBudget)
                {
                    Say("the last refusal: " + refused.Message);
                }
                return false;
            }
            LoggerSubscription subscription = new LoggerSubscription(handle);
            lock (lock_)
            {
                subscription_ = subscription;
            }
            Say("subscribed at cycle " + cycles_);
            try
            {
                LoggerSubscription second = new LoggerSubscription(handle);
                Say("a second subscription was built over one handle");
                second.Dispose();
            }
            catch (InvalidOperationException refused)
            {
                SecondOverOneHandle = refused;
            }
            try
            {
                SubscriptionHandle.Open(context_, "SELECT " + LoggerFinder.LoggerClass + " FROM *",
                                        LoggerFinder.LoggerClass, null);
                Say("FROM * opened");
            }
            catch (SenException refused)
            {
                FromStar = refused;
            }
            return true;
        }

        private void DisposeSourceIfAsked()
        {
            lock (lock_)
            {
                if (!disposeSourceOnRunner_)
                {
                    return;
                }
                disposeSourceOnRunner_ = false;
            }
            try
            {
                source_.Dispose();
            }
            catch (Exception failure)
            {
                RunnerDisposal = failure;
            }
            ReleasedAgain = NativeApi.SourceRelease(sourceTaken_);
            Say("released the source again: " + ReleasedAgain);
            done_.Set();
        }

        // Signalled so the test fails at once and says why; its patience would otherwise run out in silence.
        private void GiveUpIfOutOfCycles(string why)
        {
            if (cycles_ != LoggerFinder.CycleBudget)
            {
                return;
            }
            Say(why + " within " + cycles_ + " cycles");
            seen_.Set();
            done_.Set();
        }
    }
}
