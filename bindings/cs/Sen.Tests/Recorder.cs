// === Recorder.cs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;

namespace Sen.Tests
{
    // A component that writes down what happened to it. Every field a test reads is written under the lock,
    // because the hooks run on the kernel's thread and the assertions on the test's.
    internal sealed class Recorder : Component
    {
        private readonly object lock_ = new object();
        private readonly List<string> hooks_ = new List<string>();
        private readonly ManualResetEventSlim cycled_ = new ManualResetEventSlim(false);

        internal Recorder(string name, ComponentOptions options)
            : base(name, options)
        {
        }

        /// <summary>Set to throw from the named hook, which is how the failure path is exercised.</summary>
        internal string ThrowFrom { get; set; }

        /// <summary>Set to ask the kernel to stop, with StopWith, from the named hook.</summary>
        internal string StopFrom { get; set; }

        internal int StopWith { get; set; }

        /// <summary>How many times OnInit answers Delay before it answers Done.</summary>
        internal int DelaysBeforeDone { get; set; }

        internal Duration RetryAfter { get; set; }

        internal int RunStartingThread
        {
            get
            {
                lock (lock_)
                {
                    return runStartingThread_;
                }
            }
        }

        internal int CycleThread
        {
            get
            {
                lock (lock_)
                {
                    return cycleThread_;
                }
            }
        }

        internal IntPtr HookHandle
        {
            get
            {
                lock (lock_)
                {
                    return hookHandle_;
                }
            }
        }

        internal SynchronizationContext ContextInsideCycle
        {
            get
            {
                lock (lock_)
                {
                    return contextInside_;
                }
            }
        }

        private int cycles_;
        private int runStartingThread_;
        private int cycleThread_;
        private IntPtr hookHandle_;
        private SynchronizationContext contextInside_;

        internal string[] Hooks
        {
            get
            {
                lock (lock_)
                {
                    return hooks_.ToArray();
                }
            }
        }

        /// <summary>Waits for the first cycle, with its own bound: a wait with no bound hangs the suite.</summary>
        internal bool WaitForFirstCycle(TimeSpan patience)
        {
            return cycled_.Wait(patience);
        }

        protected override void OnPreload()
        {
            Saw("preload");
        }

        protected override void OnLoad()
        {
            Saw("load");
        }

        protected override InitResult OnInit()
        {
            Saw("init");
            lock (lock_)
            {
                if (delaysAnswered_ < DelaysBeforeDone)
                {
                    delaysAnswered_++;
                    return InitResult.Delay(RetryAfter);
                }
            }
            return InitResult.Done;
        }

        protected override void OnRunStarting(RunContext context)
        {
            lock (lock_)
            {
                runStartingThread_ = Environment.CurrentManagedThreadId;
            }
            Saw("run_starting");
        }

        protected override void OnCycle(Cycle cycle)
        {
            lock (lock_)
            {
                cycles_++;
                cycleThread_ = Environment.CurrentManagedThreadId;
                hookHandle_ = NativeHandle;
                contextInside_ = SynchronizationContext.Current;
                if (cycles_ == 1)
                {
                    hooks_.Add("cycle");
                }
            }
            cycled_.Set();
            ThrowIfAsked("cycle");
        }

        protected override void OnRunEnded()
        {
            Saw("run_ended");
        }

        protected override void OnUnload()
        {
            Saw("unload");
        }

        private int delaysAnswered_;

        private void Saw(string hook)
        {
            lock (lock_)
            {
                hooks_.Add(hook);
            }
            if (StopFrom == hook)
            {
                RequestStop(StopWith);
            }
            ThrowIfAsked(hook);
        }

        private void ThrowIfAsked(string hook)
        {
            if (ThrowFrom == hook)
            {
                throw new InvalidOperationException("the " + hook + " hook failed on purpose");
            }
        }
    }
}
