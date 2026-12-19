// === Forgetter.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;
using Sen.Interop;

namespace Sen.Tests
{
    // An author who forgets: it registers on a real object's property and, left alone, disposes nothing. What
    // the runtime's release does with that is what the counts then say. DisposeAtRunEnded makes it the
    // author who remembers, and FailAfterRegistering makes it the one no managed hook fires for.
    internal sealed class Forgetter : Component
    {
        private const int MemberProperty = 1;

        private readonly object lock_ = new object();
        private readonly ManualResetEventSlim registered_ = new ManualResetEventSlim(false);
        private readonly List<string> steps_ = new List<string>();
        private readonly LoggerFinder finder_;

        private IDisposable watch_;
        private int cycles_;
        private bool gaveUp_;

        internal Forgetter(string name, ComponentOptions options)
            : base(name, options)
        {
            finder_ = new LoggerFinder(this);
        }

        /// <summary>Set to have it throw from the cycle once the registration is open.</summary>
        internal bool FailAfterRegistering { get; set; }

        /// <summary>Set to have it dispose its own registration, which is the author who does not forget.</summary>
        internal bool DisposeAtRunEnded { get; set; }

        /// <summary>Set to have its own OnRunEnded throw, which must not stop the release that follows it.</summary>
        internal bool ThrowAtRunEnded { get; set; }

        internal string[] Steps { get { lock (lock_) { return steps_.ToArray(); } } }

        /// <summary>True if it found no object to register on, within its cycles or for good.</summary>
        internal bool GaveUp { get { lock (lock_) { return gaveUp_; } } }

        internal bool WaitForRegistration(TimeSpan patience)
        {
            return registered_.Wait(patience);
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
            cycles_++;
            if (watch_ != null)
            {
                return;
            }
            // Asked again every cycle: with two components in one kernel, one of them can see the Logger class
            // before logmaster has published it and the other not, so opening once would make which works a race.
            if (!Watch())
            {
                GiveUpIfOutOfCycles();
                return;
            }
            registered_.Set();
            if (FailAfterRegistering)
            {
                // From here no managed hook of this component fires again: the C library suppresses run_ended,
                // unload and post_unload_cleanup on the failure, and Sen's executor skips an error runner.
                throw new InvalidOperationException("the cycle hook failed on purpose, holding a registration");
            }
        }

        // Signalled so the test fails at once saying why: signalled without a registration and saying nothing, it
        // would assert counts with nothing to leak, and pass for that reason.
        private void GiveUpIfOutOfCycles()
        {
            if (registered_.IsSet || (!finder_.Refused && cycles_ < LoggerFinder.CycleBudget))
            {
                return;
            }
            Say("no object to register on within " + cycles_ + " cycles: " + finder_.SubscriptionStatus + " "
                + finder_.LastRefusal);
            lock (lock_)
            {
                gaveUp_ = true;
            }
            registered_.Set();
        }

        // Recorded so a test can see whether any of them fires once the component has failed.
        protected override void OnRunEnded()
        {
            Say("run_ended");
            if (DisposeAtRunEnded && watch_ != null)
            {
                watch_.Dispose();
                watch_ = null;
            }
            if (ThrowAtRunEnded)
            {
                throw new InvalidOperationException("the run-ended hook failed on purpose, holding a registration");
            }
        }

        protected override void OnUnload()
        {
            Say("unload");
        }

        protected override void OnPostUnloadCleanup()
        {
            Say("post_unload_cleanup");
        }

        // Registers on level of the first Logger; false until there is one. Nothing here releases the source or the
        // subscription either: what the author leaves is what the release must find.
        private bool Watch()
        {
            IntPtr obj = finder_.TrySubscribe() && finder_.Count() > 0 ? finder_.ObjectAt(0U) : IntPtr.Zero;
            uint levelId;
            if (obj == IntPtr.Zero
                || NativeApi.MemberId(MemberProperty, Memory.NulTerminatedUtf8("level"), out levelId) != Status.Ok)
            {
                return false;
            }
            watch_ = ObjectCalls.OnChanged(this, obj, levelId, delegate { });
            Say("registered on level at cycle " + cycles_);
            return true;
        }
    }
}
