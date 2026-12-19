// === SenException.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen
{
    /// <summary>Sen refused or could not do what was asked; the message is Sen's where it has one.</summary>
    public sealed class SenException : Exception
    {
        /// <summary>Builds the exception from its kind and message.</summary>
        /// <param name="kind">What kind of failure it reports.</param>
        /// <param name="message">What failed, in Sen's words where Sen gave them.</param>
        public SenException(SenErrorKind kind, string message)
            : base(message)
        {
            Kind = kind;
        }

        /// <summary>Builds the exception from its kind, its message and the exception that caused it.</summary>
        /// <param name="kind">What kind of failure it reports.</param>
        /// <param name="message">What failed, in Sen's words where Sen gave them.</param>
        /// <param name="innerException">The exception that caused this one, or null.</param>
        public SenException(SenErrorKind kind, string message, Exception? innerException)
            : base(message, innerException)
        {
            Kind = kind;
        }

        /// <summary>What kind of failure this is.</summary>
        public SenErrorKind Kind { get; }
    }
}
