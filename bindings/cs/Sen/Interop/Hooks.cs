// === Hooks.cs ========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;

namespace Sen.Interop
{
    internal enum HookKind
    {
        Preload,
        Load,
        RunStarting,
        Cycle,
        RunEnded,
        Unload,
        PostUnloadCleanup
    }

    // The library calls these for the kernel's life, so the delegates they are taken from are static fields:
    // GetFunctionPointerForDelegate does not keep its delegate alive, and a field read at the call site would
    // not be a root either. The pointers below are read once, when this type is first touched.
    internal static class Hooks
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate Status HookFn(IntPtr user, IntPtr component);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate Pass InitFn(IntPtr user, IntPtr component, out long retryAfterNs);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void FreeFn(IntPtr user);

        private static readonly HookFn preload_ = EnterPreload;
        private static readonly HookFn load_ = EnterLoad;
        private static readonly InitFn init_ = EnterInit;
        private static readonly HookFn runStarting_ = EnterRunStarting;
        private static readonly HookFn cycle_ = EnterCycle;
        private static readonly HookFn runEnded_ = EnterRunEnded;
        private static readonly HookFn unload_ = EnterUnload;
        private static readonly HookFn postUnloadCleanup_ = EnterPostUnloadCleanup;
        private static readonly FreeFn free_ = LetGo;

        internal static readonly IntPtr Preload = Marshal.GetFunctionPointerForDelegate(preload_);
        internal static readonly IntPtr Load = Marshal.GetFunctionPointerForDelegate(load_);
        internal static readonly IntPtr Init = Marshal.GetFunctionPointerForDelegate(init_);
        internal static readonly IntPtr RunStarting = Marshal.GetFunctionPointerForDelegate(runStarting_);
        internal static readonly IntPtr Cycle = Marshal.GetFunctionPointerForDelegate(cycle_);
        internal static readonly IntPtr RunEnded = Marshal.GetFunctionPointerForDelegate(runEnded_);
        internal static readonly IntPtr Unload = Marshal.GetFunctionPointerForDelegate(unload_);
        internal static readonly IntPtr PostUnloadCleanup = Marshal.GetFunctionPointerForDelegate(postUnloadCleanup_);
        internal static readonly IntPtr Free = Marshal.GetFunctionPointerForDelegate(free_);

        private static Status EnterPreload(IntPtr user, IntPtr component)
        {
            return Dispatch(user, component, HookKind.Preload);
        }

        private static Status EnterLoad(IntPtr user, IntPtr component)
        {
            return Dispatch(user, component, HookKind.Load);
        }

        private static Status EnterRunStarting(IntPtr user, IntPtr component)
        {
            return Dispatch(user, component, HookKind.RunStarting);
        }

        private static Status EnterCycle(IntPtr user, IntPtr component)
        {
            return Dispatch(user, component, HookKind.Cycle);
        }

        private static Status EnterRunEnded(IntPtr user, IntPtr component)
        {
            return Dispatch(user, component, HookKind.RunEnded);
        }

        private static Status EnterUnload(IntPtr user, IntPtr component)
        {
            return Dispatch(user, component, HookKind.Unload);
        }

        private static Status EnterPostUnloadCleanup(IntPtr user, IntPtr component)
        {
            return Dispatch(user, component, HookKind.PostUnloadCleanup);
        }

        private static Status Dispatch(IntPtr user, IntPtr component, HookKind kind)
        {
            // Resolving the handle is inside the guard too: a pointer that is not one throws here, and an
            // exception leaving this frame would unwind into C.
            try
            {
                Component? target = Handles.Target(user) as Component;
                if (target == null)
                {
                    return Status.Internal;
                }
                return target.EnterHook(component, kind);
            }
            catch (Exception)
            {
                return Status.Internal;
            }
        }

        private static Pass EnterInit(IntPtr user, IntPtr component, out long retryAfterNs)
        {
            retryAfterNs = 0L;
            try
            {
                Component? target = Handles.Target(user) as Component;
                if (target == null)
                {
                    return Pass.Failed;
                }
                return target.EnterInit(component, out retryAfterNs);
            }
            catch (Exception)
            {
                return Pass.Failed;
            }
        }

        private static void LetGo(IntPtr user)
        {
            // A free callback has no status to answer with and no component to report through, so a throw here
            // would go into C.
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
