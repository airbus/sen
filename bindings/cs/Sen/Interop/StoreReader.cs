// === StoreReader.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace Sen.Interop
{
    // The size the marshaller gives a mirror, read once per type.
    internal static class SizeOf<T>
        where T : struct
    {
        internal static readonly int Bytes = Marshal.SizeOf(typeof(T));
    }

    /// <summary>
    /// The managed side of the store: the control block read once a cycle, and the bases behind it re-derived
    /// only when the generation says a buffer moved. Between two readings of one generation nothing has moved.
    /// </summary>
    internal sealed class StoreReader
    {
        internal const uint NoPosition = 0xffffffffu;

        private static readonly int CountOffset = (int)Marshal.OffsetOf(typeof(StoreSet), nameof(StoreSet.Count));
        private static readonly int GenerationOffset = (int)Marshal.OffsetOf(typeof(StoreView), nameof(StoreView.Generation));

        private readonly IntPtr viewAddress_;
        private StoreView view_;
        private SetBase[] sets_ = new SetBase[0];
        private ulong derivedAt_;
        private bool derived_;

        internal StoreReader(IntPtr viewAddress)
        {
            if (viewAddress == IntPtr.Zero)
            {
                throw new ArgumentException("the store's control block has no address", nameof(viewAddress));
            }
            viewAddress_ = viewAddress;
        }

        internal struct ColumnBase
        {
            internal uint PropertyId;
            internal uint Layout;
            internal uint Stride;
            internal IntPtr Cells;
        }

        internal struct SetBase
        {
            internal uint ClassId;
            internal IntPtr Address;
            internal uint Capacity;
            internal IntPtr Ids;
            internal IntPtr CommitTimes;
            internal IntPtr Indices;
            internal IntPtr Positions;
            internal IntPtr Generations;
            internal IntPtr Area;
            internal ColumnBase[] Columns;
        }

        internal ref readonly StoreView View
        {
            get { return ref view_; }
        }

        internal SetBase[] Sets
        {
            get { return sets_; }
        }

        /// <summary>Reads the control block for this cycle. Answers whether the bases had to be re-derived.</summary>
        internal bool Refresh()
        {
            view_ = Read<StoreView>(viewAddress_);
            if (derived_ && view_.Generation == derivedAt_)
            {
                return false;
            }
            Derive();
            derivedAt_ = view_.Generation;
            derived_ = true;
            return true;
        }

        /// <summary>
        /// Reads the control block again only if a buffer moved since the last reading. A read between the C library's
        /// cycle step and the subscription's own, from a refusal callback, would otherwise use the last cycle's bases.
        /// </summary>
        internal void RefreshIfMoved()
        {
            if (!derived_ || unchecked((ulong)Marshal.ReadInt64(viewAddress_, GenerationOffset)) != derivedAt_)
            {
                Refresh();
            }
        }

        /// <summary>The objects present in a set right now, which moves every cycle and is not a base.</summary>
        internal uint CountOf(int set)
        {
            return unchecked((uint)Marshal.ReadInt32(sets_[set].Address, CountOffset));
        }

        internal StoreSlot AddedAt(int index)
        {
            return Read<StoreSlot>(IntPtr.Add(view_.Added, index * (int)view_.SlotSize));
        }

        internal StoreSlot RemovedAt(int index)
        {
            return Read<StoreSlot>(IntPtr.Add(view_.Removed, index * (int)view_.SlotSize));
        }

        internal StoreChange ChangedAt(int index)
        {
            return Read<StoreChange>(IntPtr.Add(view_.Changed, index * (int)view_.ChangeSize));
        }

        internal ulong MaskWord(uint at)
        {
            return Read<ulong>(IntPtr.Add(view_.Masks, (int)at * sizeof(ulong)));
        }

        internal ReadOnlySpan<uint> Ids(int set, int count)
        {
            return Memory.Span<uint>(sets_[set].Ids, count);
        }

        internal ReadOnlySpan<long> CommitTimes(int set, int count)
        {
            return Memory.Span<long>(sets_[set].CommitTimes, count);
        }

        internal ReadOnlySpan<uint> Indices(int set, int count)
        {
            return Memory.Span<uint>(sets_[set].Indices, count);
        }

        internal ReadOnlySpan<uint> Positions(int set)
        {
            return Memory.Span<uint>(sets_[set].Positions, (int)sets_[set].Capacity);
        }

        internal ReadOnlySpan<uint> Generations(int set)
        {
            return Memory.Span<uint>(sets_[set].Generations, (int)sets_[set].Capacity);
        }

        /// <summary>Where one object's value for one column lies, and how many bytes of it there are.</summary>
        internal static void CellAt(in ColumnBase col, IntPtr area, uint position, out IntPtr address, out int length)
        {
            IntPtr cell = IntPtr.Add(col.Cells, (int)(position * col.Stride));
            if (col.Layout == (uint)CellLayout.Offset)
            {
                ReadOnlySpan<uint> pair = Memory.Span<uint>(cell, 2);
                address = IntPtr.Add(area, (int)pair[0]);
                length = (int)pair[1];
                return;
            }
            address = cell;
            length = (int)col.Stride;
        }

        private void Derive()
        {
            if (sets_.Length != (int)view_.SetCount)
            {
                sets_ = new SetBase[view_.SetCount];
            }
            for (int i = 0; i < sets_.Length; i++)
            {
                IntPtr address = IntPtr.Add(view_.Sets, i * (int)view_.SetSize);
                StoreSet set = Read<StoreSet>(address);
                SetBase derived;
                derived.ClassId = set.ClassId;
                derived.Address = address;
                derived.Capacity = set.Capacity;
                derived.Ids = set.Ids;
                derived.CommitTimes = set.CommitTimes;
                derived.Indices = set.Indices;
                derived.Positions = set.Positions;
                derived.Generations = set.Generations;
                derived.Area = set.Area;
                derived.Columns = new ColumnBase[set.ColumnCount];
                for (int c = 0; c < derived.Columns.Length; c++)
                {
                    StoreColumn column = Read<StoreColumn>(IntPtr.Add(set.Columns, c * (int)set.ColumnSize));
                    derived.Columns[c].PropertyId = column.PropertyId;
                    derived.Columns[c].Layout = column.Layout;
                    derived.Columns[c].Stride = column.Stride;
                    derived.Columns[c].Cells = column.Cells;
                }
                sets_[i] = derived;
            }
        }

        private static T Read<T>(IntPtr address)
            where T : struct
        {
            ReadOnlySpan<byte> bytes = Memory.Span<byte>(address, SizeOf<T>.Bytes);
            return Unsafe.ReadUnaligned<T>(ref MemoryMarshal.GetReference(bytes));
        }
    }

    // sen_cell_layout: how a column's cells hold their values.
    internal enum CellLayout
    {
        Unknown = 0,
        Inline = 1,
        Offset = 2
    }
}
