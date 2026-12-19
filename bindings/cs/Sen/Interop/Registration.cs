// === Registration.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen.Interop
{
    /// <summary>
    /// What the release at the stop calls in place of Dispose, which would meet the author's thread rule. A
    /// registration releases its detached handle, which sen_registration_release frees from any thread once the
    /// host's stop has ended it; a subscription or a source only marks itself released, the C library having
    /// released it before.
    /// </summary>
    internal interface IReleasedAtStop
    {
        void ReleaseAtStop();
    }

    /// <summary>
    /// What a registration hands back: disposing releases it and drops the callbacks already queued. Dispose
    /// from a field in <c>OnRunEnded</c>; a <c>using</c> declaration disposes before the first delivery.
    /// </summary>
    internal sealed class Registration : IDisposable, IReleasedAtStop
    {
        private readonly RegistrationRecord record_;
        private readonly IObjectHost owner_;
        private readonly NativeApi api_;
        private readonly int thread_;

        internal Registration(RegistrationRecord record, IObjectHost owner, NativeApi api)
        {
            record_ = record;
            owner_ = owner;
            api_ = api;
            // Registering is the runner's, so the thread that built this is the thread that may release it.
            thread_ = Environment.CurrentManagedThreadId;
        }

        public void Dispose()
        {
            // After the run the release at the stop has released it and its thread has gone: nothing is left to do,
            // from any thread, as for a subscription, a source or an object.
            if (owner_.Core.ReleaseHasRun)
            {
                return;
            }
            // During the run the thread check comes first: a second disposal from the wrong thread is the same
            // defect as a first one, and refusing it only while the handle is live would make the refusal a property
            // of the first use.
            if (Environment.CurrentManagedThreadId != thread_)
            {
                throw new WrongThreadException(
                    "a registration is released on the thread it was opened on; this is thread "
                    + Environment.CurrentManagedThreadId + " and it was opened on " + thread_
                    + ". Releasing it elsewhere erases from a vector the owner's dispatch is walking");
            }
            if (record_.Delivering)
            {
                // The C library refuses a release from inside the registration's own delivery: nothing more reaches the
                // handler from here, and the release runs on the runner once this delivery has returned.
                record_.Deliver = null;
                owner_.HandToRunner(state => ((Registration)state!).Dispose(), this);
                return;
            }
            owner_.Untrack(this);
            Release();
        }

        void IReleasedAtStop.ReleaseAtStop()
        {
            Release();
        }

        private void Release()
        {
            if (record_.Handle == IntPtr.Zero)
            {
                return;
            }
            // Nothing more is delivered through this record, whatever the release answers.
            record_.Deliver = null;
            // A refused release frees nothing and leaves the handle valid, so the record keeps it for a later release.
            Errors.Check(api_, api_.RegistrationRelease(record_.Handle), "releasing a registration");
            record_.Handle = IntPtr.Zero;
        }
    }
}
