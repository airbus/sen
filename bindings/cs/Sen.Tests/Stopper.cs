// === Stopper.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;

namespace Sen.Tests
{
    // A component whose cycle does one thing: ask its own kernel to stop. It reads nothing of its context, so a defect
    // in a read cannot reach it and the stop is tested on its own.
    internal sealed class Stopper : Component
    {
        private readonly ManualResetEventSlim cycled_ = new ManualResetEventSlim(false);
        private readonly object lock_ = new object();
        private Exception failure_;
        private int cleanups_;
        private RunContext context_;

        internal Stopper(string name, ComponentOptions options)
            : base(name, options)
        {
        }

        /// <summary>The exit code the cycle asks the stop with; zero unless set.</summary>
        internal int ExitCode { get; set; }

        internal Exception Failure { get { lock (lock_) { return failure_; } } }

        internal int PostUnloadCleanups { get { lock (lock_) { return cleanups_; } } }

        internal bool WaitForFirstCycle(TimeSpan patience)
        {
            return cycled_.Wait(patience);
        }

        /// <summary>Asks the stop as the component does, from the caller's thread.</summary>
        internal void RequestStopFromHere()
        {
            RequestStop(0);
        }

        /// <summary>The same through the context the run was handed.</summary>
        internal void RequestStopThroughTheContextFromHere()
        {
            context_.RequestStop(0);
        }

        /// <summary>A line through the context the run was handed, from the caller's thread.</summary>
        internal void LogThroughTheContextFromHere(string text)
        {
            context_.Log(LogLevel.Info, text);
        }

        protected override void OnRunStarting(RunContext context)
        {
            context_ = context;
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                RequestStop(ExitCode);
            }
            catch (Exception failure)
            {
                lock (lock_)
                {
                    failure_ = failure_ ?? failure;
                }
            }
            finally
            {
                cycled_.Set();
            }
        }

        protected override void OnPostUnloadCleanup()
        {
            lock (lock_)
            {
                cleanups_++;
            }
        }
    }
}
