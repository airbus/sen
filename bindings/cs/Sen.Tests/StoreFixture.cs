// === StoreFixture.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using Sen;
using Sen.Interop;

namespace Sen.Tests
{
    // A column as the store lays one out: which property, how its cells hold their values, how wide a cell is.
    internal struct ColumnSpec
    {
        internal uint PropertyId;
        internal CellLayout Layout;
        internal uint Stride;

        internal ColumnSpec(uint propertyId, CellLayout layout, uint stride)
        {
            PropertyId = propertyId;
            Layout = layout;
            Stride = stride;
        }
    }

    // A store's control block in native memory, laid out through the same mirrors the runtime reads, which are checked
    // against the library's published layouts when it loads. The tests seed it and publish cycles, standing in for the
    // C library's side of a subscription.
    internal sealed class StoreFixture : IDisposable, INativeSubscription
    {
        private readonly List<IntPtr> blocks_ = new List<IntPtr>();
        private readonly Dictionary<string, ObjectId> byName_ = new Dictionary<string, ObjectId>();
        private readonly ColumnSpec[] specs_;
        private readonly uint classId_;

        private IntPtr viewBlock_;
        private IntPtr setsBlock_;
        private IntPtr columnsBlock_;
        private IntPtr addedBlock_;
        private IntPtr removedBlock_;
        private IntPtr changedBlock_;
        private IntPtr masksBlock_;
        private IntPtr idsBlock_;
        private IntPtr timesBlock_;
        private IntPtr indicesBlock_;
        private IntPtr positionsBlock_;
        private IntPtr generationsBlock_;
        private IntPtr areaBlock_;
        private IntPtr[] cellBlocks_;

        private uint capacity_;
        private uint count_;
        private uint areaUsed_;
        private uint areaBytes_;
        private ulong generation_;
        private ulong cycle_;
        private bool released_;

        private readonly List<uint> freeIndices_ = new List<uint>();
        private readonly List<StoreSlot> added_ = new List<StoreSlot>();
        private readonly List<StoreSlot> removed_ = new List<StoreSlot>();
        private readonly List<StoreChange> changes_ = new List<StoreChange>();
        private readonly List<ulong> masks_ = new List<ulong>();

        internal StoreFixture(uint classId, uint capacity, uint areaBytes, params ColumnSpec[] columns)
        {
            classId_ = classId;
            specs_ = columns;
            viewBlock_ = Alloc(SizeOf<StoreView>.Bytes);
            setsBlock_ = Alloc(SizeOf<StoreSet>.Bytes);
            columnsBlock_ = Alloc(SizeOf<StoreColumn>.Bytes * Math.Max(1, columns.Length));
            Grow(capacity, areaBytes);
        }

        internal ulong Generation
        {
            get { return generation_; }
        }

        public IntPtr View
        {
            get { return viewBlock_; }
        }

        internal bool Released
        {
            get { return released_; }
        }

