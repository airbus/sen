// === SubscriptionTests.cs ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using NUnit.Framework;
using Sen;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Tests
{
    // A subscription's rows against the store it reads: what each cycle patches, what it leaves, and how arrivals,
    // departures and a growth of the store move the rows.
    [TestFixture]
    public sealed class SubscriptionTests : SubscriptionFixture
    {
        // Every cell of every object reads back as it was seeded. The seeded values differ per object in every column,
        // so a cell read at the wrong stride, column or place reads another object's value.
        [Test]
        public void EveryCellReadsBackAsItWasSeeded()
        {
            int[] seeds = { 3, 11, 26, 40, 57 };
            ArriveAll(seeds);

            Assert.That(Subscription.Count, Is.EqualTo(seeds.Length));
            for (int i = 0; i < seeds.Length; i++)
            {
                AssertRowIs(Subscription.Rows[i], seeds[i], "object at position " + i);
            }
        }

        // When the store grows, its buffers move and only the generation says so: the rows read before and the object
        // that arrives after all read from the new buffers.
        [Test]
        public void AGrowthMovesTheBuffersAndTheGenerationIsWhatSaysSo()
        {
            ArriveAll(new[] { 3, 11 });
            ulong before = Store.Generation;

            Store.Grow(64U, 16384U);
            Assert.That(Store.Generation, Is.GreaterThan(before));
            uint index;
            uint place = Store.Arrive(StoreFixture.IdOfSeed(26), Seeded.CommitTime(26, 2), out index);
            Seeded.All(Store, place, 26);
            Store.Publish();
            Subscription.Advance();

            Assert.That(Subscription.Count, Is.EqualTo(3));
            AssertRowIs(Subscription.Rows[0], 3, "after growth");
            AssertRowIs(Subscription.Rows[1], 11, "after growth");
            AssertRowIs(Subscription.Rows[2], 26, "the object that arrived into the grown set");
        }

        // A row holds the values of the cycle it was read in until the next cycle is read, whatever the store holds.
        [Test]
        public void ARowHoldsTheValuesOfTheCycleItWasReadIn()
        {
            ArriveAll(new[] { 3 });
            Assert.That(Subscription.Rows[0].Altitude, Is.EqualTo(Seeded.Altitude(3)).Within(0.0));

            // The store moves the value, and until the cycle's read runs the row still holds the old one.
            Store.Seed(0U, 0, BitConverter.GetBytes(Seeded.Altitude(44)));
            Store.Changed(0U, 0);
            Assert.That(Subscription.Rows[0].Altitude, Is.EqualTo(Seeded.Altitude(3)).Within(0.0),
                        "the row is the cycle's, not the store's");

            Store.Publish();
            Subscription.Advance();
            Assert.That(Subscription.Rows[0].Altitude, Is.EqualTo(Seeded.Altitude(44)).Within(0.0));
        }

        // An object's handle does not answer for a later object that reuses its stable index, whose generation the
        // store raised.
        [Test]
        public void AHandleDoesNotAnswerForTheObjectThatReusedItsPlace()
        {
            ArriveAll(new[] { 3, 11 });
            TestObject held = Subscription.Objects[0];
            Assert.That(held.IsAlive, Is.True);
            Assert.That(held.Id, Is.EqualTo(new ObjectId(StoreFixture.IdOfSeed(3))));
            uint index = held.Index;
            uint generation = held.Generation;

            Store.Depart(index);
            Store.Publish();
            Subscription.Advance();
            Assert.That(held.IsAlive, Is.False, "its object is gone");

            // The same stable index comes back for a different object, with its generation raised.
            uint reused;
            uint place = Store.Arrive(StoreFixture.IdOfSeed(57), Seeded.CommitTime(57, 3), out reused);
            Assert.That(reused, Is.EqualTo(index), "the store hands the freed slot back, the case this test is for");
            Seeded.All(Store, place, 57);
            Store.Publish();
            Subscription.Advance();

            Assert.That(Store.GenerationOf(index), Is.Not.EqualTo(generation), "the slot was reused");
            Assert.That(held.IsAlive, Is.False, "a handle from the earlier incarnation must not answer");
            Assert.That(Subscription.Objects[(int)Store.PositionOf(index)].Id,
                        Is.EqualTo(new ObjectId(StoreFixture.IdOfSeed(57))));
        }

        // The row of an object the cycle does not name is left as it was, every field of it.
        [Test]
        public void ASilentObjectsRowIsUntouchedBetweenCycles()
        {
            ArriveAll(new[] { 3, 11 });
            TestRow before = Subscription.Rows[1];

            // One object moves; the other is not in the cycle's list at all.
            Store.Seed(0U, 0, BitConverter.GetBytes(Seeded.Altitude(44)));
            Store.Changed(0U, 0);
            Store.Publish();
            Subscription.Advance();

            TestRow after = Subscription.Rows[1];
            Assert.That(after.Altitude, Is.EqualTo(before.Altitude).Within(0.0));
            Assert.That(after.Speed, Is.EqualTo(before.Speed).Within(0.0f));
            Assert.That(after.Code, Is.EqualTo(before.Code));
            Assert.That(after.Flag, Is.EqualTo(before.Flag));
            Assert.That(after.Name.ToString(), Is.EqualTo(before.Name.ToString()));
            Assert.That(after.CommitTime, Is.EqualTo(before.CommitTime), "a silent object's row is not touched");
        }

        // A changed object's row is patched in the columns its mask names, and its commit time; a column that moved in
        // the store without being named keeps its old value.
        [Test]
        public void AChangedObjectsRowMovesAndOnlyInTheColumnsTheMaskNames()
        {
            ArriveAll(new[] { 3 });
            TestRow before = Subscription.Rows[0];

            Store.Seed(0U, 0, BitConverter.GetBytes(Seeded.Altitude(44)));
            Store.Seed(0U, 2, BitConverter.GetBytes(Seeded.Code(44)));
            // A third cell moves in the store and the cycle does not name it, which is what makes ignoring the
            // mask visible: without it, reading every column of a changed object reads back the same bytes.
            Store.Seed(0U, 1, BitConverter.GetBytes(Seeded.Speed(44)));
            Store.SetCommitTime(0U, Seeded.CommitTime(3, 9));
            Store.Changed(0U, 0, 2);
            Store.Publish();
            Subscription.Advance();

            TestRow after = Subscription.Rows[0];
            Assert.That(after.Altitude, Is.EqualTo(Seeded.Altitude(44)).Within(0.0), "the column the mask named");
            Assert.That(after.Code, Is.EqualTo(Seeded.Code(44)), "the column the mask named");
            Assert.That(after.Speed, Is.EqualTo(before.Speed).Within(0.0f), "a column the mask did not name");
            Assert.That(after.Name.ToString(), Is.EqualTo(before.Name.ToString()), "a column the mask did not name");
            Assert.That(after.CommitTime.NanosecondsSinceEpoch, Is.EqualTo(Seeded.CommitTime(3, 9)));
        }

        // An object the cycle's list does not name is not read at all, though its bytes moved in the store.
        [Test]
        public void AnObjectAbsentFromTheListIsNotReadAtAll()
        {
            ArriveAll(new[] { 3 });
            Store.Seed(0U, 0, BitConverter.GetBytes(Seeded.Altitude(44)));
            Store.Publish();
            Subscription.Advance();

            Assert.That(Subscription.Rows[0].Altitude, Is.EqualTo(Seeded.Altitude(3)).Within(0.0),
                        "nothing in the cycle named this object, so its row stands");
        }

        // A departure moves the last object into the place it left, and that object's row moves with it.
        [Test]
        public void ADepartureMovesTheLastObjectAndItsRowGoesWithIt()
        {
            int[] seeds = { 3, 11, 26 };
            ArriveAll(seeds);

            Depart(11);

            Assert.That(Subscription.Count, Is.EqualTo(2));
            AssertRowIs(Subscription.Rows[0], 3, "untouched by the departure");
            AssertRowIs(Subscription.Rows[1], 26, "the last object moved into the hole and its row followed");
            Assert.That(Subscription.Removed.Length, Is.EqualTo(1));
            Assert.That(Subscription.Removed[0], Is.EqualTo(new ObjectId(StoreFixture.IdOfSeed(11))));
        }

        // Two departures in one cycle each move whichever object was last at the time, and each row follows its object.
        [Test]
        public void TwoDeparturesInOneCycleEachMoveWhateverWasLastAtTheTime()
        {
            int[] seeds = { 3, 11, 26, 40, 57, 60 };
            ArriveAll(seeds);

            Store.Depart(IndexOfSeed(11));
            Store.Depart(IndexOfSeed(40));
            Store.Publish();
            Subscription.Advance();

            Assert.That(Subscription.Count, Is.EqualTo(4));
            for (uint i = 0; i < 4U; i++)
            {
                int seed = SeedOfIndex(Store.IndexAt(i));
                AssertRowIs(Subscription.Rows[(int)i], seed, "position " + i + " after a cascade of departures");
            }
        }

        // The departure of the last object moves no other object.
        [Test]
        public void ADepartureOfTheLastObjectMovesNothing()
        {
            ArriveAll(new[] { 3, 11 });

            Depart(11);

            Assert.That(Subscription.Count, Is.EqualTo(1));
            AssertRowIs(Subscription.Rows[0], 3, "the only object left");
        }

        // An object that arrives in the place another left in the same cycle has its own row there, written whole.
        [Test]
        public void AnArrivalInAPlaceLeftInTheSameCycleHasItsOwnRow()
        {
            ArriveAll(new[] { 3, 11 });

            // The last object departs, so its place is free; an arrival in the same cycle takes exactly it.
            Store.Depart(IndexOfSeed(11));
            uint index;
            uint place = Store.Arrive(StoreFixture.IdOfSeed(57), Seeded.CommitTime(57, 2), out index);
            Assert.That(place, Is.EqualTo(1U), "the arrival took the place the departure freed");
            Seeded.All(Store, place, 57);
            Store.Publish();
            Subscription.Advance();

            Assert.That(Subscription.Count, Is.EqualTo(2));
            AssertRowIs(Subscription.Rows[0], 3, "untouched");
            AssertRowIs(Subscription.Rows[1], 57, "the arrival's own row, not the departed object's");
        }

        // For a class of more than 64 properties, a changed column is patched from the mask word it is in, and a column
        // of the first word that moved without being named is not.
        [Test]
        public void AClassPastOneMaskWordIsPatchedFromTheWordItsColumnIsIn()
        {
            using (StoreFixture wide = new StoreFixture(4321U, 4U, 1024U, WideClass.Columns()))
            {
                WideSubscription sub = new WideSubscription(new SubscriptionHandle(wide));
                uint index;
                uint place = wide.Arrive(77U, 5L, out index);
                for (int c = 0; c < WideClass.ColumnCount; c++)
                {
                    wide.Seed(place, c, BitConverter.GetBytes(WideClass.Value(1, c)));
                }
                wide.Publish();
                sub.Advance();
                for (int c = 0; c < WideClass.ColumnCount; c++)
                {
                    Assert.That(sub.Rows[0].Values[c], Is.EqualTo(WideClass.Value(1, c)),
                                "column " + c + " at the arrival");
                }

                // One column in the second word moves and is named; one in the first moves and is not.
                const int Named = 65;
                const int Unnamed = 3;
                wide.Seed(place, Named, BitConverter.GetBytes(WideClass.Value(9, Named)));
                wide.Seed(place, Unnamed, BitConverter.GetBytes(WideClass.Value(9, Unnamed)));
                wide.Changed(place, Named);
                wide.Publish();
                sub.Advance();

                Assert.That(sub.Rows[0].Values[Named], Is.EqualTo(WideClass.Value(9, Named)),
                            "the column the second mask word named");
                Assert.That(sub.Rows[0].Values[Unnamed], Is.EqualTo(WideClass.Value(1, Unnamed)),
                            "a column no mask word named");
            }
        }

        private static void AssertRowIs(TestRow row, int seed, string because)
        {
            Assert.That(row.Altitude, Is.EqualTo(Seeded.Altitude(seed)).Within(0.0), "Altitude: " + because);
            Assert.That(row.Speed, Is.EqualTo(Seeded.Speed(seed)).Within(0.0f), "Speed: " + because);
            Assert.That(row.Code, Is.EqualTo(Seeded.Code(seed)), "Code: " + because);
            Assert.That(row.Flag, Is.EqualTo(Seeded.Flag(seed)), "Flag: " + because);
            Assert.That(row.Name.ToString(), Is.EqualTo(Seeded.Name(seed)), "Name: " + because);
            Assert.That(row.Marks.ToArray(), Is.EqualTo(Seeded.Marks(seed)), "Marks: " + because);
        }
    }
}
