// === PublicationRefusal.cs ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System.Collections.Generic;

namespace Sen
{
    /// <summary>
    /// Why Sen refused a publication. Sen refuses a name already used on the bus, and does not say which object's.
    /// Values are only appended, and one this enum does not name passes through as its number.
    /// </summary>
    public enum PublicationRefusalReason
    {
        /// <summary>The C library's zero, which names no reason.</summary>
        Unknown = 0,
        /// <summary>Another object on the bus already carries the name.</summary>
        DuplicateName = 1
    }

    /// <summary>
    /// Sen's refusal of one Source.Add, given once to its callback after the add returned and before the component's
    /// next cycle, on the component's thread. A batch is refused whole, so Objects is the whole batch.
    /// </summary>
    public sealed class PublicationRefusal
    {
        internal PublicationRefusal(PublicationRefusalReason reason, string detail, IReadOnlyList<NativeObject> objects)
        {
            Reason = reason;
            Detail = detail;
            Objects = objects;
        }

        /// <summary>Why Sen refused the publication.</summary>
        public PublicationRefusalReason Reason { get; }

        /// <summary>A sentence that says what was refused.</summary>
        public string Detail { get; }

        /// <summary>Every object of the refused Source.Add.</summary>
        public IReadOnlyList<NativeObject> Objects { get; }
    }
}
