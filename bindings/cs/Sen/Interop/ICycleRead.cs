// === ICycleRead.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen.Interop
{
    /// <summary>What the component brings up to date at each cycle, on its runner, before the author's hook.</summary>
    internal interface ICycleRead
    {
        void Advance();

        /// <summary>The run has ended and the library has released what this read from: what was read stays, the rest has gone.</summary>
        void RunEnded();
    }
}
