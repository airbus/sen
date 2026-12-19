// === Caller.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using Sen.Interop;

namespace Sen.Tests
{
    // Calls a real method on a real object and watches the answer arrive: setLevel() on one of logmaster's
    // Loggers, with a registration on level beside it. Everything here runs on the runner, so the call is
    // posted in one cycle and its completion read in a later one.
    internal sealed class Caller : Component
    {
        private const int ChangeGrace = 100;
        private const int MemberProperty = 1;
        private const int MemberMethod = 2;
        private const int MemberEvent = 3;
        private const byte Debug = 4;

        private readonly object lock_ = new object();
        private readonly ManualResetEventSlim finished_ = new ManualResetEventSlim(false);
        private readonly List<string> steps_ = new List<string>();
        private readonly LoggerFinder finder_;

        private IDisposable watch_;
        private Task call_;
        private int cycles_;
        private int settledAt_;
        private int changes_;
        private byte[] blockSeen_;
        private uint levelId_;
        private int deliveryThread_;
        private int completionThread_;
        private int runnerThread_;
        private bool called_;
        private SenErrorKind? eventRefusal_;
        private SenErrorKind? requestRefusal_;

        internal Caller(string name, ComponentOptions options)
            : base(name, options)
        {
            finder_ = new LoggerFinder(this);
        }

        internal string[] Steps { get { lock (lock_) { return steps_.ToArray(); } } }

        /// <summary>Whether setLevel() was posted.</summary>
        internal bool Posted { get { lock (lock_) { return called_; } } }

        /// <summary>How many change callbacks arrived for level.</summary>
        internal int Changes { get { lock (lock_) { return changes_; } } }

        /// <summary>The id the C library gave the level property, which the change's block names first.</summary>
        internal uint LevelId { get { lock (lock_) { return levelId_; } } }

        /// <summary>The block the change carried, or null if none arrived.</summary>
        internal byte[] Block { get { lock (lock_) { return blockSeen_; } } }

        /// <summary>The status the call's task settled at, or null if it never settled.</summary>
        internal TaskStatus? CallStatus
        {
            get
            {
                Task call = Volatile.Read(ref call_);
                return call == null || !call.IsCompleted ? (TaskStatus?)null : call.Status;
            }
        }

        /// <summary>The thread the change callback ran on, against the runner's own.</summary>
        internal int DeliveryThread { get { lock (lock_) { return deliveryThread_; } } }

        /// <summary>The thread the call's own completion ran on. Zero until the task settles.</summary>
        internal int CompletionThread { get { lock (lock_) { return completionThread_; } } }

        internal int RunnerThreadSeen { get { lock (lock_) { return runnerThread_; } } }

        /// <summary>How registering for an event the class does not declare was refused; null if it was not.</summary>
        internal SenErrorKind? EventRefusal { get { lock (lock_) { return eventRefusal_; } } }

        /// <summary>How a request to set the level, which is not writable, was refused; null if it was not.</summary>
        internal SenErrorKind? RequestRefusal { get { lock (lock_) { return requestRefusal_; } } }

        internal bool WaitForFinish(TimeSpan patience)
        {
            return finished_.Wait(patience);
        }

