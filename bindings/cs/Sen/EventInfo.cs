// === EventInfo.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>
    /// What comes with a delivered event or change. <see cref="CommitTime"/> is the owner's last commit before
    /// the raise; the instant of the emission is not carried.
    /// </summary>
    public readonly struct EventInfo
    {
        internal EventInfo(TimeStamp commitTime)
        {
            CommitTime = commitTime;
        }

        /// <summary>The time of the owner's last commit before the raise.</summary>
        public TimeStamp CommitTime { get; }

        /// <summary>Writes what came with the delivery.</summary>
        /// <returns>
        /// "CommitTime=" and the time as TimeStamp writes it, as "CommitTime=1970-01-01T00:00:01.500000001Z".
        /// </returns>
        public override string ToString()
        {
            return "CommitTime=" + CommitTime;
        }
    }
}