        /// <summary>Fresh buffers for a wider set, as a growth event does, and the generation says so.</summary>
        internal void Grow(uint capacity, uint areaBytes)
        {
            uint wasCapacity = capacity_;
            uint[] ids = ReadWords(idsBlock_, wasCapacity);
            long[] times = ReadLongs(timesBlock_, wasCapacity);
            uint[] indices = ReadWords(indicesBlock_, wasCapacity);
            uint[] positions = ReadWords(positionsBlock_, wasCapacity);
            uint[] generations = ReadWords(generationsBlock_, wasCapacity);
            byte[] area = new byte[areaUsed_];
            if (areaBlock_ != IntPtr.Zero && areaUsed_ > 0)
            {
                Marshal.Copy(areaBlock_, area, 0, (int)areaUsed_);
            }
            byte[][] cells = ReadCells();

            capacity_ = capacity;
            areaBytes_ = areaBytes;
            idsBlock_ = Alloc(sizeof(uint) * (int)capacity);
            timesBlock_ = Alloc(sizeof(long) * (int)capacity);
            indicesBlock_ = Alloc(sizeof(uint) * (int)capacity);
            positionsBlock_ = Alloc(sizeof(uint) * (int)capacity);
            generationsBlock_ = Alloc(sizeof(uint) * (int)capacity);
            areaBlock_ = Alloc((int)Math.Max(1U, areaBytes));
            if (areaUsed_ > 0)
            {
                Marshal.Copy(area, 0, areaBlock_, (int)areaUsed_);
            }
            IntPtr[] fresh = new IntPtr[specs_.Length];
            for (int c = 0; c < specs_.Length; c++)
            {
                fresh[c] = Alloc((int)(specs_[c].Stride * capacity));
                if (cells != null && cells[c] != null && cells[c].Length > 0)
                {
                    Marshal.Copy(cells[c], 0, fresh[c], cells[c].Length);
                }
            }
            cellBlocks_ = fresh;

            // What the old buffers held is carried over; a slot the set has never used is free.
            for (uint i = 0; i < capacity; i++)
            {
                bool known = i < wasCapacity;
                Marshal.WriteInt32(idsBlock_, (int)(i * sizeof(uint)), known ? unchecked((int)ids[i]) : 0);
                Marshal.WriteInt64(timesBlock_, (int)(i * sizeof(long)), known ? times[i] : 0L);
                Marshal.WriteInt32(indicesBlock_, (int)(i * sizeof(uint)), known ? unchecked((int)indices[i]) : 0);
                Marshal.WriteInt32(positionsBlock_, (int)(i * sizeof(uint)),
                                   known ? unchecked((int)positions[i]) : unchecked((int)StoreReader.NoPosition));
                Marshal.WriteInt32(generationsBlock_, (int)(i * sizeof(uint)), known ? unchecked((int)generations[i]) : 0);
            }
            // Every per-cycle list is as wide as the set: one cycle may name every object it holds.
            int words = (specs_.Length + 63) / 64;
            addedBlock_ = Alloc(SizeOf<StoreSlot>.Bytes * (int)capacity);
            removedBlock_ = Alloc(SizeOf<StoreSlot>.Bytes * (int)capacity);
            changedBlock_ = Alloc(SizeOf<StoreChange>.Bytes * (int)capacity);
            masksBlock_ = Alloc(sizeof(ulong) * (int)capacity * words);
            for (uint i = wasCapacity; i < capacity; i++)
            {
                freeIndices_.Add(i);
            }
            generation_++;
        }

        private static uint[] ReadWords(IntPtr block, uint count)
        {
            uint[] values = new uint[count];
            for (uint i = 0; i < count; i++)
            {
                values[i] = unchecked((uint)Marshal.ReadInt32(block, (int)(i * sizeof(uint))));
            }
            return values;
        }

        private static long[] ReadLongs(IntPtr block, uint count)
        {
            long[] values = new long[count];
            for (uint i = 0; i < count; i++)
            {
                values[i] = Marshal.ReadInt64(block, (int)(i * sizeof(long)));
            }
            return values;
        }

        /// <summary>Puts an object at a dense position, as an arrival or a move does.</summary>
        private void Place(uint position, uint index, uint id, long commitTimeNs)
        {
            CheckIndex(index);
            CheckPosition(position);
            Marshal.WriteInt32(idsBlock_, (int)(position * sizeof(uint)), unchecked((int)id));
            Marshal.WriteInt64(timesBlock_, (int)(position * sizeof(long)), commitTimeNs);
            Marshal.WriteInt32(indicesBlock_, (int)(position * sizeof(uint)), unchecked((int)index));
            Marshal.WriteInt32(positionsBlock_, (int)(index * sizeof(uint)), unchecked((int)position));
        }

        /// <summary>The id a seeded object is published under, so a test can name it without holding a table.</summary>
        internal static uint IdOfSeed(int seed)
        {
            return 9000U + (uint)seed;
        }

        internal uint Count
        {
            get { return count_; }
        }

        /// <summary>
        /// An object takes the next place at the end, as the store's own arrival does: its stable index maps to
        /// that place and the cycle reports it. The generation of a reused index was raised when it was freed.
        /// </summary>
        internal uint Arrive(uint id, long commitTimeNs, out uint index)
        {
            if (freeIndices_.Count == 0)
            {
                throw new InvalidOperationException("the set has no free slot; give the fixture more capacity");
            }
            index = freeIndices_[freeIndices_.Count - 1];
            freeIndices_.RemoveAt(freeIndices_.Count - 1);
            uint position = count_++;
            Place(position, index, id, commitTimeNs);
            for (int c = 0; c < specs_.Length; c++)
            {
                Zero(cellBlocks_[c], (int)(position * specs_[c].Stride), (int)specs_[c].Stride);
            }
            Arrived(index, id);
            return position;
        }

