// === Slice.cs ========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace Sen.Impl
{
    /// <summary>
    /// For tests only, whose hand-written rows hold one: a sequence over a byte store the runtime owns, read where the
    /// elements lie, so Count, the indexer and foreach allocate nothing. ToArray is the copy.
    /// </summary>
    internal readonly struct Slice<T>
        where T : unmanaged
    {
        private readonly byte[] store_;
        private readonly int at_;
        private readonly int count_;

        internal Slice(byte[] store, int at, int count)
        {
            store_ = store;
            at_ = at;
            count_ = count;
        }

        /// <summary>The number of elements.</summary>
        public int Count
        {
            get { return count_; }
        }

        /// <summary>
        /// The element at that index, read where it lies. An index outside the slice throws
        /// ArgumentOutOfRangeException.
        /// </summary>
        public T this[int index]
        {
            get
            {
                if (index < 0 || index >= count_)
                {
                    throw new ArgumentOutOfRangeException(nameof(index));
                }
                int size = Unsafe.SizeOf<T>();
                ReadOnlySpan<byte> element = new ReadOnlySpan<byte>(store_, at_ + (index * size), size);
                return Unsafe.ReadUnaligned<T>(ref MemoryMarshal.GetReference(element));
            }
        }

        /// <summary>An enumerator over the elements, for foreach.</summary>
        public Enumerator GetEnumerator()
        {
            return new Enumerator(this);
        }

        /// <summary>The elements, copied into a new array.</summary>
        public T[] ToArray()
        {
            T[] copy = new T[count_];
            for (int i = 0; i < count_; i++)
            {
                copy[i] = this[i];
            }
            return copy;
        }

        /// <summary>A struct, so foreach over a slice allocates nothing.</summary>
        public struct Enumerator
        {
            private readonly Slice<T> slice_;
            private int index_;

            internal Enumerator(Slice<T> slice)
            {
                slice_ = slice;
                index_ = -1;
            }

            /// <summary>The element at the enumerator's position.</summary>
            public T Current
            {
                get { return slice_[index_]; }
            }

            /// <summary>Steps to the next element; false once past the last.</summary>
            public bool MoveNext()
            {
                index_++;
                return index_ < slice_.Count;
            }
        }
    }
}
