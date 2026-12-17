// === CallFailedException.cs ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen
{
    /// <summary>
    /// A call that did not answer. The message is Sen's where it has one. A withheld call has no reason and is
    /// not this: its task is canceled.
    /// </summary>
    public sealed class CallFailedException : Exception
    {
        /// <summary>Builds the exception from its reason and message.</summary>
        /// <param name="reason">Why the call did not answer.</param>
        /// <param name="message">What failed, in Sen's words where Sen gave them.</param>
        public CallFailedException(CallFailureReason reason, string message)
            : base(message)
        {
            Reason = reason;
        }

        /// <summary>Builds the exception from its reason, its message and the exception that caused it.</summary>
        /// <param name="reason">Why the call did not answer.</param>
        /// <param name="message">What failed, in Sen's words where Sen gave them.</param>
        /// <param name="innerException">The exception that caused this one, or null.</param>
        public CallFailedException(CallFailureReason reason, string message, Exception? innerException)
            : base(message, innerException)
        {
            Reason = reason;
        }

        /// <summary>Why the call did not answer.</summary>
        public CallFailureReason Reason { get; }
    }
}
