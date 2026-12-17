// === OwnerPathTests.cs ===============================================================================================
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
using Airfield;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // Three paths of an owner the other tests do not take: a drone its author keeps no reference to, a body whose
    // answer is not its method's return value, and Sen's refusal of an add that was given no callback.
    [TestFixture]
    public sealed class OwnerPathTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_owner_paths\n";

        // A drone nothing of its author's holds, the commonest way to publish, keeps staging through collections
        // forced every cycle until its component stops, and goes then.
        [Test]
        [Timeout(120000)]
        public void ADroneNobodyHoldsKeepsMovingThroughForcedCollections()
        {
            int handlesBefore = Handles.Live;
            Unholder owner = new Unholder("unholder");
            MoveWatcher watcher = new MoveWatcher("watcher");
            Counts counts = default(Counts);
            KernelRun.Run(Yaml, watcher, watcher.WaitUntilDone, watcher.Describe,
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                              config.Add(owner);
                          },
                          kernel => counts = kernel.ReadCounts());

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(watcher.Failure, Is.Null, watcher.Failure);
            Assert.That(watcher.Moves, Is.GreaterThanOrEqualTo(MoveWatcher.MovesWanted), watcher.Describe());
            Assert.That(owner.Collections, Is.GreaterThanOrEqualTo(MoveWatcher.MovesWanted), "collections forced");
            Assert.That(counts.OwnedObjects, Is.EqualTo(0UL), "owned objects after the join");
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL),
                        "detached handles left after the runtime's own release");
            Assert.That(Handles.Live, Is.EqualTo(handlesBefore),
                        "handles to managed objects after the kernel is disposed");
        }

        // A body whose answer is a string followed by one more byte fails the call, since the glue refuses the byte
        // left over, and the drone answers its next call.
        [Test]
        [Timeout(120000)]
        public void ABodyWhoseAnswerIsNotItsReturnValueFailsTheCallAndTheNextIsAnswered()
        {
            Answerer owner = new Answerer("answerer");
            KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
            });

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(owner.Wrong, Is.EqualTo("BodyThrew: bytes are left over after the last value"));
            Assert.That(owner.Right, Is.EqualTo("answered after: visible (c#)"), "the drone answers its next call");
        }

        // Sen's refusal of an add given no callback is one warning in the component's log. The line is the runtime's,
        // through its test watch; that Sen's logger receives a written line is the C library's own test.
        [Test]
        [Timeout(120000)]
        public void SensRefusalOfAnAddWithNoCallbackIsAWarningInTheComponentsLog()
        {
            NamePublisher first = new NamePublisher("first", 0, TestOptions.Group(3U));
            using (LogCapture log = new LogCapture())
            {
                Uncalled second = new Uncalled("second", log);
                KernelRun.Run(Yaml, second, second.WaitUntilDone, second.Describe, config =>
                {
                    config.Link<Airfield.Fom.Package>();
                    config.Link<Airfield.Package>();
                    config.Add(first);
                });

                Assert.That(first.Failure, Is.Null, first.Failure);
                Assert.That(second.Failure, Is.Null, second.Failure);
                Assert.That(log.Lines, Is.EqualTo(new[]
                {
                    "second, Warn: Sen refused the publication of dup and 0 other(s): DuplicateName, a name of the "
                    + "batch is already used on this bus; nothing was published"
                }));
            }
        }
    }

    // Stages a cruise speed of its own every cycle, so a reader sees it move only while the drone is alive.
    internal sealed class MovingDrone : FleetDrone
    {
        private int moves_;

        internal MovingDrone(string name)
            : base(name, "visible")
        {
        }

        protected override void Update(RunContext context)
        {
            moves_++;
            CruiseSpeed = (moves_ % 400) + 1;
        }
    }

    // Publishes a drone it keeps no reference to, then forces collections in every cycle.
    internal sealed class Unholder : TestComponent
    {
        private int collections_;

        internal Unholder(string name)
            : base(name, 3U)
        {
        }

        internal int Collections
        {
            get { return Volatile.Read(ref collections_); }
        }

        internal override string Describe()
        {
            return Collections + " collections" + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                context.Source("local.unheld").Add(new MovingDrone("m-1"));
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            GC.Collect();
            GC.WaitForPendingFinalizers();
            GC.Collect();
            Interlocked.Increment(ref collections_);
        }
    }

    // Reads the unheld drone's cruise speed each cycle and counts how often it changed.
    internal sealed class MoveWatcher : TestComponent
    {
        internal const int MovesWanted = 20;

        private Drone.Subscription drones_;
        private double last_ = double.NaN;
        private int moves_;

        internal MoveWatcher(string name)
            : base(name, 4U)
        {
        }

        internal int Moves
        {
            get { return Volatile.Read(ref moves_); }
        }

        internal override string Describe()
        {
            return Moves + " moves seen" + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM local.unheld");
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (drones_.Count != 1)
                {
                    return;
                }
                double speed = drones_.Rows[0].CruiseSpeed.Value;
                if (!double.IsNaN(last_) && speed != last_ && Interlocked.Increment(ref moves_) >= MovesWanted)
                {
                    Done();
                }
                last_ = speed;
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }
    }

    // Answers describe with a value and a byte more while asked to.
    internal sealed class WrongAnswerDrone : FleetDrone
    {
        private const int DescribeSlot = 0;

        internal WrongAnswerDrone(string name)
            : base(name, "visible")
        {
        }

        internal bool AnswerWrongly { get; set; }

        protected override bool InvokeBody(int slot, ref WireCursor args, ref WireWriter result)
        {
            if (slot == DescribeSlot && AnswerWrongly)
            {
                result.WriteUtf8("wrong");
                result.WriteBool(true);
                return true;
            }
            return base.InvokeBody(slot, ref args, ref result);
        }
    }

    // Publishes a drone that answers wrongly, calls it, then lets it answer and calls it again.
    internal sealed class Answerer : TestComponent
    {
        private WrongAnswerDrone drone_;
        private uint describe_;
        private Task<string> wrong_;
        private Task<string> right_;
        private volatile string wrongText_;
        private volatile string rightText_;

        internal Answerer(string name)
            : base(name, 3U)
        {
        }

        internal string Wrong
        {
            get { return wrongText_; }
        }

        internal string Right
        {
            get { return rightText_; }
        }

        internal override string Describe()
        {
            return "wrong " + (wrongText_ ?? "unanswered") + ", right " + (rightText_ ?? "unanswered")
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                describe_ = MemberIds.Method(NativeApi, "describe");
                drone_ = new WrongAnswerDrone("w-1") { AnswerWrongly = true };
                context.Source("local.answers").Add(drone_);
                wrong_ = Call("before: ");
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (wrong_ != null && wrong_.IsCompleted && wrongText_ == null)
                {
                    wrongText_ = Outcomes.Of(wrong_);
                    drone_.AnswerWrongly = false;
                    right_ = Call("after: ");
                }
                if (right_ != null && right_.IsCompleted && rightText_ == null)
                {
                    rightText_ = Outcomes.Of(right_);
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        // Through the C library's call path, as a caller of the object would.
        private Task<string> Call(string prefix)
        {
            WireWriter args = new WireWriter(16);
            args.WriteUtf8(prefix);
            args.WriteBool(false);
            return ObjectCalls.Call(NativeApi, drone_.NativeHandle, describe_, args.ToArray(), TestOptions.CallDeadline,
                                    Decode.Utf8);
        }
    }

    // Publishes "dup", with no callback for Sen's refusal, once the other component's "dup" shows on the bus; done
    // when the refusal's line is in the log, which the runtime writes in the refusal's callback on this thread.
    internal sealed class Uncalled : TestComponent
    {
        private const string Dup = "dup";

        private readonly LogCapture log_;
        private Source air_;
        private Drone.Subscription drones_;
        private volatile bool added_;

        internal Uncalled(string name, LogCapture log)
            : base(name, 4U)
        {
            log_ = log;
        }

        internal override string Describe()
        {
            return (added_ ? "added, " : "not added, ") + log_.Lines.Length + " line(s) logged"
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            air_ = context.Source("local.dup");
            drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM local.dup");
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (!added_)
                {
                    if (drones_.TryGet(Dup, out _))
                    {
                        added_ = true;
                        air_.Add(new PlainDrone(Dup, "plain"));
                    }
                    return;
                }
                if (log_.Lines.Length > 0)
                {
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        protected override void OnRunEnded()
        {
            drones_?.Dispose();
        }
    }
}
