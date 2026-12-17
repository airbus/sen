// === SenErrorKind.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>What kind of failure a <see cref="SenException"/> reports.</summary>
    public enum SenErrorKind
    {
        /// <summary>
        /// Not allowed in the current state, such as adding to a configuration already made into a kernel.
        /// </summary>
        State,

        /// <summary>Sen refused what was asked, such as a value or a name; the message says why.</summary>
        Refused,

        /// <summary>The object or component it names is gone, and nothing more will happen on it.</summary>
        Detached,

        /// <summary>
        /// Sen raised an error, or the library or this runtime failed, such as on bytes that do not decode. When code
        /// of yours threw first, its exception is the <see cref="System.Exception.InnerException"/>.
        /// </summary>
        Internal
    }
}
