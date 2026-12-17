// === WideClass.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using Sen;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Tests
{
    // A class of seventy properties, wider than one 64-bit mask word: the patch loop reads a second word only for a
    // class this wide.
    internal static class WideClass
    {
        internal const uint FirstId = 200U;
        internal const int ColumnCount = 70;

        internal static ColumnSpec[] Columns()
        {
            ColumnSpec[] columns = new ColumnSpec[ColumnCount];
            for (int i = 0; i < ColumnCount; i++)
            {
                columns[i] = new ColumnSpec(FirstId + (uint)i, CellLayout.Inline, 4U);
            }
            return columns;
        }

        internal static int Value(int seed, int column)
        {
            return (seed * 1000) + column;
        }
    }

    // The values behind one wide object, in an array where generated code has seventy fields: a copy of this row
    // shares them, so it serves the mask test alone and no test that copies rows.
    internal struct WideRow
    {
        public int[] Values { get; internal set; }
    }

    internal sealed class WideSubscription : Subscription<WideRow, PlainObject>
    {
        internal WideSubscription(SubscriptionHandle handle)
            : base(handle)
        {
        }

        protected override void ReadCell(ref WideRow row, uint propertyId, in Cell cell)
        {
            if (row.Values == null)
            {
                row.Values = new int[WideClass.ColumnCount];
            }
            row.Values[(int)(propertyId - WideClass.FirstId)] = cell.Read<int>();
        }

        protected override void SetCommitTime(ref WideRow row, TimeStamp at)
        {
        }

        protected override PlainObject MakeObject(in ObjectCore core)
        {
            return new PlainObject(in core);
        }
    }
}
