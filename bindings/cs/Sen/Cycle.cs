// === Cycle.cs ========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>One turn of a component. Time is the cycle's boundary, the same instant every read within it.</summary>
    public readonly struct Cycle
    {
        internal Cycle(TimeStamp time)
        {
            Time = time;
        }

        /// <summary>The cycle boundary, on the component's clock.</summary>
        public TimeStamp Time { get; }
    }
}
