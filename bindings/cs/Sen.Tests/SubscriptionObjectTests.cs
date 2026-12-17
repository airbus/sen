// === SubscriptionObjectTests.cs ======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System.Collections.Generic;
using NUnit.Framework;
using NUnit.Framework.Constraints;
using Sen;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Tests
{
    // An object of a subscription read as C++ reads one: its name and its properties on the object itself, which
    // finds its own row wherever arrivals and departures have moved it.
    [TestFixture]
    public sealed class SubscriptionObjectTests : SubscriptionFixture
    {
        // An object reads its name and its properties from its own row, and still does once a departure has moved it.
        [Test]
        public void AnObjectReadsItsNameAndItsOwnRowWhereverChurnMovesIt()
        {
            ArriveAll(new[] { 3, 11, 26 });
            TestObject last = Subscription.Objects[2];
            Assert.That(last.Name, Is.EqualTo(Seeded.Name(26)));
            Assert.That(last.Altitude, Is.EqualTo(Seeded.Altitude(26)));
            Assert.That(last.Flag, Is.EqualTo(Seeded.Flag(26)));
            Assert.That(last.LastCommitTime, Is.EqualTo(new TimeStamp(Seeded.CommitTime(26, 1))));

            // The first leaves and the last is moved into its place: the object kept from before still reads itself.
            Depart(3);
            Assert.That(Store.PositionOf(last.Index), Is.EqualTo(0U), "it moved");
            Assert.That(last.Name, Is.EqualTo(Seeded.Name(26)));
            Assert.That(last.Altitude, Is.EqualTo(Seeded.Altitude(26)));
            Assert.That(Subscription.Rows[0].Altitude, Is.EqualTo(Seeded.Altitude(26)), "the row it reads is the one at its place");
        }

        // After arrivals and departures, every object of the list is the object of the row at its place.
        [Test]
        public void EveryObjectOfTheListIsTheObjectOfTheRowAtItsPlace()
        {
            ArriveAll(new[] { 3, 11, 26, 40 });
            Depart(11);
            ArriveAll(new[] { 57 });
            Depart(3);

            Assert.That(Subscription.Objects.Count, Is.EqualTo(3));
            for (int i = 0; i < Subscription.Objects.Count; i++)
            {
                TestObject at = Subscription.Objects[i];
                Assert.That(at.Id.Value, Is.EqualTo(Store.IdAt((uint)i)), "place " + i);
                Assert.That(at.Altitude, Is.EqualTo(Subscription.Rows[i].Altitude), "place " + i);
                Assert.That(at.Name, Is.EqualTo(Subscription.Rows[i].Name.ToString()), "place " + i);
                Assert.That(at.IsAlive, Is.True, "place " + i);
            }
        }

        // An object that has left throws Detached when read, and is not taken for the object that later reuses its
        // slot.
        [Test]
        public void AnObjectThatLeftThrowsDetachedAndTheNextInItsSlotIsNotMistakenForIt()
        {
            ArriveAll(new[] { 3, 11 });
            TestObject gone = Subscription.Objects[1];
            Depart(11);

            Assert.That(gone.IsAlive, Is.False);
            Assert.That(() => { string unused = gone.Name; }, ThrowsDetached());
            Assert.That(() => { double unused = gone.Altitude; }, ThrowsDetached());

            ArriveAll(new[] { 57 });
            TestObject next = Subscription.Objects[1];
            Assert.That(next.Index, Is.EqualTo(gone.Index), "the freed slot is handed back");
            Assert.That(next.Altitude, Is.EqualTo(Seeded.Altitude(57)));
            Assert.That(() => { double unused = gone.Altitude; }, ThrowsDetached(), "the old object reads the new one");
            Assert.That(() => { string unused = gone.Name; }, ThrowsDetached(),
                        "the old object takes the new one's name");
            Assert.That(gone.SameAs(next), Is.False, "the old object and the new one compare equal");
        }

        // TryGet by id finds every present object and no object that has left or never came.
        [Test]
        public void TryGetByIdFindsEveryPresentObjectAndNoOther()
        {
            ArriveAll(new[] { 3, 11, 26 });
            Depart(3);

            foreach (int seed in new[] { 11, 26 })
            {
                TestObject found;
                Assert.That(Subscription.TryGet(new ObjectId(StoreFixture.IdOfSeed(seed)), out found), Is.True, "seed " + seed);
                Assert.That(found.Name, Is.EqualTo(Seeded.Name(seed)));
                Assert.That(found.Altitude, Is.EqualTo(Seeded.Altitude(seed)));
            }
            TestObject missing;
            Assert.That(Subscription.TryGet(new ObjectId(StoreFixture.IdOfSeed(3)), out missing), Is.False, "it left");
            Assert.That(Subscription.TryGet(new ObjectId(StoreFixture.IdOfSeed(99)), out missing), Is.False, "it never came");
        }

        // Two objects are equal, with equal hashes, when they are the same object of the same subscription.
        [Test]
        public void TwoObjectsAreEqualWhenTheyAreTheSameObjectOfTheSameSubscription()
        {
            ArriveAll(new[] { 3, 11 });
            TestObject first = Subscription.Objects[0];
            TestObject again;
            Assert.That(Subscription.TryGet(Seeded.Name(3), out again), Is.True);

            Assert.That(first.SameAs(again), Is.True);
            Assert.That(first.Hash, Is.EqualTo(again.Hash));
            Assert.That(first.SameAs(Subscription.Objects[1]), Is.False);
            Assert.That(first.SameAs(default(TestObject)), Is.False);
            Assert.That(default(TestObject).SameAs(default(TestObject)), Is.True);
        }

        // A default object, of no subscription, is not alive and throws Detached when read.
        [Test]
        public void AnObjectOfNoSubscriptionThrowsDetached()
        {
            TestObject none = default(TestObject);
            Assert.That(none.IsAlive, Is.False);
            Assert.That(() => { string unused = none.Name; }, ThrowsDetached());
            Assert.That(() => { double unused = none.Altitude; }, ThrowsDetached());
        }

        // Once the run has ended, the last cycle's objects are still listed and read, found by name or id, and are no
        // longer alive.
        [Test]
        public void AfterTheRunHasEndedTheLastObjectsStillReadAndAreNoLongerAlive()
        {
            ArriveAll(new[] { 3, 11 });
            TestObject kept = Subscription.Objects[1];
            ((ICycleRead)Subscription).RunEnded();

            Assert.That(Subscription.Objects.Count, Is.EqualTo(2), "the last cycle's objects are still listed");
            Assert.That(Subscription.Objects[0].Name, Is.EqualTo(Seeded.Name(3)));
            Assert.That(kept.Name, Is.EqualTo(Seeded.Name(11)));
            Assert.That(kept.Altitude, Is.EqualTo(Seeded.Altitude(11)));
            Assert.That(kept.IsAlive, Is.False, "nothing can be called once the run has ended");

            TestObject found;
            Assert.That(Subscription.TryGet(Seeded.Name(11), out found), Is.True, "by the name kept at its arrival");
            Assert.That(found.SameAs(kept), Is.True);
            Assert.That(Subscription.TryGet(new ObjectId(StoreFixture.IdOfSeed(3)), out found), Is.True);
            Assert.That(Subscription.TryGet("no-such-object", out found), Is.False);
        }

        private static IResolveConstraint ThrowsDetached()
        {
            return Throws.TypeOf<SenException>().With.Property("Kind").EqualTo(SenErrorKind.Detached);
        }
    }
}
