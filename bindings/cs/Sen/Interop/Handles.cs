// === Handles.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;
using System.Threading;

namespace Sen.Interop
{
    // Every managed object the library can call back into is held by a handle taken here and released here, and
    // the pair is counted: a run that ends cleanly gives back every hold it took, so a leak shows as a count that
    // does not fall back.
    internal static class Handles
    {
        private static int live_;

        /// <summary>
        /// For tests only, compared before and after a run: how many managed objects the library could still call back
        /// into. An export holds one for the process's life.
        /// </summary>
        internal static int Live
        {
            get { return Volatile.Read(ref live_); }
        }

        /// <summary>Holds an object against collection and answers the pointer the library carries for it.</summary>
        internal static IntPtr Hold(object target)
        {
            if (target == null)
            {
                throw new ArgumentNullException(nameof(target));
            }
            IntPtr pointer = GCHandle.ToIntPtr(GCHandle.Alloc(target));
            Interlocked.Increment(ref live_);
            return pointer;
        }

        /// <summary>The object a held pointer names, or null for a pointer that is not one.</summary>
        internal static object? Target(IntPtr pointer)
        {
            return pointer == IntPtr.Zero ? null : GCHandle.FromIntPtr(pointer).Target;
        }

        /// <summary>Lets an object go. Called once per hold, from the library's own free callback.</summary>
        internal static void Release(IntPtr pointer)
        {
            if (pointer == IntPtr.Zero)
            {
                return;
            }
            GCHandle.FromIntPtr(pointer).Free();
            Interlocked.Decrement(ref live_);
        }
    }
}
