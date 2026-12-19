// === Spread.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>
    /// The smallest and largest commit time in a subscription's set. Two objects of one producer can carry different
    /// commit times; the spread reports how far apart they are.
    /// </summary>
    public readonly struct Spread
    {
        /// <summary>A spread from the smallest and the largest commit time.</summary>
        /// <param name="smallest">The smallest commit time in the set.</param>
        /// <param name="largest">The largest commit time in the set.</param>
        public Spread(TimeStamp smallest, TimeStamp largest)
        {
            Smallest = smallest;
            Largest = largest;
        }

        /// <summary>The smallest commit time in the set.</summary>
        public TimeStamp Smallest { get; }

        /// <summary>The largest commit time in the set.</summary>
        public TimeStamp Largest { get; }

        /// <summary>The distance from <see cref="Smallest"/> to <see cref="Largest"/>.</summary>
        public Duration Width
        {
            get { return Largest - Smallest; }
        }
    }
}
