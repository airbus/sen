// === DroneLetGoTests.cs ==============================================================================================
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
    // An object its author lets go, as a C++ owner drops its shared_ptr: a published one keeps staging and answering
    // until it is removed or its component stops; an unpublished one goes on the component's thread, at once there or
    // at the next cycle when let go from another thread. One run holds the four objects; each test reads one of them.
    [TestFixture]
    public sealed class DroneLetGoTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_let_go\n";

        private LettingOwner owner_;
        private Counts counts_;
        private int handlesBefore_;
        private int handlesAfter_;

        [OneTimeSetUp]
        public void RunTheObjectsLetGo()
        {
            handlesBefore_ = Handles.Live;
            owner_ = new LettingOwner("letting");
            KernelRun.Run(Yaml, owner_, owner_.WaitUntilDone, owner_.Describe,
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                          },
                          kernel => counts_ = kernel.ReadCounts());
            handlesAfter_ = Handles.Live;
            Assert.That(owner_.Failure, Is.Null, owner_.Failure);
        }

        // A published object let go stages in every cycle until its removal, answers a caller, and is gone once
        // removed.
        [Test]
        public void APublishedObjectLetGoKeepsStagingAndAnsweringUntilItsRemoval()
        {
            Assert.Multiple(() =>
            {
                Assert.That(owner_.StagedAfterLetGo, Is.EqualTo(owner_.CyclesFromLetGoToRemoval),
                            "one stage per cycle from the let go to the remove: " + owner_.Describe());
                Assert.That(owner_.Described, Is.EqualTo("after: letgo (letgo)"), "its body answered a caller");
                Assert.That(owner_.AfterRemove, Is.EqualTo("ObjectDisposedException"), "gone at its remove");
            });
        }

        // An unpublished object let go from a pool thread is still there in that cycle and gone at the next.
        [Test]
        public void AnUnpublishedObjectLetGoFromAPoolThreadGoesAtTheNextCycle()
        {
            Assert.Multiple(() =>
            {
                Assert.That(owner_.SameCycle, Is.EqualTo("live"),
                            "let go from a pool thread, still there in that cycle");
                Assert.That(owner_.NextCycle, Is.EqualTo("ObjectDisposedException"), "and gone at the next");
            });
        }

        // A published object let go from a pool thread works on in later cycles.
        [Test]
        public void APublishedObjectLetGoFromAPoolThreadWorksOn()
        {
            Assert.That(owner_.PublishedFromPool, Is.EqualTo("live"), owner_.Describe());
        }

        // An object let go inside its own checked hook, before any add, takes the value and is gone at the next cycle.
        [Test]
        public void AnObjectLetGoInsideItsOwnCheckedHookGoesAtTheNextCycle()
        {
            Assert.Multiple(() =>
            {
                Assert.That(owner_.InItsHook, Is.EqualTo("staged"), "let go inside its own checked hook");
                Assert.That(owner_.AfterItsHook, Is.EqualTo("ObjectDisposedException"), "and gone at the next cycle");
            });
        }

        // A derived class's Dispose(bool) runs once for each object let go, whichever thread lets it go, and however
        // many times.
        [Test]
        public void ADerivedDisposeRunsOnceForEachObjectLetGo()
        {
            Assert.That(owner_.OwnDisposals, Is.EqualTo("p 1, u 1, q 1"), owner_.Describe());
        }

        // After the run the C library holds no owned object or detached handle, and after the kernel is disposed the
        // runtime holds no handle the run did not start with.
        [Test]
        public void ObjectsLetGoLeaveNothingBehindAfterTheRun()
        {
            Assert.Multiple(() =>
            {
                Assert.That(counts_.OwnedObjects, Is.EqualTo(0UL), "owned objects after the join");
                Assert.That(counts_.DetachedHandles, Is.EqualTo(0UL),
                            "detached handles left after the runtime's own release");
                Assert.That(handlesAfter_, Is.EqualTo(handlesBefore_),
                            "handles to managed objects after the kernel is disposed");
            });
        }
    }

    internal sealed class LetGoDrone : PlainDrone
    {
        private int updates_;
        private int staged_;
        private int ownDisposals_;
        private volatile bool counting_;

        internal LetGoDrone(string name)
            : base(name, "letgo")
        {
        }

        internal int Updates
        {
            get { return Volatile.Read(ref updates_); }
        }

        internal int StagedCount
        {
            get { return Volatile.Read(ref staged_); }
        }

        // How many times its own Dispose(true) ran.
        internal int OwnDisposals
        {
            get { return Volatile.Read(ref ownDisposals_); }
        }

        internal void CountFromNow()
        {
            counting_ = true;
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                Interlocked.Increment(ref ownDisposals_);
            }
            base.Dispose(disposing);
        }

        protected override void Update(RunContext context)
        {
            Interlocked.Increment(ref updates_);
            Autopilot = !Autopilot;
            if (counting_)
            {
                Interlocked.Increment(ref staged_);
            }
        }

        protected override string DescribeImpl(string prefix, bool @fixed)
        {
            return prefix + Model + " (" + Model + ")";
        }
    }

    // Lets itself go inside its own checked hook when asked for 42, where the C library releases nothing.
    internal sealed class SelfLettingDrone : PlainDrone
    {
        internal SelfLettingDrone(string name)
            : base(name, "self")
        {
        }

        protected override bool CruiseSpeedAcceptsSet(Speed value)
        {
            if (value.Value == 42.0)
            {
                Dispose();
            }
            return true;
        }
    }

    // p published, let go twice once it runs its hooks, called at the next cycle and removed once it answered; u
    // unpublished and let go from a pool thread; q published, let go from a pool thread and left to the stop; s let go
    // inside its own checked hook. The let go of all four happens in one cycle.
    internal sealed class LettingOwner : TestComponent
    {
        private Source air_;
        private LetGoDrone p_;
        private LetGoDrone u_;
        private LetGoDrone q_;
        private SelfLettingDrone s_;
        private Task<string> described_;
        private int cycles_;
        private int letGoAt_ = -1;
        private int removedAt_ = -1;
        private volatile string describedText_;
        private volatile string afterRemove_;
        private volatile string sameCycle_;
        private volatile string nextCycle_;
        private volatile string publishedFromPool_;
        private volatile string inItsHook_;
        private volatile string afterItsHook_;
        private volatile string ownDisposals_;
        private int stagedAfterLetGo_;
        private int cyclesFromLetGoToRemoval_;

        internal LettingOwner(string name)
            : base(name, 3U)
        {
        }

        internal string Described { get { return describedText_; } }

        internal string AfterRemove { get { return afterRemove_; } }

        internal string SameCycle { get { return sameCycle_; } }

        internal string NextCycle { get { return nextCycle_; } }

        internal string PublishedFromPool { get { return publishedFromPool_; } }

        internal string InItsHook { get { return inItsHook_; } }

        internal string AfterItsHook { get { return afterItsHook_; } }

        internal string OwnDisposals { get { return ownDisposals_; } }

        internal int StagedAfterLetGo { get { return Volatile.Read(ref stagedAfterLetGo_); } }

        internal int CyclesFromLetGoToRemoval { get { return Volatile.Read(ref cyclesFromLetGoToRemoval_); } }

        internal override string Describe()
        {
            return Volatile.Read(ref cycles_) + " cycles, let go at " + Volatile.Read(ref letGoAt_) + ", removed at "
                   + Volatile.Read(ref removedAt_) + ", staged after the let go " + StagedAfterLetGo + ", described "
                   + describedText_ + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                air_ = context.Source("local.letgo");
                p_ = new LetGoDrone("p");
                u_ = new LetGoDrone("u");
                q_ = new LetGoDrone("q");
                air_.Add(new[] { p_, q_ });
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
                Volatile.Write(ref cycles_, cycles_ + 1);
                if (letGoAt_ < 0)
                {
                    if (p_.Updates > 0 && q_.Updates > 0)
                    {
                        LetGo();
                    }
                    return;
                }
                if (cycles_ == letGoAt_ + 1)
                {
                    nextCycle_ = Reach(() => _ = u_.Autopilot);
                    afterItsHook_ = Reach(() => _ = s_.CruiseSpeed);
                    ownDisposals_ = "p " + p_.OwnDisposals + ", u " + u_.OwnDisposals + ", q " + q_.OwnDisposals;
                    described_ = Call(p_, "describe", "after: ");
                    return;
                }
                if (described_.IsCompleted && describedText_ == null)
                {
                    describedText_ = described_.Status == TaskStatus.RanToCompletion
                                         ? described_.Result
                                         : "the call ended " + described_.Status + ": " + described_.Exception;
                }
                if (removedAt_ < 0 && describedText_ != null)
                {
                    Volatile.Write(ref stagedAfterLetGo_, p_.StagedCount);
                    Volatile.Write(ref cyclesFromLetGoToRemoval_, cycles_ - letGoAt_);
                    Volatile.Write(ref removedAt_, cycles_);
                    air_.Remove(p_);
                    afterRemove_ = Reach(() => _ = p_.Autopilot);
                    publishedFromPool_ = Reach(() => _ = q_.Autopilot);
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        // All four in one cycle, once p and q run their hooks: p twice on this thread, u and q from a pool thread, and
        // s from inside its own checked hook.
        private void LetGo()
        {
            Volatile.Write(ref letGoAt_, cycles_);
            p_.CountFromNow();
            p_.Dispose();
            p_.Dispose();
            Task.Run(() => u_.Dispose()).Wait();
            sameCycle_ = Reach(() => _ = u_.Autopilot);
            Task.Run(() => q_.Dispose()).Wait();
            s_ = new SelfLettingDrone("s");
            inItsHook_ = Outcomes.Of(() => s_.CruiseSpeed = 42.0, "staged");
        }

        // Whether a read still reaches the object: live, or the type of the exception it throws.
        private static string Reach(Action read)
        {
            try
            {
                read();
                return "live";
            }
            catch (Exception e)
            {
                return e.GetType().Name;
            }
        }

        // Through the C library's call path, as a caller of the object would; a handle has no calls of its own.
        private Task<string> Call(LetGoDrone target, string method, string prefix)
        {
            WireWriter args = new WireWriter(16);
            args.WriteUtf8(prefix);
            args.WriteBool(false);
            return ObjectCalls.Call(NativeApi, target.NativeHandle, MemberIds.Method(NativeApi, method), args.ToArray(),
                                    TestOptions.CallDeadline, Decode.Utf8);
        }
    }
}
