// === Errors.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen.Interop
{
    /// <summary>
    /// The one mapping from a status of the C library to the exception its caller throws. A caller that means something
    /// else by one status for its entry tests that status first and says why.
    /// </summary>
    internal static class Errors
    {
        /// <summary>
        /// The exception for a status other than Ok: what failed, then the library's message. A null what gives the
        /// library's message alone, for a refusal whose text is Sen's own.
        /// </summary>
        internal static Exception For(NativeApi api, Status status, string? what)
        {
            string message = api.LastError();
            return For(status, what == null ? message : what + ": " + message);
        }

        /// <summary>
        /// The same with the whole text given, and the author's exception that caused the failure, or null.
        /// </summary>
        internal static Exception For(Status status, string text, Exception? innerException = null)
        {
            switch (status)
            {
                case Status.WrongThread:
                    return new WrongThreadException(text, innerException);
                case Status.Detached:
                    return new SenException(SenErrorKind.Detached, text, innerException);
                case Status.State:
                case Status.NotOwned:
                    return new SenException(SenErrorKind.State, text, innerException);
                case Status.InvalidArgument:
                case Status.NotFound:
                case Status.NoSuchMember:
                case Status.Unsupported:
                case Status.Refused:
                case Status.ContractMismatch:
                    return new SenException(SenErrorKind.Refused, text, innerException);
                default:
                    // Internal, a type mismatch, a buffer the runtime sized wrong, or a status this runtime does not know.
                    return new SenException(SenErrorKind.Internal, text, innerException);
            }
        }

        /// <summary>Throws what For gives; nothing for Ok.</summary>
        internal static void Check(NativeApi api, Status status, string? what)
        {
            if (status != Status.Ok)
            {
                throw For(api, status, what);
            }
        }

        /// <summary>
        /// An author's exception as one line for Sen, which reports it in its own message and log: the exception's type
        /// and message. The exception itself, with its stack, stays on the C# side.
        /// </summary>
        internal static string TextOf(Exception failure)
        {
            return failure.GetType().Name + ": " + failure.Message;
        }
    }
}
