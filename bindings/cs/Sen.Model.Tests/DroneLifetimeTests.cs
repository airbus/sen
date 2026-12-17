// === DroneLifetimeTests.cs ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Airfield;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // What owned objects leave behind: built, published, removed, disposed or left to the stop, under a full
    // collection every cycle while their hooks run and one of their bodies is called. After the join the C library
    // holds none of them, and after the kernel is disposed the runtime holds no handle the test did not start with.
    [TestFixture]
    public sealed class DroneLifetimeTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_lifetime\n";

        // Owned objects keep running their hooks and answering calls under forced collections, each is unregistered
        // once, and after the run neither the C library nor the runtime holds anything of them.
        [Test]
        [Timeout(120000)]
        public void OwnedObjectsLeaveNothingBehindAndOutliveForcedCollectionsWhileTheCLibraryHoldsThem()
        {
            int handlesBefore = Handles.Live;
            KeepingOwner owner = new KeepingOwner("keeper");
            Counts counts = default;
            KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe,
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                          },
                          kernel => counts = kernel.ReadCounts());

            Assert.Multiple(() =>
            {
                Assert.That(owner.Failure, Is.Null, owner.Failure);
                Assert.That(owner.Described, Is.EqualTo("x: kept (kept)"), "a body called under forced collections");
                Assert.That(owner.UpdatesAfterCollections, Is.GreaterThan(0),
                            "update hooks after the first collection");
                Assert.That(owner.DisposedWhilePublishedUpdates, Is.GreaterThan(0),
                            "a disposed published object's hooks run on");
                Assert.That(owner.RemovedUnregistered, Is.EqualTo(1), "unregistered inside the remove");
                Assert.That(owner.LeftUnregistered, Is.EqualTo(1),
                            "unregistered at the stop, for the one left published");
                Assert.That(counts.OwnedObjects, Is.EqualTo(0UL), "owned objects after the join");
                Assert.That(counts.HeldUsers, Is.EqualTo(0UL), "held users after the join");
                Assert.That(counts.PendingCalls, Is.EqualTo(0UL), "pending calls after the join");
                Assert.That(counts.DetachedHandles, Is.EqualTo(0UL),
                            "detached handles left after the runtime's own release");
                Assert.That(Handles.Live, Is.EqualTo(handlesBefore),
                            "handles to managed objects after the kernel is disposed");
            });
        }
    }

    internal sealed class Keeper : PlainDrone
    {
        private int updates_;
        private int unregistered_;

        internal Keeper(string name)
            : base(name, "kept")
        {
        }

        internal int Updates
        {
            get { return Volatile.Read(ref updates_); }
        }

        internal int UnregisteredTimes
        {
            get { return Volatile.Read(ref unregistered_); }
        }

        protected override string DescribeImpl(string prefix, bool @fixed)
        {
            return prefix + Model + " (kept)";
        }

        protected override void Update(RunContext context)
        {
            Interlocked.Increment(ref updates_);
        }

        protected override void Unregistered(RunContext context)
        {
            Interlocked.Increment(ref unregistered_);
        }
    }

    // Five drones: a published then removed and disposed, b published then disposed, c disposed unpublished, d left
    // published and e left unpublished, both to the stop. Every cycle starts with a full collection, and each step
    // starts once the one before it is seen to have happened.
    internal sealed class KeepingOwner : TestComponent
    {
        // How many cycles run under a collection at least, and how many of them after b's dispose. What they check
        // is an absence, that no object is collected while the C library holds it, so a count is all that bounds it.
        private const int CollectedCycles = 14;
        private const int CyclesAfterTheDispose = 3;

        private Source air_;
        private Keeper a_;
        private Keeper b_;
        private Keeper d_;
        private Task<string> described_;
        private int cycles_;
        private int updatesAtFirstCollection_ = -1;
        private int bUpdatesAtDispose_ = -1;
        private int disposedAt_ = -1;
        private volatile string describedText_;
        private int updatesAfterCollections_;
        private int disposedWhilePublishedUpdates_;
        private int removedUnregistered_ = -1;

        internal KeepingOwner(string name)
            : base(name, 3U)
        {
        }

        internal string Described
        {
            get { return describedText_; }
        }

        internal int UpdatesAfterCollections
        {
            get { return Volatile.Read(ref updatesAfterCollections_); }
        }

        internal int DisposedWhilePublishedUpdates
        {
            get { return Volatile.Read(ref disposedWhilePublishedUpdates_); }
        }

        internal int RemovedUnregistered
        {
            get { return Volatile.Read(ref removedUnregistered_); }
        }

        internal int LeftUnregistered
        {
            get { return d_ == null ? -1 : d_.UnregisteredTimes; }
        }

        internal override string Describe()
        {
            return Volatile.Read(ref cycles_) + " cycles, described " + describedText_ + ", a unregistered "
                   + RemovedUnregistered + ", b updates after its dispose " + DisposedWhilePublishedUpdates
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                air_ = context.Source("local.keep");
                a_ = new Keeper("a");
                b_ = new Keeper("b");
                Keeper c = new Keeper("c");
                d_ = new Keeper("d");
                new Keeper("e");
                air_.Add(new[] { a_, b_, d_ });
                c.Dispose();
            }
            catch (Exception e)
            {
                Fail("building threw: " + e);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                GC.Collect();
                GC.WaitForPendingFinalizers();
                GC.Collect();
                Volatile.Write(ref cycles_, cycles_ + 1);
                if (updatesAtFirstCollection_ < 0)
                {
                    updatesAtFirstCollection_ = d_.Updates;
                }
                Volatile.Write(ref updatesAfterCollections_, d_.Updates - updatesAtFirstCollection_);
                Step();
                if (bUpdatesAtDispose_ >= 0)
                {
                    Volatile.Write(ref disposedWhilePublishedUpdates_, b_.Updates - bUpdatesAtDispose_);
                }
                if (cycles_ >= CollectedCycles && disposedAt_ >= 0 && cycles_ - disposedAt_ >= CyclesAfterTheDispose)
                {
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        // Calls b once it runs its hooks, removes a once it runs its hooks, and disposes b once the call answered.
        private void Step()
        {
            if (described_ == null && b_.Updates > 0)
            {
                described_ = Call(b_, "describe", "x: ");
            }
            if (described_ != null && described_.IsCompleted && describedText_ == null)
            {
                describedText_ = described_.Status == TaskStatus.RanToCompletion
                                     ? described_.Result
                                     : "the call ended " + described_.Status + ": " + described_.Exception;
            }
            if (removedUnregistered_ < 0 && a_.Updates > 0)
            {
                air_.Remove(a_);
                Volatile.Write(ref removedUnregistered_, a_.UnregisteredTimes);
                a_.Dispose();
                return;
            }
            if (disposedAt_ < 0 && removedUnregistered_ >= 0 && describedText_ != null)
            {
                bUpdatesAtDispose_ = b_.Updates;
                b_.Dispose();
                disposedAt_ = cycles_;
            }
        }

        // Through the C library's call path, as a caller of the object would; a handle has no calls of its own.
        private Task<string> Call(Keeper target, string method, string prefix)
        {
            WireWriter args = new WireWriter(16);
            args.WriteUtf8(prefix);
            args.WriteBool(false);
            return ObjectCalls.Call(NativeApi, target.NativeHandle, MemberIds.Method(NativeApi, method), args.ToArray(),
                                    TestOptions.CallDeadline, Decode.Utf8);
        }
    }
}
