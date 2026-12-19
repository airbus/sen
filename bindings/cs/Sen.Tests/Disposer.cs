// === Disposer.cs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using Sen.Interop;

namespace Sen.Tests
{
    // An author who kept their kernel in a field of their own component and ends it from inside a hook. That field
    // is the whole of how this route is reached: the runtime hands a component no route to its Kernel.
    internal sealed class Disposer : Component
    {
        internal enum Route
        {
            None,
            Load,
            Cycle,
            RunEnded
        }

        /// <summary>Which of the kernel's entries the hook calls: those the library can refuse by thread.</summary>
        internal enum Entry
        {
            Dispose,
            Join,
            Start
        }

        private readonly ManualResetEventSlim tried_ = new ManualResetEventSlim(false);
        private readonly ManualResetEventSlim cycledAfter_ = new ManualResetEventSlim(false);
        private readonly object lock_ = new object();
        private Kernel kernel_;
        private Exception caught_;
        private Exception caughtAgain_;
        private int attempts_;
        private bool insideDuringHook_;
        private bool stopSeenAfter_;
        private RunContext context_;

        internal Disposer(string name, ComponentOptions options)
            : base(name, options)
        {
        }

        /// <summary>Which hook makes the attempt. None leaves the component an ordinary one.</summary>
        internal Route From { get; set; }

        /// <summary>Which entry the hook calls. Each is the same refusal reached through a different entry.</summary>
        internal Entry Which { get; set; }

        /// <summary>Calls the entry a second time in the same hook, so the second refusal is read too.</summary>
        internal bool Twice { get; set; }

        /// <summary>Lets the refusal leave the hook, which is what an author who does not catch gets. The
        /// kernel object is untouched either way; what differs is what becomes of the component and the run.</summary>
        internal bool LetItEscape { get; set; }

        internal Exception Caught { get { lock (lock_) { return caught_; } } }

        /// <summary>What the second call threw when Twice is set, and null when it was never made.</summary>
        internal Exception CaughtAgain { get { lock (lock_) { return caughtAgain_; } } }

        internal int Attempts { get { lock (lock_) { return attempts_; } } }

        /// <summary>What the runtime's own marker read inside the hook, which the test reads outside it.</summary>
        internal bool InsideDuringHook { get { lock (lock_) { return insideDuringHook_; } } }

        /// <summary>Whether a stop had been asked for by the cycle after the attempt. A refused disposal
        /// asks for none, so this is what says the refusal changed nothing of the kernel's.</summary>
        internal bool StopSeenAfterAttempt { get { lock (lock_) { return stopSeenAfter_; } } }

        internal void Keep(Kernel kernel)
        {
            kernel_ = kernel;
        }

        internal bool WaitForAttempt(TimeSpan patience)
        {
            return tried_.Wait(patience);
        }

        /// <summary>Waits for a cycle after the attempt, which is also how the test knows the runner turns.</summary>
        internal bool WaitForCycleAfterAttempt(TimeSpan patience)
        {
            return cycledAfter_.Wait(patience);
        }

        protected override void OnLoad()
        {
            TryFrom(Route.Load);
        }

        protected override void OnRunStarting(RunContext context)
        {
            context_ = context;
        }

        protected override void OnCycle(Cycle cycle)
        {
            TryFrom(Route.Cycle);
            if (tried_.IsSet && !cycledAfter_.IsSet)
            {
                lock (lock_)
                {
                    stopSeenAfter_ = context_.StopRequested;
                }
                cycledAfter_.Set();
            }
        }

        protected override void OnRunEnded()
        {
            TryFrom(Route.RunEnded);
        }

        private void TryFrom(Route route)
        {
            lock (lock_)
            {
                insideDuringHook_ = HookThread.Inside;
            }
            if (route != From || kernel_ == null)
            {
                return;
            }
            lock (lock_)
            {
                if (attempts_ > 0)
                {
                    return;  // a cycle hook fires again and again, and one attempt is what is being checked
                }
                attempts_++;
            }
            try
            {
                CallTheEntry();
            }
            catch (Exception failure)
            {
                // Caught here: a throw from a hook fails the component, and this test needs the kernel
                // still running afterwards to ask whether the refusal changed anything. LetItEscape is the
                // other author, and what the run does to them is what the escaping tests pin.
                lock (lock_)
                {
                    caught_ = failure;
                }
                if (Twice)
                {
                    try
                    {
                        CallTheEntry();
                    }
                    catch (Exception again)
                    {
                        lock (lock_)
                        {
                            caughtAgain_ = again;
                        }
                    }
                }
                if (LetItEscape)
                {
                    throw;  // the finally below still runs, so the waiter is released either way
                }
            }
            finally
            {
                tried_.Set();
            }
        }

        private void CallTheEntry()
        {
            switch (Which)
            {
                case Entry.Join:
                    kernel_.Join();
                    break;
                case Entry.Start:
                    kernel_.Start();
                    break;
                default:
                    kernel_.Dispose();
                    break;
            }
        }
    }
}