        private void CheckIndex(uint index)
        {
            if (index >= capacity_)
            {
                throw new ArgumentOutOfRangeException(nameof(index),
                    "stable index " + index + " is past the set's capacity of " + capacity_);
            }
        }

        private void CheckPosition(uint position)
        {
            if (position >= capacity_)
            {
                throw new ArgumentOutOfRangeException(nameof(position),
                    "position " + position + " is past the set's capacity of " + capacity_);
            }
        }

        /// <summary>
        /// The store's compaction, which the contract promises a binding may rely on: the last place fills the
        /// hole, cells and all, and the freed index has its generation raised.
        /// </summary>
        internal void Depart(uint index)
        {
            uint position = PositionOf(index);
            uint generation = GenerationOf(index);
            uint id = IdAt(position);
            uint last = count_ - 1U;
            if (position != last)
            {
                uint movedIndex = IndexAt(last);
                Place(position, movedIndex, IdAt(last), CommitTimeAt(last));
                for (int c = 0; c < specs_.Length; c++)
                {
                    int stride = (int)specs_[c].Stride;
                    byte[] bytes = new byte[stride];
                    Marshal.Copy(IntPtr.Add(cellBlocks_[c], (int)(last * stride)), bytes, 0, stride);
                    Marshal.Copy(bytes, 0, IntPtr.Add(cellBlocks_[c], (int)(position * stride)), stride);
                }
            }
            count_--;
            FreeIndex(index);
            Departed(index, generation, id);
        }

        internal uint PositionOf(uint index)
        {
            return unchecked((uint)Marshal.ReadInt32(positionsBlock_, (int)(index * sizeof(uint))));
        }

        internal uint IndexAt(uint position)
        {
            return unchecked((uint)Marshal.ReadInt32(indicesBlock_, (int)(position * sizeof(uint))));
        }

        internal uint IdAt(uint position)
        {
            return unchecked((uint)Marshal.ReadInt32(idsBlock_, (int)(position * sizeof(uint))));
        }

        internal long CommitTimeAt(uint position)
        {
            return Marshal.ReadInt64(timesBlock_, (int)(position * sizeof(long)));
        }

        private void SetGeneration(uint index, uint generation)
        {
            CheckIndex(index);
            Marshal.WriteInt32(generationsBlock_, (int)(index * sizeof(uint)), unchecked((int)generation));
        }

        internal uint GenerationOf(uint index)
        {
            CheckIndex(index);
            return unchecked((uint)Marshal.ReadInt32(generationsBlock_, (int)(index * sizeof(uint))));
        }

        /// <summary>Frees a stable index: its place is empty and its generation is raised, as a departure does.</summary>
        private void FreeIndex(uint index)
        {
            CheckIndex(index);
            freeIndices_.Add(index);
            Marshal.WriteInt32(positionsBlock_, (int)(index * sizeof(uint)), unchecked((int)StoreReader.NoPosition));
            SetGeneration(index, GenerationOf(index) + 1U);
        }

        internal void SetCommitTime(uint position, long commitTimeNs)
        {
            Marshal.WriteInt64(timesBlock_, (int)(position * sizeof(long)), commitTimeNs);
        }

        /// <summary>Writes a value into a cell: in place for an inline column, into the area for an offset one.</summary>
        internal void Seed(uint position, int column, byte[] wire)
        {
            CheckPosition(position);
            ColumnSpec spec = specs_[column];
            if (spec.Layout == CellLayout.Inline)
            {
                byte[] padded = new byte[spec.Stride];
                Array.Copy(wire, padded, Math.Min(wire.Length, padded.Length));
                Marshal.Copy(padded, 0, IntPtr.Add(cellBlocks_[column], (int)(position * spec.Stride)), padded.Length);
                return;
            }
            if (areaUsed_ + wire.Length > areaBytes_)
            {
                throw new InvalidOperationException("the fixture's area is full; give the fixture more bytes");
            }
            Marshal.Copy(wire, 0, IntPtr.Add(areaBlock_, (int)areaUsed_), wire.Length);
            IntPtr cell = IntPtr.Add(cellBlocks_[column], (int)(position * spec.Stride));
            Marshal.WriteInt32(cell, 0, unchecked((int)areaUsed_));
            Marshal.WriteInt32(cell, 4, wire.Length);
            areaUsed_ += (uint)wire.Length;
        }

