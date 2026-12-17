// === IStoreCells.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen.Interop
{
    /// <summary>
    /// One property of one object read where the store holds it, as a C++ reckoner reads its proxy: how Sen.Util
    /// reads, on the component's runner only. A cell's bytes are the store's own and good until the next cycle's read.
    /// </summary>
    internal interface IStoreCells
    {
        /// <summary>
        /// The component whose runner reads the subscription; null for a subscription with no component.
        /// </summary>
        IObjectHost? Owner { get; }

        /// <summary>Throws WrongThreadException off the runner, as every read of the subscription does.</summary>
        void CheckThread();

        /// <summary>The column of a selected property and whether it is inline, with the width of its cells.</summary>
        bool TryColumn(uint propertyId, out int column, out bool inline, out int width);

        /// <summary>The slot of a present object, which a departure and a reuse cannot carry onto another.</summary>
        bool TryLocate(ObjectId id, out uint index, out uint generation);

        /// <summary>The object's cell for the column, and its last commit time; false once the object has left.</summary>
        bool TryCell(uint index, uint generation, int column, out ReadOnlySpan<byte> wire, out long commitTimeNs);
    }
}
