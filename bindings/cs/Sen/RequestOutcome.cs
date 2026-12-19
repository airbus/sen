// === RequestOutcome.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>
    /// What a request answered; a failure of the call itself is <see cref="CallFailedException"/>. Accepted
    /// means the owner staged the value, readable at the requester's first drain after the owner's commit.
    /// </summary>
    public readonly struct RequestOutcome
    {
        private RequestOutcome(bool accepted, string message)
        {
            Accepted = accepted;
            Message = message;
        }

        /// <summary>Whether the owner staged the value.</summary>
        public bool Accepted { get; }

        /// <summary>The opposite of Accepted: the owner declined the request.</summary>
        public bool Refused
        {
            get { return !Accepted; }
        }

        /// <summary>Sen's text for a refusal; empty when accepted.</summary>
        public string Message { get; }

        internal static RequestOutcome Staged()
        {
            return new RequestOutcome(true, string.Empty);
        }

        internal static RequestOutcome Declined(string message)
        {
            return new RequestOutcome(false, message ?? string.Empty);
        }

        /// <summary>Writes the outcome.</summary>
        /// <returns>"Accepted", or "Refused: " followed by the message.</returns>
        public override string ToString()
        {
            return Accepted ? "Accepted" : "Refused: " + Message;
        }
    }
}