        private void Arrived(uint index, uint id)
        {
            StoreSlot slot = default;
            slot.Size = (uint)SizeOf<StoreSlot>.Bytes;
            slot.Set = 0U;
            slot.Index = index;
            slot.Generation = GenerationOf(index);
            slot.Id = id;
            added_.Add(slot);
        }

        private void Departed(uint index, uint generation, uint id)
        {
            StoreSlot slot = default;
            slot.Size = (uint)SizeOf<StoreSlot>.Bytes;
            slot.Set = 0U;
            slot.Index = index;
            slot.Generation = generation;
            slot.Id = id;
            removed_.Add(slot);
        }

        /// <summary>Records that this object's cells moved in this cycle, and which of its columns.</summary>
        internal void Changed(uint position, params int[] columns)
        {
            int words = (specs_.Length + 63) / 64;
            StoreChange entry = default;
            entry.Size = (uint)SizeOf<StoreChange>.Bytes;
            entry.Set = 0U;
            entry.Position = position;
            entry.MasksAt = (uint)masks_.Count;
            for (int w = 0; w < words; w++)
            {
                masks_.Add(0UL);
            }
            foreach (int column in columns)
            {
                masks_[(int)entry.MasksAt + (column / 64)] |= 1UL << (column % 64);
            }
            changes_.Add(entry);
        }

        internal void Name(string name, uint id)
        {
            byName_[name] = new ObjectId(id);
        }

        /// <summary>Ends the cycle: the lists, the counts and the control block as a binding then reads them.</summary>
        internal void Publish()
        {
            cycle_++;
            if (added_.Count > (int)capacity_ || removed_.Count > (int)capacity_
                || changes_.Count > (int)capacity_ || masks_.Count > (int)capacity_ * ((specs_.Length + 63) / 64))
            {
                throw new InvalidOperationException("a cycle named more objects than the set can hold; "
                                                    + "give the fixture more capacity");
            }
            WriteList(addedBlock_, added_);
            WriteList(removedBlock_, removed_);
            for (int i = 0; i < changes_.Count; i++)
            {
                Marshal.StructureToPtr(changes_[i], IntPtr.Add(changedBlock_, i * SizeOf<StoreChange>.Bytes), false);
            }
            for (int i = 0; i < masks_.Count; i++)
            {
                Marshal.WriteInt64(masksBlock_, i * sizeof(ulong), unchecked((long)masks_[i]));
            }

            for (int c = 0; c < specs_.Length; c++)
            {
                StoreColumn column = default;
                column.Size = (uint)SizeOf<StoreColumn>.Bytes;
                column.PropertyId = specs_[c].PropertyId;
                column.Layout = (uint)specs_[c].Layout;
                column.Stride = specs_[c].Stride;
                column.Cells = cellBlocks_[c];
                Marshal.StructureToPtr(column, IntPtr.Add(columnsBlock_, c * SizeOf<StoreColumn>.Bytes), false);
            }

            StoreSet set = default;
            set.Size = (uint)SizeOf<StoreSet>.Bytes;
            set.ClassId = classId_;
            set.ColumnCount = (uint)specs_.Length;
            set.ColumnSize = (uint)SizeOf<StoreColumn>.Bytes;
            set.Columns = columnsBlock_;
            set.Count = count_;
            set.Capacity = capacity_;
            set.Ids = idsBlock_;
            set.CommitTimes = timesBlock_;
            set.Indices = indicesBlock_;
            set.Positions = positionsBlock_;
            set.Generations = generationsBlock_;
            set.Area = areaBlock_;
            set.AreaBytes = areaBytes_;
            Marshal.StructureToPtr(set, setsBlock_, false);

            StoreView view = default;
            view.Size = (uint)SizeOf<StoreView>.Bytes;
            view.Generation = generation_;
            view.Cycle = cycle_;
            view.SetCount = 1U;
            view.SetSize = (uint)SizeOf<StoreSet>.Bytes;
            view.Sets = setsBlock_;
            view.AddedCount = (uint)added_.Count;
            view.RemovedCount = (uint)removed_.Count;
            view.SlotSize = (uint)SizeOf<StoreSlot>.Bytes;
            view.Added = addedBlock_;
            view.Removed = removedBlock_;
            view.MappedBytes = 0UL;
            view.ChangedCount = (uint)changes_.Count;
            view.ChangeSize = (uint)SizeOf<StoreChange>.Bytes;
            view.Changed = changedBlock_;
            view.Masks = masksBlock_;
            Marshal.StructureToPtr(view, viewBlock_, false);

            added_.Clear();
            removed_.Clear();
            changes_.Clear();
            masks_.Clear();
        }

