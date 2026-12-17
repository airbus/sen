// === SubscriptionFixture.cs ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System.Collections.Generic;
using NUnit.Framework;
using Sen.Impl;

namespace Sen.Tests
{
    // What the tests of a subscription over a store share: each test starts from an empty store of the test class and a
    // subscription over it, and names its objects by the seed their values are made from.
    public abstract class SubscriptionFixture
    {
        private readonly Dictionary<int, uint> indexOfSeed_ = new Dictionary<int, uint>();
        private readonly Dictionary<uint, int> seedOfIndex_ = new Dictionary<uint, int>();

        internal StoreFixture Store { get; private set; }

        internal TestSubscription Subscription { get; private set; }

        [SetUp]
        public void Open()
        {
            Reopen(8192U);
        }

        [TearDown]
        public void Close()
        {
            Store.Dispose();
        }

        /// <summary>A fresh store with this many bytes for strings and sequences, and a subscription over it.</summary>
        internal void Reopen(uint areaBytes)
        {
            Store?.Dispose();
            Store = new StoreFixture(1234U, 8U, areaBytes, TestClass.Columns());
            Subscription = new TestSubscription(new SubscriptionHandle(Store));
            indexOfSeed_.Clear();
            seedOfIndex_.Clear();
        }

        /// <summary>The objects of these seeds arrive in one cycle, named and with every column seeded.</summary>
        internal void ArriveAll(int[] seeds)
        {
            foreach (int seed in seeds)
            {
                uint index;
                uint place = Store.Arrive(StoreFixture.IdOfSeed(seed), Seeded.CommitTime(seed, 1), out index);
                Seeded.All(Store, place, seed);
                Store.Name(Seeded.Name(seed), StoreFixture.IdOfSeed(seed));
                indexOfSeed_[seed] = index;
                seedOfIndex_[index] = seed;
            }
            Store.Publish();
            Subscription.Advance();
        }

        /// <summary>The object of this seed departs, alone in its cycle.</summary>
        internal void Depart(int seed)
        {
            Store.Depart(IndexOfSeed(seed));
            Store.Publish();
            Subscription.Advance();
        }

        internal uint IndexOfSeed(int seed)
        {
            return indexOfSeed_[seed];
        }

        internal int SeedOfIndex(uint index)
        {
            return seedOfIndex_[index];
        }
    }
}
