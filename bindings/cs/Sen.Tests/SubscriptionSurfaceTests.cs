// === SubscriptionSurfaceTests.cs =====================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Sen;
using Sen.Impl;
using Sen.Interop;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // What an author reaches through a subscription: its lists, its objects and their calls, its snapshot, the
    // threads it may be read on, its disposal, and what its cycle costs.
    [TestFixture]
    public sealed class SubscriptionSurfaceTests : SubscriptionFixture
    {
        // Added and Removed carry the objects that arrived and departed in the last cycle only.
        [Test]
        public void TheTwoListsCarryThisCyclesArrivalsAndDepartures()
        {
            ArriveAll(new[] { 3, 11 });
            Assert.That(Subscription.Added.Length, Is.EqualTo(2));
            Assert.That(Subscription.Added[0], Is.EqualTo(new ObjectId(StoreFixture.IdOfSeed(3))));
            Assert.That(Subscription.Removed.Length, Is.EqualTo(0));

            Depart(3);
            Assert.That(Subscription.Added.Length, Is.EqualTo(0), "the lists are the cycle's, not a running total");
            Assert.That(Subscription.Removed.Length, Is.EqualTo(1));
        }

        // An object's handle names the object, not its place: it still names it once a departure has moved it.
        [Test]
        public void HandlesNameTheObjectAtEachPlaceAndSurviveChurn()
        {
            ArriveAll(new[] { 3, 11, 26 });
            TestObject held = Subscription.Objects[2];
            Assert.That(held.Id, Is.EqualTo(new ObjectId(StoreFixture.IdOfSeed(26))));

            // The object moves from the end into the hole; the handle is not a place, so it still names it.
            Depart(3);

            Assert.That(held.IsAlive, Is.True);
            Assert.That(held.Id, Is.EqualTo(new ObjectId(StoreFixture.IdOfSeed(26))));
            Assert.That(Store.PositionOf(held.Index), Is.EqualTo(0U), "it moved");
            Assert.That(Subscription.Objects[0].Id, Is.EqualTo(held.Id));
        }

        // A request through the handle of an object that has left answers ObjectGone and never reaches the C library.
        [Test]
        public void ARequestThroughAHandleWhoseObjectLeftAnswersObjectGone()
        {
            ArriveAll(new[] { 3, 11 });
            TestObject held = Subscription.Objects[0];
            Assert.That(held.Request(TestClass.AltitudeId, new byte[8]).IsCompletedSuccessfully, Is.True,
                        "a present object's request reaches the C library");

            Depart(3);

            Task<RequestOutcome> asked = held.Request(TestClass.AltitudeId, new byte[8]);
            Assert.That(asked.IsFaulted, Is.True);
            CallFailedException failed = asked.Exception.InnerException as CallFailedException;
            Assert.That(failed, Is.Not.Null, asked.Exception.ToString());
            Assert.That(failed.Reason, Is.EqualTo(CallFailureReason.ObjectGone));
            Assert.That(Store.Requests, Is.EqualTo(1), "the departed handle's request never reached the C library");
        }

        // A request through a handle of a disposed subscription answers ObjectGone and never reaches the C library.
        [Test]
        public void ARequestAfterTheSubscriptionIsDisposedAnswersObjectGone()
        {
            ArriveAll(new[] { 3 });
            TestObject held = Subscription.Objects[0];
            Subscription.Dispose();

            Task<RequestOutcome> asked = held.Request(TestClass.AltitudeId, new byte[8]);
            Assert.That(asked.IsFaulted, Is.True);
            CallFailedException failed = asked.Exception.InnerException as CallFailedException;
            Assert.That(failed, Is.Not.Null, asked.Exception.ToString());
            Assert.That(failed.Reason, Is.EqualTo(CallFailureReason.ObjectGone));
            Assert.That(Store.Requests, Is.EqualTo(0));
        }

        // A call through the handle of an object that has left answers ObjectGone and never reaches the C library.
        [Test]
        public void ACallThroughAHandleWhoseObjectLeftAnswersObjectGone()
        {
            ArriveAll(new[] { 3, 11 });
            TestObject held = Subscription.Objects[0];
            Assert.That(held.Call(7U, new byte[1]).IsCompletedSuccessfully, Is.True,
                        "a present object's call reaches the C library");

            Depart(3);

            Task<int> called = held.Call(7U, new byte[1]);
            Assert.That(called.IsFaulted, Is.True);
            CallFailedException failed = called.Exception.InnerException as CallFailedException;
            Assert.That(failed, Is.Not.Null, called.Exception.ToString());
            Assert.That(failed.Reason, Is.EqualTo(CallFailureReason.ObjectGone));
            Assert.That(Store.Calls, Is.EqualTo(1), "the departed handle's call never reached the C library");
        }

        // A call through a handle of a disposed subscription answers ObjectGone and never reaches the C library.
        [Test]
        public void ACallAfterTheSubscriptionIsDisposedAnswersObjectGone()
        {
            ArriveAll(new[] { 3 });
            TestObject held = Subscription.Objects[0];
            Subscription.Dispose();

            Task<int> called = held.Call(7U, new byte[1]);
            Assert.That(called.IsFaulted, Is.True);
            CallFailedException failed = called.Exception.InnerException as CallFailedException;
            Assert.That(failed, Is.Not.Null, called.Exception.ToString());
            Assert.That(failed.Reason, Is.EqualTo(CallFailureReason.ObjectGone));
            Assert.That(Store.Calls, Is.EqualTo(0));
        }

        // Between the store's cycle and the subscription's own reading of it, as from a refusal callback, the buffers
        // have moved: a handle answers where its object is now, not where the subscription's last reading left it.
        [Test]
        public void AHandleReadsTheStoreWhereItIsNowBetweenItsOwnCycles()
        {
            ArriveAll(new[] { 3, 11 });
            TestObject held = Subscription.Objects[0];
            Assert.That(held.Id, Is.EqualTo(new ObjectId(StoreFixture.IdOfSeed(3))));

            Store.Grow(64U, 16384U);
            Store.Depart(IndexOfSeed(3));
            Store.Publish();

            Assert.That(held.IsAlive, Is.False, "the object left in the buffers the store moved to");
            Assert.That(held.Call(7U, new byte[1]).IsFaulted, Is.True, "a call through it answers gone");
            Assert.That(Store.Calls, Is.EqualTo(0), "and never reaches the C library");
        }

        // A call through a default handle, of no subscription, answers ObjectGone.
        [Test]
        public void ACallThroughADefaultHandleAnswersObjectGone()
        {
            Task<int> called = default(ObjectCore).Call(7U, new byte[1], Sen.Deadline.Default, answer => answer.Length);
            Assert.That(called.IsFaulted, Is.True);
            CallFailedException failed = called.Exception.InnerException as CallFailedException;
            Assert.That(failed, Is.Not.Null, called.Exception.ToString());
            Assert.That(failed.Reason, Is.EqualTo(CallFailureReason.ObjectGone));
        }

        // Index, generation and set all differ, so a path that dropped or swapped any of them would show.
        [Test]
        public void ARequestCarriesItsHandlesOwnSlotToTheCLibrary()
        {
            ArriveAll(new[] { 3, 11, 26 });
            Depart(26);
            ArriveAll(new[] { 57 });

            TestObject reused;
            Assert.That(Subscription.TryGet(Seeded.Name(57), out reused), Is.True);
            Assert.That(reused.Index, Is.EqualTo(IndexOfSeed(26)), "the freed slot is handed back");
            Assert.That(reused.Generation, Is.Not.EqualTo(0U).And.Not.EqualTo(reused.Index));
            Assert.That(reused.Index, Is.Not.EqualTo(0U));

            byte[] value = { 1, 2, 3 };
            reused.Request(TestClass.SpeedId, value);
            Assert.That(Store.LastRequest,
                        Is.EqualTo((0U, reused.Index, reused.Generation, TestClass.SpeedId, value)));
        }

        // TryGet by name finds a present object and answers false for a name no object has, or none.
        [Test]
        public void TryGetFindsAPresentObjectAndRefusesOneThatIsNotThere()
        {
            ArriveAll(new[] { 3, 11 });

            TestObject found;
            Assert.That(Subscription.TryGet(Seeded.Name(11), out found), Is.True);
            Assert.That(found.Id, Is.EqualTo(new ObjectId(StoreFixture.IdOfSeed(11))));

            TestObject missing;
            Assert.That(Subscription.TryGet("no-such-object", out missing), Is.False);
            Assert.That(Subscription.TryGet(null, out missing), Is.False);
        }

        // The spread is the smallest and the largest commit time of the objects in the set, and the time between.
        [Test]
        public void TheSpreadIsTheSmallestAndLargestCommitTimeInTheSet()
        {
            ArriveAll(new[] { 3, 11, 26 });

            Spread spread = Subscription.Spread;
            Assert.That(spread.Smallest.NanosecondsSinceEpoch, Is.EqualTo(Seeded.CommitTime(3, 1)));
            Assert.That(spread.Largest.NanosecondsSinceEpoch, Is.EqualTo(Seeded.CommitTime(26, 1)));
            Assert.That(spread.Width.Nanoseconds, Is.EqualTo(Seeded.CommitTime(26, 1) - Seeded.CommitTime(3, 1)));
        }

        // Every member of a subscription refuses a read from a thread that is not its own.
        [Test]
        public void EveryMemberRefusesAReadFromAnotherThread()
        {
            ArriveAll(new[] { 3 });

            int refused = 0;
            int served = 0;
            OnItsOwnThread("the reads from another thread", delegate
            {
                Refused(() => { int unused = Subscription.Count; }, ref refused, ref served);
                Refused(() => { double unused = Subscription.Rows[0].Altitude; }, ref refused, ref served);
                Refused(() => { int unused = Subscription.Added.Length; }, ref refused, ref served);
                Refused(() => { int unused = Subscription.Removed.Length; }, ref refused, ref served);
                Refused(() => { int unused = Subscription.Objects.Count; }, ref refused, ref served);
                Refused(() => { Spread unused = Subscription.Spread; }, ref refused, ref served);
                Refused(() => { TestObject h; Subscription.TryGet("x", out h); }, ref refused, ref served);
                Refused(() => { using (Subscription.Snapshot()) { } }, ref refused, ref served);
            });

            Assert.That(served, Is.EqualTo(0), "a read from another thread was served");
            Assert.That(refused, Is.EqualTo(8));
        }

        // The object list and an object's handle, taken on the subscription's thread and carried to another, refuse
        // every read there: both are structs an author may carry off, so each checks the thread itself.
        [Test]
        public void AListOrAHandleTakenOnTheRunnerIsStillRefusedOnAnotherThread()
        {
            ArriveAll(new[] { 3, 11 });
            ObjectList<TestObject> list = Subscription.Objects;
            TestObject handle = list[0];
            Assert.That(list.Count, Is.EqualTo(2), "both are read on the runner first");
            Assert.That(handle.Id, Is.EqualTo(new ObjectId(StoreFixture.IdOfSeed(3))));

            int refused = 0;
            int served = 0;
            OnItsOwnThread("the reads from another thread", delegate
            {
                Refused(() => { int unused = list.Count; }, ref refused, ref served);
                Refused(() => { TestObject unused = list[0]; }, ref refused, ref served);
                Refused(() => { foreach (TestObject h in list) { break; } }, ref refused, ref served);
                Refused(() => { ObjectId unused = handle.Id; }, ref refused, ref served);
                Refused(() => { bool unused = handle.IsAlive; }, ref refused, ref served);
                Refused(() => handle.Request(TestClass.AltitudeId, new byte[8]), ref refused, ref served);
            });

            Assert.That(served, Is.EqualTo(0), "a list or a handle carried to another thread was served");
            Assert.That(refused, Is.EqualTo(6));
            Assert.That(Store.Requests, Is.EqualTo(0));
        }

        // A snapshot taken on the subscription's thread is read on another thread.
        [Test]
        public void ASnapshotIsThePathForAnotherThread()
        {
            ArriveAll(new[] { 3, 11 });

            using (Snapshot<TestRow> snapshot = Subscription.Snapshot())
            {
                double altitude = 0.0;
                string name = null;
                OnItsOwnThread("the reads from another thread", delegate
                {
                    altitude = snapshot.Rows[0].Altitude;
                    name = snapshot.Rows[1].Name.ToString();
                });

                Assert.That(altitude, Is.EqualTo(Seeded.Altitude(3)).Within(0.0));
                Assert.That(name, Is.EqualTo(Seeded.Name(11)));
                Assert.That(snapshot.Rows.Length, Is.EqualTo(2));
            }
        }

        // A snapshot reads the cycle it was taken in after the subscription's rows have moved on.
        [Test]
        public void ASnapshotReadsWhatItCopiedAfterTheRowsHaveMovedOn()
        {
            ArriveAll(new[] { 3 });
            using (Snapshot<TestRow> snapshot = Subscription.Snapshot())
            {
                Store.Seed(0U, 0, BitConverter.GetBytes(Seeded.Altitude(44)));
                Store.Seed(0U, 4, Seeded.Text("a name that came later"));
                Store.Changed(0U, 0, 4);
                Store.Publish();
                Subscription.Advance();

                Assert.That(Subscription.Rows[0].Altitude, Is.EqualTo(Seeded.Altitude(44)).Within(0.0));
                Assert.That(snapshot.Rows[0].Altitude, Is.EqualTo(Seeded.Altitude(3)).Within(0.0),
                            "the copy is the cycle it was taken in");
                Assert.That(snapshot.Rows[0].Name.ToString(), Is.EqualTo(Seeded.Name(3)));
            }
        }

        // A row copied out keeps reading the string it held after the subscription's byte store has been replaced.
        [Test]
        public void ARowCopiedOutReadsItsOwnBytesAfterTheByteStoreHasMoved()
        {
            Reopen(1048576U);
            ArriveAll(new[] { 3 });
            TestRow copied = Subscription.Rows[0];
            string was = Seeded.Name(3);
            Assert.That(copied.Name.ToString(), Is.EqualTo(was));

            // Rewriting the string many times fills the byte store and forces a fresh one; the copy points at
            // the array it was made over, which nothing rewrites.
            for (int cycle = 0; cycle < 400; cycle++)
            {
                Store.Seed(0U, 4, Seeded.Text("name-" + cycle + new string('x', 64)));
                Store.Changed(0U, 4);
                Store.Publish();
                Subscription.Advance();
            }

            Assert.That(Subscription.Rows[0].Name.ToString(), Does.StartWith("name-399"));
            Assert.That(copied.Name.ToString(), Is.EqualTo(was), "stale, and never freed or rewritten");
        }

        // Dispose releases the native subscription and refuses every read after it; a second Dispose does nothing.
        [Test]
        public void DisposeReleasesTheNativeSubscriptionAndRefusesEveryReadAfterIt()
        {
            ArriveAll(new[] { 3 });
            Assert.That(Store.Released, Is.False);

            Subscription.Dispose();
            Assert.That(Store.Released, Is.True);
            Assert.Throws<ObjectDisposedException>(() => { int unused = Subscription.Count; });
            Assert.DoesNotThrow(Subscription.Dispose, "disposing twice is not an error");
        }

        // A cycle that patches a fixed-width value allocates nothing once the subscription is warm.
        [Test]
        public void ASteadyCycleAllocatesNothing()
        {
            ArriveAll(new[] { 3, 11, 26, 40 });
            // One object's fixed-width value moves each cycle: the steady state this promise is about.
            for (int warm = 0; warm < 200; warm++)
            {
                Store.Seed(0U, 0, BitConverter.GetBytes(Seeded.Altitude(warm)));
                Store.Changed(0U, 0);
                Store.Publish();
                Subscription.Advance();
            }

            long allocated = 0L;
            double read = 0.0;
            for (int cycle = 0; cycle < 500; cycle++)
            {
                Store.Seed(0U, 0, BitConverter.GetBytes(Seeded.Altitude(cycle)));
                Store.Changed(0U, 0);
                Store.Publish();

                // The bracket is the runtime's cycle alone: the fixture's own publishing allocates and is not
                // what this promise is about.
                long before = GC.GetAllocatedBytesForCurrentThread();
                Subscription.Advance();
                read += Subscription.Rows[0].Altitude;
                allocated += GC.GetAllocatedBytesForCurrentThread() - before;
            }

            Assert.That(read, Is.Not.EqualTo(0.0), "the loop must have read something");
            TestContext.Out.WriteLine("allocated by 500 cycles of the read: " + allocated + " bytes");
            Assert.That(allocated, Is.EqualTo(0L), "the read loop allocates nothing at steady state");
        }

        // A string that moves every cycle is appended to the byte store, which is replaced only when it fills, so few
        // cycles allocate.
        [Test]
        public void AStringThatMovesEveryCycleAllocatesOnlyWhenTheByteStoreIsRehomed()
        {
            // Appended and not rewritten, because a row copied out must keep reading its own bytes.
            Reopen(1048576U);
            ArriveAll(new[] { 3 });

            int allocatingCycles = 0;
            long allocated = 0L;
            const int Cycles = 500;
            for (int cycle = 0; cycle < Cycles; cycle++)
            {
                Store.Seed(0U, 4, Seeded.Text("a name of its own for cycle " + cycle));
                Store.Changed(0U, 4);
                Store.Publish();

                long before = GC.GetAllocatedBytesForCurrentThread();
                Subscription.Advance();
                long cost = GC.GetAllocatedBytesForCurrentThread() - before;
                allocated += cost;
                if (cost > 0L)
                {
                    allocatingCycles++;
                }
            }

            TestContext.Out.WriteLine("a string moving every cycle: " + allocated + " bytes over " + Cycles
                                      + " cycles, in " + allocatingCycles + " of them");
            Assert.That(Subscription.Rows[0].Name.ToString(), Is.EqualTo("a name of its own for cycle " + (Cycles - 1)));
            Assert.That(allocatingCycles, Is.LessThan(Cycles / 10),
                        "the byte store is rehomed on a doubling, so most cycles allocate nothing");
        }

        // A string read from a cell kept whole reads back after each replacement of the byte store, and a row copied
        // before still reads its own bytes.
        [Test]
        public void AStringKeptWholeReadsBackThroughEveryRehome()
        {
            // A store of its own: the subscription read here keeps cells whole, which the fixture's does not.
            using (StoreFixture store = new StoreFixture(1234U, 8U, 1048576U, TestClass.Columns()))
            {
                KeepingSubscription sub = new KeepingSubscription(new SubscriptionHandle(store));
                uint index;
                uint place = store.Arrive(StoreFixture.IdOfSeed(3), Seeded.CommitTime(3, 1), out index);
                Seeded.All(store, place, 3);
                store.Publish();
                sub.Advance();
                TestRow first = sub.Rows[0];
                string firstName = first.Name.ToString();

                int allocatingCycles = 0;
                const int Cycles = 500;
                for (int cycle = 0; cycle < Cycles; cycle++)
                {
                    store.Seed(0U, 4, Seeded.Text("a kept name of its own for cycle " + cycle));
                    store.Changed(0U, 4);
                    store.Publish();

                    long before = GC.GetAllocatedBytesForCurrentThread();
                    sub.Advance();
                    if (GC.GetAllocatedBytesForCurrentThread() - before > 0L)
                    {
                        allocatingCycles++;
                    }
                    Assert.That(sub.Rows[0].Name.ToString(), Is.EqualTo("a kept name of its own for cycle " + cycle));
                }

                // A fresh byte store is allocated only when one fills, so some cycles allocating means the kept string
                // was read into fresh stores.
                Assert.That(allocatingCycles, Is.GreaterThan(0).And.LessThan(Cycles / 10));
                Assert.That(first.Name.ToString(), Is.EqualTo(firstName), "the row copied first reads its own bytes");
            }
        }

        private static void Refused(Action read, ref int refused, ref int served)
        {
            try
            {
                read();
                served++;
            }
            catch (WrongThreadException)
            {
                refused++;
            }
        }
    }
}
