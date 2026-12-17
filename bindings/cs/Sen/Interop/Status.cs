// === Status.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen.Interop
{
    // sen_status, value for value.
    internal enum Status
    {
        Ok = 0,
        InvalidArgument = 1,
        WrongThread = 2,
        NotFound = 3,
        TypeMismatch = 4,
        BufferTooSmall = 5,
        State = 6,
        NotOwned = 7,
        Unsupported = 8,
        Internal = 10,
        Refused = 11,
        Detached = 12,
        ContractMismatch = 13,
        NoSuchMember = 14
    }

    // sen_abi_struct: the structs the C library publishes a layout for.
    internal enum AbiStruct
    {
        Unknown = 0,
        ComponentDesc = 1,
        ComponentHooks = 2,
        KernelHooks = 3,
        StoreView = 4,
        StoreSet = 5,
        StoreColumn = 6,
        StoreSlot = 7,
        Deadline = 8,
        Counts = 9,
        DrThreshold = 10,
        DrConfig = 11,
        StoreChange = 12,
        ImplTable = 13,
        RecordingSummary = 14,
        RecordingEntry = 15
    }

    // sen_pass: what an init hook reports. UNKNOWN is zero and counts as a failure.
    internal enum Pass
    {
        Unknown = 0,
        Done = 1,
        NotDone = 2,
        Failed = 3
    }

    internal static class Abi
    {
        // SEN_ABI_VERSION: the library refuses any other at declare.
        internal const uint Version = 1;
    }
}
