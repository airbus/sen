// === WrongThreadException.cs =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen
{
    /// <summary>
    /// A subscription, row, run context, handle or object used off the thread it belongs to, or a kernel started,
    /// joined or disposed from a thread the C library refuses. Nothing has changed. A <see cref="Snapshot{TRow}"/> is
    /// readable from any thread.
    /// </summary>
    public sealed class WrongThreadException : InvalidOperationException
    {
        /// <summary>Builds the exception with its message.</summary>
        /// <param name="message">What was used, and on which thread.</param>
        public WrongThreadException(string message)
            : base(message)
        {
        }

        /// <summary>Builds the exception with its message and the exception that caused it.</summary>
        /// <param name="message">What was used, and on which thread.</param>
        /// <param name="innerException">The exception that caused this one, or null.</param>
        public WrongThreadException(string message, Exception? innerException)
            : base(message, innerException)
        {
        }
    }
}
