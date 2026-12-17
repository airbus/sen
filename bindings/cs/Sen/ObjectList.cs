// === ObjectList.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;

namespace Sen
{
    /// <summary>
    /// The objects a subscription holds, as C++'s getObjects() gives them: each is built where it is asked for, so
    /// reading one allocates nothing. It is a struct an author may carry off the component's thread, so every member
    /// checks the thread, not just the property that hands it out.
    /// </summary>
    /// <typeparam name="TObject">The generated object of the subscription's class.</typeparam>
    public readonly struct ObjectList<TObject>
        where TObject : struct, IObject
    {
        private readonly IObjectMaker<TObject>? maker_;
        private readonly int count_;

        internal ObjectList(IObjectMaker<TObject> maker, int count)
        {
            maker_ = maker;
            count_ = count;
        }

        /// <summary>How many objects the subscription held when this list was taken; 0 for a default list.</summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        public int Count
        {
            get
            {
                maker_?.CheckThread();
                return count_;
            }
        }

        /// <summary>The object whose values are in the subscription's Rows[index].</summary>
        /// <param name="index">From 0 to <see cref="Count"/> - 1.</param>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="index"/> is outside the list.</exception>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        public TObject this[int index]
        {
            get
            {
                maker_?.CheckThread();
                if (maker_ == null || index < 0 || index >= count_)
                {
                    throw new ArgumentOutOfRangeException(nameof(index));
                }
                return maker_.ObjectAtPosition(index);
            }
        }

        /// <summary>An enumerator over the objects, for foreach.</summary>
        /// <returns>An enumerator before the first object.</returns>
        public Enumerator GetEnumerator()
        {
            return new Enumerator(this);
        }

        /// <summary>A struct, so foreach over the list allocates nothing.</summary>
        public struct Enumerator
        {
            private readonly ObjectList<TObject> list_;
            private int index_;

            internal Enumerator(ObjectList<TObject> list)
            {
                list_ = list;
                index_ = -1;
            }

            /// <summary>The object at the enumerator's position.</summary>
            /// <exception cref="ArgumentOutOfRangeException">Read before the first object or past the last.</exception>
            /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
            public TObject Current
            {
                get { return list_[index_]; }
            }

            /// <summary>Steps to the next object.</summary>
            /// <returns>True when it is on an object; false once past the last.</returns>
            /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
            public bool MoveNext()
            {
                index_++;
                return index_ < list_.Count;
            }
        }
    }

    // What the list asks of the subscription behind it.
    internal interface IObjectMaker<TObject>
        where TObject : struct, IObject
    {
        void CheckThread();

        TObject ObjectAtPosition(int position);
    }
}
