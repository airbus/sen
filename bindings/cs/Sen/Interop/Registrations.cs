// === Registrations.cs ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;

namespace Sen.Interop
{
    /// <summary>What a delivered event or change hands the runtime before the generated code decodes it.</summary>
    internal delegate void RawDelivery(byte[] payload, EventInfo info);

    /// <summary>
    /// One registration the C library holds. The callback runs on the component's runner; the record lives until
    /// the C library frees it, at the release.
    /// </summary>
    internal sealed class RegistrationRecord
    {
        internal IntPtr Handle;
        internal IObjectHost? Owner;
        internal RawDelivery? Deliver;
        internal bool Delivering;

        internal void Fire(byte[] payload, long commitTimeNs)
        {
            RawDelivery? deliver = Deliver;
            if (deliver != null)
            {
                Delivering = true;
                try
                {
                    deliver(payload, new EventInfo(new TimeStamp(commitTimeNs)));
                }
                finally
                {
                    Delivering = false;
                }
            }
        }
    }

    // The library calls these for as long as the registration lives, so the delegates are static fields, for the
    // reason Hooks gives.
    internal static class Registrations
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void EventFn(IntPtr user, IntPtr obj, IntPtr args, UIntPtr argsLen, long commitTimeNs);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void ChangedFn(IntPtr user, IntPtr obj, IntPtr block, UIntPtr blockLen, long commitTimeNs);

        private static readonly EventFn event_ = Raised;
        private static readonly ChangedFn changed_ = Moved;
        private static readonly Hooks.FreeFn free_ = LetGo;

        internal static readonly IntPtr Event = Marshal.GetFunctionPointerForDelegate(event_);
        internal static readonly IntPtr Changed = Marshal.GetFunctionPointerForDelegate(changed_);
        internal static readonly IntPtr Free = Marshal.GetFunctionPointerForDelegate(free_);

        private static void Raised(IntPtr user, IntPtr obj, IntPtr args, UIntPtr argsLen, long commitTimeNs)
        {
            Deliver(user, args, argsLen, commitTimeNs);
        }

        private static void Moved(IntPtr user, IntPtr obj, IntPtr block, UIntPtr blockLen, long commitTimeNs)
        {
            Deliver(user, block, blockLen, commitTimeNs);
        }

        private static void Deliver(IntPtr user, IntPtr payload, UIntPtr length, long commitTimeNs)
        {
            // Entered as the component's hooks are: the author's code on its runner, where the library refuses the
            // kernel's blocking entries, an object may be built and an await resumes on this thread. A record with
            // no component is marked as a hook is, so a Kernel.Dispose here is refused before it asks for a stop.
            RegistrationRecord? record = null;
            IObjectHost? owner = null;
            Component.Entered entered = default(Component.Entered);
            bool wasInAHook = false;
            bool inside = false;
            try
            {
                record = Handles.Target(user) as RegistrationRecord;
                owner = record?.Owner;
                if (owner != null)
                {
                    entered = owner.EnterDrain();
                }
                else
                {
                    wasInAHook = HookThread.Enter();
                }
                inside = true;
                // A component whose handler or hook has thrown runs no more of its handlers.
                if (record != null && (owner == null || !owner.HasFailed))
                {
                    record.Fire(Memory.Bytes(payload, length), commitTimeNs);
                }
            }
            catch (Exception failure)
            {
                // A delivery answers nothing and a throw must not reach C: the component's next hook reports it.
                record?.Owner?.Core.KeepFailure(failure);
            }
            finally
            {
                if (inside && owner != null)
                {
                    Component.Leave(in entered);
                }
                else if (inside)
                {
                    HookThread.Leave(wasInAHook);
                }
            }
        }

        private static void LetGo(IntPtr user)
        {
            try
            {
                Handles.Release(user);
            }
            catch (Exception)
            {
            }
        }
    }
}
