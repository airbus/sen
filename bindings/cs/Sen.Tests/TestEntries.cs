// === TestEntries.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;
using Sen.Interop;

namespace Sen.Tests
{
    // The C library's entries that only these tests call, which the runtime does not bind: each is bound at the call
    // from the library the runtime has loaded.
    internal static class TestEntries
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate Status SubscriptionCountFn(IntPtr subscription, out UIntPtr count);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate Status ObjectClassNameFn(IntPtr obj, byte[] buffer, UIntPtr cap, out UIntPtr needed);

        internal static Status SubscriptionCount(NativeApi api, IntPtr subscription, out UIntPtr count)
        {
            return Bind<SubscriptionCountFn>(api, "sen_subscription_count")(subscription, out count);
        }

        internal static Status ObjectClassName(NativeApi api, IntPtr obj, byte[] buffer, UIntPtr cap, out UIntPtr needed)
        {
            return Bind<ObjectClassNameFn>(api, "sen_object_class_name")(obj, buffer, cap, out needed);
        }

        private static T Bind<T>(NativeApi api, string name)
            where T : Delegate
        {
            return Marshal.GetDelegateForFunctionPointer<T>(api.Library.Export(name));
        }
    }
}
