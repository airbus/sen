// === ComponentOptions.cs =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>
    /// What a component declares of itself before the kernel exists. The component keeps a copy made when it is built,
    /// so a later change to these options does not reach it. CycleTime is a <see cref="Duration"/>: a TimeSpan counts
    /// 100 ns ticks and cannot hold a rate such as 90 Hz exactly.
    /// </summary>
    public sealed class ComponentOptions
    {
        /// <summary>
        /// The scheduling group. One by default; <see cref="KernelConfig.Add(Component)"/> refuses zero.
        /// </summary>
        public uint Group { get; set; } = 1U;

        /// <summary>
        /// The period between cycles. Unset or zero, the component runs at 30 Hz and Sen logs the warning it logs
        /// for a YAML build entry with no freqHz. <see cref="KernelConfig.Add(Component)"/> refuses a negative one.
        /// </summary>
        public Duration CycleTime { get; set; }

        /// <summary>
        /// Whether the component is not made for virtual time, as C++'s isRealTimeOnly(): under a virtual-time run
        /// mode its cycles keep to the clock on the wall.
        /// </summary>
        public bool RealTimeOnly { get; set; }

        /// <summary>
        /// The component's own parameters as a YAML map, or null for none. A C++ component gets these from the
        /// kernel's configuration file; one added from code declares its own. A document Sen cannot parse ends the
        /// process.
        /// </summary>
        public string? Parameters { get; set; }

        internal ComponentOptions Copy()
        {
            return new ComponentOptions
            {
                Group = Group,
                CycleTime = CycleTime,
                RealTimeOnly = RealTimeOnly,
                Parameters = Parameters
            };
        }
    }
}