        public bool TryFindByName(string name, out ObjectId id)
        {
            return byName_.TryGetValue(name, out id);
        }

        /// <summary>The name a test gave the object at this slot, or one made from its id; null once it has left.</summary>
        public string NameAt(uint set, uint index, uint generation)
        {
            if (index >= capacity_ || GenerationOf(index) != generation || PositionOf(index) >= Count)
            {
                return null;
            }
            uint id = IdAt(PositionOf(index));
            foreach (KeyValuePair<string, ObjectId> named in byName_)
            {
                if (named.Value.Value == id)
                {
                    return named.Key;
                }
            }
            return "object-" + id;
        }

        public Task<RequestOutcome> Request(uint set, uint index, uint generation, uint propertyId, byte[] value,
                                            Sen.Deadline deadline)
        {
            Requests++;
            LastRequest = (set, index, generation, propertyId, value);
            return Task.FromResult(RequestOutcome.Staged());
        }

        public Task<TResult> Call<TResult>(uint set, uint index, uint generation, uint methodId, byte[] args,
                                           Sen.Deadline deadline, Func<byte[], TResult> decode)
        {
            Calls++;
            return Task.FromResult(default(TResult));
        }

        /// <summary>How many calls reached the C library's side.</summary>
        internal int Calls { get; private set; }

        public IDisposable OnEvent(IObjectHost owner, uint set, uint index, uint generation, uint eventId,
                                   RawDelivery deliver)
        {
            return new Unregistered();
        }

        public IDisposable OnChanged(IObjectHost owner, uint set, uint index, uint generation, uint propertyId,
                                     RawDelivery deliver)
        {
            return new Unregistered();
        }

        private sealed class Unregistered : IDisposable
        {
            public void Dispose()
            {
            }
        }

        /// <summary>How many requests reached the C library's side, and what the last one carried.</summary>
        internal int Requests { get; private set; }

        internal (uint Set, uint Index, uint Generation, uint PropertyId, byte[] Value) LastRequest
        {
            get;
            private set;
        }

        public void Release()
        {
            released_ = true;
        }

        public void Dispose()
        {
            foreach (IntPtr block in blocks_)
            {
                Marshal.FreeHGlobal(block);
            }
            blocks_.Clear();
        }

        private byte[][] ReadCells()
        {
            if (cellBlocks_ == null)
            {
                return null;
            }
            byte[][] cells = new byte[specs_.Length][];
            for (int c = 0; c < specs_.Length; c++)
            {
                cells[c] = new byte[specs_[c].Stride * count_];
                if (cells[c].Length > 0)
                {
                    Marshal.Copy(cellBlocks_[c], cells[c], 0, cells[c].Length);
                }
            }
            return cells;
        }

        private void WriteList(IntPtr block, List<StoreSlot> slots)
        {
            for (int i = 0; i < slots.Count; i++)
            {
                Marshal.StructureToPtr(slots[i], IntPtr.Add(block, i * SizeOf<StoreSlot>.Bytes), false);
            }
        }

        private static void Zero(IntPtr block, int at, int count)
        {
            for (int i = 0; i < count; i++)
            {
                Marshal.WriteByte(block, at + i, 0);
            }
        }

        private IntPtr Alloc(int bytes)
        {
            IntPtr block = Marshal.AllocHGlobal(bytes);
            for (int i = 0; i < bytes; i++)
            {
                Marshal.WriteByte(block, i, 0);
            }
            blocks_.Add(block);
            return block;
        }
    }
}
