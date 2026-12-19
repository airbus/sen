// === HookThread.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen.Interop
{
    /// <summary>
    /// Whether this thread is inside one of the author's hooks. The library refuses to wait for or end the
    /// kernel on either thread a hook is entered on, and Kernel.Dispose asks this before it calls anything.
    /// </summary>
    internal static class HookThread
    {
        [ThreadStatic]
        private static bool inside_;

        internal static bool Inside
        {
            get { return inside_; }
        }

        /// <summary>Marks the thread and answers what it held, which the hook's exit gives back.</summary>
        internal static bool Enter()
        {
            bool previous = inside_;
            inside_ = true;
            return previous;
        }

        internal static void Leave(bool previous)
        {
            inside_ = previous;
        }
    }
}
