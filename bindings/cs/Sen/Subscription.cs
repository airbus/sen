// === Subscription.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.ComponentModel;
using System.Threading.Tasks;
using Sen.Impl;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// The objects of one class a query selects, as C++'s sen::Subscription holds them, read from the store each
    /// cycle. Objects gives each with its name, its properties and its methods. Rows gives the same values as one
    /// packed array, for a loop over many objects where speed matters; a row's place changes as objects come and go.
    /// </summary>
    /// <typeparam name="TRow">
    /// The class's generated row: a field per selected property, and the commit time.
    /// </typeparam>
    /// <typeparam name="TObject">The class's generated object.</typeparam>
    /// <remarks>
    /// Use it on the component's thread; <see cref="Snapshot()"/> copies the rows for another thread. In OnRunEnded the
    /// last cycle's rows and objects stay readable; a subscription still open after it is released.
    /// </remarks>
    public abstract class Subscription<TRow, TObject>
        : IDisposable, IObjectOwner, IObjectMaker<TObject>, ICycleRead, IReleasedAtStop, IStoreCells
        where TRow : struct
        where TObject : struct, IObject
    {
        // A typed subscription lays every matching object out in one set, fixed when it opens.
        private const int TheSet = 0;

        private readonly SubscriptionHandle handle_;
        private readonly StoreReader reader_;
        private readonly ByteStore bytes_ = new ByteStore();
        private readonly IObjectHost? owner_;
        private readonly int thread_;

        private TRow[] rows_ = new TRow[0];
        private uint[] positionOfIndex_ = new uint[0];
        // What an object needs of its slot, copied at its arrival: an object and its row then agree on the last
        // read, and both stay readable once the library has freed the store.
        private uint[] indexOfPosition_ = new uint[0];
        private uint[] generationOfIndex_ = new uint[0];
        private uint[] idOfIndex_ = new uint[0];
        private string?[] nameOfIndex_ = new string?[0];
        private ulong[] arrivalStamp_ = new ulong[0];
        private ObjectId[] added_ = new ObjectId[8];
        private ObjectId[] removed_ = new ObjectId[8];
        private uint[] vacated_ = new uint[8];
        private ulong stamp_;
        private bool[] keeps_ = new bool[0];
        private int addedCount_;
        private int removedCount_;
        private int count_;
        private bool disposed_;
        private bool ended_;

        /// <summary>
        /// For generated code: builds the subscription over the handle a generated Subscribe opened; a handle serves
        /// one subscription. Once the run has started it is built on the component's thread.
        /// </summary>
        /// <param name="handle">The handle the generated Subscribe opened; not null.</param>
        /// <exception cref="ArgumentNullException"><paramref name="handle"/> is null.</exception>
        /// <exception cref="InvalidOperationException">The handle serves a subscription already.</exception>
        /// <exception cref="WrongThreadException">
        /// Built off the component's thread once the run has started.
        /// </exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected Subscription(SubscriptionHandle handle)
        {
            if (handle == null)
            {
                throw new ArgumentNullException(nameof(handle));
            }
            handle.Consume();
            handle_ = handle;
            reader_ = new StoreReader(handle.Native.View);
            owner_ = handle.Owner;
            // Kept for a subscription with no component alone. An owned subscription asks its component at every
            // check: the runner is recorded as the run starts, and a copy taken here would freeze the opening thread.
            thread_ = Environment.CurrentManagedThreadId;
            if (owner_ != null)
            {
                // Once the run has started the cycle's list is the runner's, so an owned one is built there.
                int runner = owner_.RunnerThread;
                if (runner != 0 && runner != thread_)
                {
                    throw new WrongThreadException(
                        "a subscription is built on its component's runner once the run has started; this is thread "
                        + thread_ + " and the runner is " + runner);
                }
                owner_.Core.Opened(this);
                owner_.Track(this);
            }
        }

        /// <summary>How many objects are present. Their rows are Rows[0] to Rows[Count - 1].</summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public int Count
        {
            get
            {
                CheckThread();
                ThrowIfDisposed();
                return count_;
            }
        }

        /// <summary>This cycle's rows. A row's fields are good for this cycle; a copy of one reads stale.</summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public ReadOnlySpan<TRow> Rows
        {
            get
            {
                CheckThread();
                ThrowIfDisposed();
                return new ReadOnlySpan<TRow>(rows_, 0, count_);
            }
        }

        /// <summary>The objects that joined the set this cycle.</summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public ReadOnlySpan<ObjectId> Added
        {
            get
            {
                CheckThread();
                ThrowIfDisposed();
                return new ReadOnlySpan<ObjectId>(added_, 0, addedCount_);
            }
        }

        /// <summary>The objects that left the set this cycle.</summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public ReadOnlySpan<ObjectId> Removed
        {
            get
            {
                CheckThread();
                ThrowIfDisposed();
                return new ReadOnlySpan<ObjectId>(removed_, 0, removedCount_);
            }
        }

        /// <summary>
        /// The objects present, as C++'s getObjects(): Objects[i] is the object whose values are in Rows[i]. Each is
        /// built where it is read, so the list holds none and reading one allocates nothing.
        /// </summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public ObjectList<TObject> Objects
        {
            get
            {
                CheckThread();
                ThrowIfDisposed();
                return new ObjectList<TObject>(this, count_);
            }
        }

        /// <summary>
        /// The smallest and largest commit time in the set, walked when it is asked for; both default for an empty set
        /// and once the run has ended.
        /// </summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public Spread Spread
        {
            get
            {
                CheckThread();
                ThrowIfDisposed();
                if (count_ == 0 || ended_)
                {
                    return new Spread(default, default);
                }
                ReadOnlySpan<long> times = reader_.CommitTimes(TheSet, count_);
                long smallest = times[0];
                long largest = times[0];
                for (int i = 1; i < count_; i++)
                {
                    smallest = times[i] < smallest ? times[i] : smallest;
                    largest = times[i] > largest ? times[i] : largest;
                }
                return new Spread(new TimeStamp(smallest), new TimeStamp(largest));
            }
        }

        /// <summary>Finds a present object by the name its producer published it under.</summary>
        /// <param name="name">The object's name; null finds nothing.</param>
        /// <param name="found">The object, or the default value when none is found.</param>
        /// <returns>True when an object of that name is present.</returns>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public bool TryGet(string? name, out TObject found)
        {
            CheckThread();
            ThrowIfDisposed();
            found = default;
            if (name == null)
            {
                return false;
            }
            if (ended_)
            {
                // The library's own lookup has gone with the store; the names kept at each arrival have not.
                for (int position = 0; position < count_; position++)
                {
                    if (string.Equals(nameOfIndex_[indexOfPosition_[position]], name, StringComparison.Ordinal))
                    {
                        found = ObjectAtPosition(position);
                        return true;
                    }
                }
                return false;
            }
            ObjectId id;
            return handle_.Native.TryFindByName(name, out id) && TryGet(id, out found);
        }

        /// <summary>Finds a present object by its id, which is what <see cref="Added"/> lists.</summary>
        /// <param name="id">The object's id.</param>
        /// <param name="found">The object, or the default value when none is found.</param>
        /// <returns>True when an object of that id is present.</returns>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public bool TryGet(ObjectId id, out TObject found)
        {
            CheckThread();
            ThrowIfDisposed();
            for (int position = 0; position < count_; position++)
            {
                if (idOfIndex_[indexOfPosition_[position]] == id.Value)
                {
                    found = ObjectAtPosition(position);
                    return true;
                }
            }
            found = default;
            return false;
        }

        /// <summary>
        /// For generated code: the row of an object of this subscription, which is what a generated property reads:
        /// the values of the last cycle's read.
        /// </summary>
        /// <param name="core">The object's core.</param>
        /// <returns>A reference to the object's row in <see cref="Rows"/>.</returns>
        /// <exception cref="SenException">
        /// Detached when the object has left its subscription, or names none.
        /// </exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        public static ref readonly TRow RowOf(in ObjectCore core)
        {
            Subscription<TRow, TObject>? owner = core.Owner as Subscription<TRow, TObject>;
            if (owner == null)
            {
                throw new SenException(SenErrorKind.Detached, "this names no object");
            }
            return ref owner.RowAt(core.SlotIndex, core.SlotGeneration);
        }

        /// <summary>A copy of this cycle's rows, readable from any thread until it is disposed.</summary>
        /// <returns>The copy; dispose it when done.</returns>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="ObjectDisposedException">The subscription is disposed.</exception>
        public Snapshot<TRow> Snapshot()
        {
            CheckThread();
            ThrowIfDisposed();
            return new Snapshot<TRow>(rows_, count_);
        }

        /// <summary>
        /// Releases the subscription and its rows, on the component's thread. A second call does nothing.
        /// </summary>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        public void Dispose()
        {
            if (disposed_)
            {
                return;
            }
            CheckThread();
            disposed_ = true;
            if (owner_ != null)
            {
                // Off the cycle's list, or the next cycle's read would meet a disposed subscription and fail.
                owner_.Core.Closed(this);
                owner_.Untrack(this);
            }
            handle_.Native.Release();
            Clear();
        }

        void ICycleRead.Advance()
        {
            Advance();
        }

        // The library frees the store before the run-ended hook. The last cycle's objects and rows, copies held here,
        // stay readable in it, as a C++ component's lists do after its loop; a call through one answers gone.
        void ICycleRead.RunEnded()
        {
            ended_ = true;
        }

        // The C library released it before the release at the stop runs, so nothing is called. Marking it disposed
        // keeps a later Dispose from reaching its record once that dies with the component's.
        void IReleasedAtStop.ReleaseAtStop()
        {
            if (disposed_)
            {
                return;
            }
            disposed_ = true;
            owner_!.Core.Closed(this);  // only a subscription with a component is tracked, so released at the stop
            Clear();
        }

        /// <summary>For generated code: writes one selected property's value into its field of the row.</summary>
        /// <param name="row">The row to write.</param>
        /// <param name="propertyId">The property's id.</param>
        /// <param name="cell">The value as the store holds it.</param>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected abstract void ReadCell(ref TRow row, uint propertyId, in Cell cell);

        /// <summary>For generated code: stamps the row with its object's commit time.</summary>
        /// <param name="row">The row to stamp.</param>
        /// <param name="at">The object's commit time.</param>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected abstract void SetCommitTime(ref TRow row, TimeStamp at);

        /// <summary>For generated code: builds the class's own object over what every object carries.</summary>
        /// <param name="core">What every object of the subscription carries.</param>
        /// <returns>The object of the generated class.</returns>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected abstract TObject MakeObject(in ObjectCore core);

        /// <summary>
        /// For generated code: whether reading this property keeps bytes in the byte store though its cell is inline,
        /// as a bounded value holding a sequence does. A variable-length cell is always taken to keep bytes.
        /// </summary>
        /// <param name="propertyId">The property's id.</param>
        /// <returns>True when reading it keeps bytes. The base answers false.</returns>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected virtual bool KeepsBytes(uint propertyId)
        {
            return false;
        }

        /// <summary>
        /// The cycle's read, run before the component's hook: the departures, the rows they move, the arrivals,
        /// and then one patch per property the store says moved. Nothing else is touched.
        /// </summary>
        internal void Advance()
        {
            CheckThread();
            ThrowIfDisposed();
            reader_.Refresh();
            ref readonly StoreView view = ref reader_.View;
            if (view.SetCount == 0)
            {
                return;
            }
            stamp_++;
            int newCount = (int)reader_.CountOf(TheSet);
            EnsureCapacity(reader_.Sets[TheSet].Capacity, newCount);

            int vacatedCount = ReadDepartures(in view);
            ReadArrivals(in view);
            count_ = newCount;
            ReSeat(vacatedCount, newCount);
            FillArrivals(in view);
            ApplyChanges(in view);
        }

        void IObjectOwner.CheckThread()
        {
            CheckThread();
        }

        string IObjectOwner.NameOf(uint set, uint index, uint generation)
        {
            if (disposed_)
            {
                throw new SenException(SenErrorKind.Detached, "the subscription this object came from is disposed");
            }
            string? name = Present(index, generation) ? nameOfIndex_[index] : null;
            if (name == null)
            {
                throw new SenException(SenErrorKind.Detached, "the object has left the subscription");
            }
            return name;
        }

        // Whether the slot still holds the object it held when this object was taken, as of the last cycle's read.
        private bool Present(uint index, uint generation)
        {
            return index < (uint)positionOfIndex_.Length && generationOfIndex_[index] == generation
                   && positionOfIndex_[index] != StoreReader.NoPosition;
        }

        private ref readonly TRow RowAt(uint index, uint generation)
        {
            CheckThread();
            ThrowIfDisposed();
            if (!Present(index, generation))
            {
                throw new SenException(SenErrorKind.Detached, "the object has left the subscription");
            }
            return ref rows_[positionOfIndex_[index]];
        }

        IObjectHost? IStoreCells.Owner
        {
            get { return owner_; }
        }

        void IStoreCells.CheckThread()
        {
            CheckThread();
        }

        bool IStoreCells.TryColumn(uint propertyId, out int column, out bool inline, out int width)
        {
            CheckThread();
            ThrowIfDisposed();
            reader_.RefreshIfMoved();
            column = -1;
            inline = false;
            width = 0;
            if (reader_.Sets.Length == 0)
            {
                return false;
            }
            StoreReader.ColumnBase[] columns = reader_.Sets[TheSet].Columns;
            for (int c = 0; c < columns.Length; c++)
            {
                if (columns[c].PropertyId == propertyId)
                {
                    column = c;
                    inline = columns[c].Layout == (uint)CellLayout.Inline;
                    width = (int)columns[c].Stride;
                    return true;
                }
            }
            return false;
        }

        bool IStoreCells.TryLocate(ObjectId id, out uint index, out uint generation)
        {
            CheckThread();
            ThrowIfDisposed();
            reader_.RefreshIfMoved();
            index = 0;
            generation = 0;
            if (reader_.Sets.Length == 0)
            {
                return false;
            }
            // The store's own count, which a read before this cycle's Advance has not copied yet.
            int count = (int)reader_.CountOf(TheSet);
            ReadOnlySpan<uint> ids = reader_.Ids(TheSet, count);
            for (int position = 0; position < count; position++)
            {
                if (ids[position] == id.Value)
                {
                    index = reader_.Indices(TheSet, count)[position];
                    generation = reader_.Generations(TheSet)[(int)index];
                    return true;
                }
            }
            return false;
        }

        bool IStoreCells.TryCell(uint index, uint generation, int column, out ReadOnlySpan<byte> wire,
                                 out long commitTimeNs)
        {
            CheckThread();
            wire = default;
            commitTimeNs = 0;
            if (disposed_)
            {
                return false;
            }
            reader_.RefreshIfMoved();
            StoreReader.SetBase[] sets = reader_.Sets;
            if (sets.Length == 0 || index >= sets[TheSet].Capacity || column < 0 || column >= sets[TheSet].Columns.Length
                || reader_.Generations(TheSet)[(int)index] != generation)
            {
                return false;
            }
            uint position = reader_.Positions(TheSet)[(int)index];
            if (position == StoreReader.NoPosition)
            {
                return false;
            }
            IntPtr address;
            int length;
            StoreReader.CellAt(in sets[TheSet].Columns[column], sets[TheSet].Area, position, out address, out length);
            wire = Memory.Span<byte>(address, length);
            commitTimeNs = reader_.CommitTimes(TheSet, (int)position + 1)[(int)position];
            return true;
        }

        bool IObjectOwner.StillAt(uint set, uint index, uint generation)
        {
            // From a refusal callback the store has moved past this subscription's last read; read where it is now.
            if (disposed_ || ended_)
            {
                return false;
            }
            reader_.RefreshIfMoved();
            if (set != TheSet || index >= reader_.Sets[TheSet].Capacity)
            {
                return false;
            }
            return reader_.Generations(TheSet)[(int)index] == generation
                   && reader_.Positions(TheSet)[(int)index] != StoreReader.NoPosition;
        }

        Task<RequestOutcome> IObjectOwner.Request(uint set, uint index, uint generation, uint propertyId, byte[]? value,
                                                  Deadline deadline)
        {
            // A disposed subscription answers as IsAlive does, and its native subscription is never reached.
            if (!((IObjectOwner)this).StillAt(set, index, generation))
            {
                return ObjectCalls.Gone(disposed_ ? "the subscription this object came from is disposed"
                                                 : "the object has left the subscription");
            }
            return handle_.Native.Request(set, index, generation, propertyId, value, deadline);
        }

        Task<TResult> IObjectOwner.Call<TResult>(uint set, uint index, uint generation, uint methodId, byte[]? args,
                                                 Deadline deadline, Func<byte[], TResult>? decode)
        {
            if (!((IObjectOwner)this).StillAt(set, index, generation))
            {
                return ObjectCalls.Gone<TResult>(disposed_ ? "the subscription this object came from is disposed"
                                                          : "the object has left the subscription");
            }
            return handle_.Native.Call(set, index, generation, methodId, args, deadline, decode);
        }

        IDisposable IObjectOwner.OnEvent(uint set, uint index, uint generation, uint eventId, RawDelivery deliver)
        {
            CheckStillThere(set, index, generation);
            return handle_.Native.OnEvent(handle_.Owner, set, index, generation, eventId, deliver);
        }

        IDisposable IObjectOwner.OnChanged(uint set, uint index, uint generation, uint propertyId, RawDelivery deliver)
        {
            CheckStillThere(set, index, generation);
            return handle_.Native.OnChanged(handle_.Owner, set, index, generation, propertyId, deliver);
        }

        // A registration has no task to fail, so an object that has gone throws where a call answers ObjectGone.
        private void CheckStillThere(uint set, uint index, uint generation)
        {
            if (!((IObjectOwner)this).StillAt(set, index, generation))
            {
                throw new SenException(SenErrorKind.Detached,
                                       disposed_ ? "the subscription this object came from is disposed"
                                                 : "the object has left the subscription");
            }
        }

        void IObjectMaker<TObject>.CheckThread()
        {
            CheckThread();
        }

        TObject IObjectMaker<TObject>.ObjectAtPosition(int position)
        {
            return ObjectAtPosition(position);
        }

        // From what the last cycle's read kept, so the object and Rows[position] are the same object.
        private TObject ObjectAtPosition(int position)
        {
            uint index = indexOfPosition_[position];
            return MakeObject(new ObjectCore(this, TheSet, index, generationOfIndex_[index],
                                             new ObjectId(idOfIndex_[index])));
        }

        private int ReadDepartures(in StoreView view)
        {
            removedCount_ = 0;
            int vacatedCount = 0;
            for (int i = 0; i < (int)view.RemovedCount; i++)
            {
                StoreSlot slot = reader_.RemovedAt(i);
                if (slot.Set != TheSet)
                {
                    continue;
                }
                Grow(ref removed_, removedCount_ + 1);
                removed_[removedCount_++] = new ObjectId(slot.Id);
                uint was = positionOfIndex_[slot.Index];
                if (was == StoreReader.NoPosition)
                {
                    continue;
                }
                positionOfIndex_[slot.Index] = StoreReader.NoPosition;
                nameOfIndex_[slot.Index] = null;
                Grow(ref vacated_, vacatedCount + 1);
                vacated_[vacatedCount++] = was;
            }
            return vacatedCount;
        }

        private void ReadArrivals(in StoreView view)
        {
            addedCount_ = 0;
            for (int i = 0; i < (int)view.AddedCount; i++)
            {
                StoreSlot slot = reader_.AddedAt(i);
                if (slot.Set != TheSet)
                {
                    continue;
                }
                Grow(ref added_, addedCount_ + 1);
                added_[addedCount_++] = new ObjectId(slot.Id);
                // Stamped before the re-seat, which is how a vacated place an arrival took is told from one a
                // surviving object was moved into.
                arrivalStamp_[slot.Index] = stamp_;
            }
        }

        private void ReSeat(int vacatedCount, int newCount)
        {
            if (vacatedCount == 0)
            {
                return;
            }
            ReadOnlySpan<uint> indices = reader_.Indices(TheSet, newCount);
            for (int k = 0; k < vacatedCount; k++)
            {
                uint place = vacated_[k];
                if (place >= (uint)newCount)
                {
                    continue;  // a departure at the end moves nothing into the place it left
                }
                uint index = indices[(int)place];
                if (arrivalStamp_[index] == stamp_)
                {
                    continue;  // an arrival took the place; its row is written whole below
                }
                uint from = positionOfIndex_[index];
                if (from == place || from == StoreReader.NoPosition)
                {
                    continue;
                }
                rows_[place] = rows_[from];
                positionOfIndex_[index] = place;
                indexOfPosition_[place] = index;
            }
        }

        private void FillArrivals(in StoreView view)
        {
            if (view.AddedCount == 0)
            {
                return;
            }
            ReadOnlySpan<uint> positions = reader_.Positions(TheSet);
            ReadOnlySpan<uint> generations = reader_.Generations(TheSet);
            ReadOnlySpan<uint> ids = reader_.Ids(TheSet, count_);
            ReadOnlySpan<long> times = reader_.CommitTimes(TheSet, count_);
            StoreReader.ColumnBase[] columns = reader_.Sets[TheSet].Columns;
            IntPtr area = reader_.Sets[TheSet].Area;
            for (int i = 0; i < (int)view.AddedCount; i++)
            {
                StoreSlot slot = reader_.AddedAt(i);
                if (slot.Set != TheSet)
                {
                    continue;
                }
                uint place = positions[(int)slot.Index];
                if (place == StoreReader.NoPosition || place >= (uint)count_)
                {
                    continue;
                }
                // An unselected property has no column, so its field is never written; clearing the row once
                // here is what keeps it from reading as whatever object held this place before.
                rows_[place] = default;
                for (int c = 0; c < columns.Length; c++)
                {
                    ApplyCell(columns, area, c, place);
                }
                SetCommitTime(ref rows_[place], new TimeStamp(times[(int)place]));
                positionOfIndex_[slot.Index] = place;
                indexOfPosition_[place] = slot.Index;
                generationOfIndex_[slot.Index] = generations[(int)slot.Index];
                idOfIndex_[slot.Index] = ids[(int)place];
                // The store carries no name, so it is asked for once, as the object arrives.
                nameOfIndex_[slot.Index] = handle_.Native.NameAt(TheSet, slot.Index, generations[(int)slot.Index]);
            }
        }

        private void ApplyChanges(in StoreView view)
        {
            if (view.ChangedCount == 0)
            {
                return;
            }
            StoreReader.ColumnBase[] columns = reader_.Sets[TheSet].Columns;
            IntPtr area = reader_.Sets[TheSet].Area;
            int words = (columns.Length + 63) / 64;
            ReadOnlySpan<long> times = reader_.CommitTimes(TheSet, count_);
            for (int i = 0; i < (int)view.ChangedCount; i++)
            {
                StoreChange change = reader_.ChangedAt(i);
                if (change.Set != TheSet || change.Position >= (uint)count_)
                {
                    continue;
                }
                for (int w = 0; w < words; w++)
                {
                    ulong mask = reader_.MaskWord(change.MasksAt + (uint)w);
                    while (mask != 0UL)
                    {
                        int bit = TrailingZeroCount(mask);
                        mask &= mask - 1UL;
                        int column = (w * 64) + bit;
                        if (column < columns.Length)
                        {
                            ApplyCell(columns, area, column, change.Position);
                        }
                    }
                }
                SetCommitTime(ref rows_[change.Position], new TimeStamp(times[(int)change.Position]));
            }
        }

        private void ApplyCell(StoreReader.ColumnBase[] columns, IntPtr area, int column, uint place)
        {
            IntPtr address;
            int length;
            StoreReader.CellAt(in columns[column], area, place, out address, out length);
            // Room for the whole cell, which is the most a read can keep (Cell.Keep).
            if (Keeps(columns, column) && !bytes_.Fits(length))
            {
                Rehome(length);
            }
            ReadCell(ref rows_[place], columns[column].PropertyId, new Cell(bytes_, address, length));
        }

        /// <summary>
        /// A fresh byte store with every live value read into it again. The old array is left to whatever still
        /// points at it, so a row copied out keeps reading the values it was copied with.
        /// </summary>
        private void Rehome(int wanted)
        {
            StoreReader.ColumnBase[] columns = reader_.Sets[TheSet].Columns;
            IntPtr area = reader_.Sets[TheSet].Area;
            long live = 0;
            for (int c = 0; c < columns.Length; c++)
            {
                if (!Keeps(columns, c))
                {
                    continue;
                }
                for (int p = 0; p < count_; p++)
                {
                    IntPtr address;
                    int length;
                    StoreReader.CellAt(in columns[c], area, (uint)p, out address, out length);
                    live += length;
                }
            }
            if (live > int.MaxValue)
            {
                throw new InvalidOperationException("the byte store cannot hold this subscription's values");
            }
            bytes_.Rehome((int)live, wanted);
            for (int c = 0; c < columns.Length; c++)
            {
                if (!Keeps(columns, c))
                {
                    continue;
                }
                for (int p = 0; p < count_; p++)
                {
                    IntPtr address;
                    int length;
                    StoreReader.CellAt(in columns[c], area, (uint)p, out address, out length);
                    ReadCell(ref rows_[p], columns[c].PropertyId, new Cell(bytes_, address, length));
                    // written straight through: the fresh array was sized for exactly these values
                }
            }
        }

        // A typed subscription's columns are fixed when it opens, so this is asked once per column.
        private bool Keeps(StoreReader.ColumnBase[] columns, int column)
        {
            if (keeps_.Length != columns.Length)
            {
                keeps_ = new bool[columns.Length];
                for (int c = 0; c < columns.Length; c++)
                {
                    keeps_[c] = columns[c].Layout == (uint)CellLayout.Offset || KeepsBytes(columns[c].PropertyId);
                }
            }
            return keeps_[column];
        }

        private void EnsureCapacity(uint capacity, int count)
        {
            int wanted = (int)capacity;
            if (wanted < count)
            {
                wanted = count;
            }
            if (rows_.Length < wanted)
            {
                Array.Resize(ref rows_, wanted);
            }
            if (positionOfIndex_.Length < wanted)
            {
                int was = positionOfIndex_.Length;
                Array.Resize(ref positionOfIndex_, wanted);
                for (int i = was; i < wanted; i++)
                {
                    positionOfIndex_[i] = StoreReader.NoPosition;
                }
            }
            if (arrivalStamp_.Length < wanted)
            {
                Array.Resize(ref arrivalStamp_, wanted);
            }
            if (indexOfPosition_.Length < wanted)
            {
                Array.Resize(ref indexOfPosition_, wanted);
                Array.Resize(ref generationOfIndex_, wanted);
                Array.Resize(ref idOfIndex_, wanted);
                Array.Resize(ref nameOfIndex_, wanted);
            }
        }

        private static void Grow<T>(ref T[] array, int wanted)
        {
            if (array.Length >= wanted)
            {
                return;
            }
            int size = array.Length == 0 ? 8 : array.Length;
            while (size < wanted)
            {
                size *= 2;
            }
            Array.Resize(ref array, size);
        }

        private static int TrailingZeroCount(ulong value)
        {
            int count = 0;
            while ((value & 1UL) == 0UL)
            {
                value >>= 1;
                count++;
            }
            return count;
        }

        private void Clear()
        {
            rows_ = new TRow[0];
            count_ = 0;
            addedCount_ = 0;
            removedCount_ = 0;
        }

        private void CheckThread()
        {
            // The component's runner. An author opens a subscription only in a hook, so the runner is the thread that
            // built it; where the two part, the runner is the thread that may read.
            int allowed = owner_ != null ? owner_.RunnerThread : thread_;
            if (Environment.CurrentManagedThreadId != allowed)
            {
                throw new WrongThreadException(
                    "a subscription is read on its component's runner; this is thread "
                    + Environment.CurrentManagedThreadId + " and the runner is " + allowed
                    + ". Use Snapshot() to read from another thread");
            }
        }

        private void ThrowIfDisposed()
        {
            if (disposed_)
            {
                throw new ObjectDisposedException(nameof(Subscription<TRow, TObject>));
            }
        }
    }
}
