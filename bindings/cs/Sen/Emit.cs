// === Emit.cs =========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>
    /// When a raised event is dispatched, as C++'s <c>sen::Emit</c>: at the owner's commit, or <see cref="Now"/>,
    /// which Sen also queues and never sends to another process.
    /// </summary>
    public enum Emit
    {
        /// <summary>Dispatched at the owner's commit, as C++'s <c>Emit::onCommit</c>.</summary>
        OnCommit = 0,
        /// <summary>Asks for dispatch at the raise, as C++'s <c>Emit::now</c>.</summary>
        Now = 1
    }
}