        private void Say(string step)
        {
            lock (lock_)
            {
                steps_.Add(step);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (finished_.IsSet)
            {
                return;
            }
            cycles_++;
            try
            {
                lock (lock_)
                {
                    runnerThread_ = Environment.CurrentManagedThreadId;
                }
                if (!finder_.TrySubscribe())
                {
                    if (finder_.Refused || cycles_ >= LoggerFinder.CycleBudget)
                    {
                        Done("no subscription: " + finder_.SubscriptionStatus + " " + finder_.LastRefusal);
                    }
                    return;
                }
                if (!called_ && !Start())
                {
                    if (cycles_ >= LoggerFinder.CycleBudget)
                    {
                        Done("no object to call within " + cycles_ + " cycles");
                    }
                    return;
                }
                if (call_.IsCompleted && settledAt_ == 0)
                {
                    settledAt_ = cycles_;
                    Say("call settled " + call_.Status + " at cycle " + cycles_);
                }
                if (settledAt_ != 0)
                {
                    // The value is committed at the owner's next commit and the change is delivered after
                    // that, so the answer arriving is not the change arriving.
                    if (Changes > 0)
                    {
                        Done("settled and the change arrived at cycle " + cycles_);
                    }
                    else if (cycles_ >= settledAt_ + ChangeGrace)
                    {
                        Done("settled, but no change within " + ChangeGrace + " cycles of it");
                    }
                    return;
                }
                if (cycles_ >= LoggerFinder.CycleBudget)
                {
                    Done("the call never settled within " + cycles_ + " cycles");
                }
            }
            catch (Exception e)
            {
                Done("threw: " + e.GetType().Name + ": " + e.Message);
            }
        }

        private void Done(string why)
        {
            Say("finished: " + why);
            finished_.Set();
        }

        /// <summary>Registers on level and posts setLevel(); false until an object is there to do it to.</summary>
        private bool Start()
        {
            IntPtr obj = finder_.Count() > 0 ? finder_.ObjectAt(0U) : IntPtr.Zero;
            if (obj == IntPtr.Zero)
            {
                return false;
            }

            NativeApi api = NativeApi;
            uint levelId;
            uint setLevelId;
            Check(api.MemberId(MemberProperty, Memory.NulTerminatedUtf8("level"), out levelId), "member id level");
            lock (lock_)
            {
                levelId_ = levelId;
            }
            Check(api.MemberId(MemberMethod, Memory.NulTerminatedUtf8("setLevel"), out setLevelId),
                  "member id setLevel");

            watch_ = ObjectCalls.OnChanged(this, obj, levelId, delegate(byte[] block, EventInfo info)
            {
                lock (lock_)
                {
                    changes_++;
                    deliveryThread_ = Environment.CurrentManagedThreadId;
                    blockSeen_ = block;
                }
            });

            TryTheRefusals(api, obj, levelId);

            // LogLevel is a u8 whose members run warn, err, critical, trace, debug, info, off. The
            // configuration starts this logger at info, so debug is a value that moves.
            Task call = ObjectCalls.Call(api, obj, setLevelId, new byte[] { Debug },
                                         Deadline.Of(new Duration(2000000000L)));
            // ExecuteSynchronously runs this on the thread that completed the task, so the id it reads is
            // the completion's own. Attached on the runner before any drain can deliver the completion: a
            // task already settled would read this thread.
            call.ContinueWith(delegate
            {
                lock (lock_)
                {
                    completionThread_ = Environment.CurrentManagedThreadId;
                }
            }, CancellationToken.None, TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
            Volatile.Write(ref call_, call);
            lock (lock_)
            {
                called_ = true;
            }
            Say("setLevel(debug) posted at cycle " + cycles_);
            return true;
        }

        // Both entries reach a real object here, on the paths this class can refuse: it declares no event at
        // all, and level is not writable. Executing them is what tells a wired path from an absent one.
        private void TryTheRefusals(NativeApi api, IntPtr obj, uint levelId)
        {
            uint absentEventId;
            Check(api.MemberId(MemberEvent, Memory.NulTerminatedUtf8("noSuchEvent"), out absentEventId),
                  "member id noSuchEvent");
            try
            {
                ObjectCalls.OnEvent(this, obj, absentEventId, delegate { }).Dispose();
            }
            catch (SenException e)
            {
                lock (lock_)
                {
                    eventRefusal_ = e.Kind;
                }
            }

            try
            {
                ObjectCalls.Request(api, obj, levelId, new byte[] { Debug }, Deadline.Default);
            }
            catch (SenException e)
            {
                lock (lock_)
                {
                    requestRefusal_ = e.Kind;
                }
            }
        }

        private static void Check(Status status, string what)
        {
            if (status != Status.Ok)
            {
                throw new SenException(SenErrorKind.Internal, what + " -> " + status);
            }
        }

        protected override void OnRunEnded()
        {
            if (watch_ != null)
            {
                watch_.Dispose();
                watch_ = null;
            }
            finder_.Release();
        }
    }
}
