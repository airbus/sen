// === LogLevel.cs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>
    /// How important a log line is: Sen's own levels, in Sen's order, which the kernel maps onto the library it
    /// logs through.
    /// </summary>
    public enum LogLevel
    {
        /// <summary>Unexpected behaviour that does not stop the run but is worth watching.</summary>
        Warn = 0,

        /// <summary>Something specific stopped working.</summary>
        Error = 1,

        /// <summary>The run, or something it cannot do without, is failing.</summary>
        Critical = 2,

        /// <summary>Every step, for following the code through.</summary>
        Trace = 3,

        /// <summary>Detail for working out why something went wrong.</summary>
        Debug = 4,

        /// <summary>The ordinary path, going as it should.</summary>
        Info = 5,

        /// <summary>Nothing.</summary>
        Off = 6
    }
}
