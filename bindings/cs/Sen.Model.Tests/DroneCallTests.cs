// === DroneCallTests.cs ===============================================================================================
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
    // Calls from the generated handle, the owner and the caller in two components of one kernel: the owner's body
    // answers through the C++ generated path, never Sen's reflection entry, whose uses the C library counts for tests;
    // a call through a handle whose object has left ends as gone.
    [TestFixture]
    public sealed class DroneCallTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_calls\n";

        // Calls through generated handles are answered by the owner's body and take no by-name entry, while a
        // registration by name, the control, takes exactly one.
        [Test]
        [Timeout(120000)]
        public void AGeneratedCallTakesTheGeneratedPathAndARegistrationByNameIsCounted()
        {
            CalledOwner owner = new CalledOwner("owner", false);
            HandleCaller caller = new HandleCaller("caller", owner, false);
            Run(owner, caller);

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(caller.Failure, Is.Null, caller.Failure);
            Assert.That(caller.Answers, Is.EquivalentTo(new[] { "p: called-0 (fixed)", "p: called-1 (fixed)",
                                                               "p: called-2 (fixed)" }));
            Assert.That(caller.TookOff, Is.EqualTo(new[] { true, true, true }), "a method taking a timestamp");
            Assert.That(caller.EntriesAfterCalls - caller.EntriesBeforeCalls, Is.EqualTo(0UL),
                        "calls from generated code that took Sen's reflection entry");
            Assert.That(owner.EntriesAfterRegistering - caller.EntriesAfterCalls, Is.EqualTo(1UL),
                        "the registration by name, which the entry count must see");
        }

        // A call through a held handle once its subscription has seen the owner remove the object ends as ObjectGone
        // with the runtime's answer, and reads of the handle say it is detached. Sen's own answer, for a call that
        // reaches the owner, is DeferredAnswerTests' to check.
        [Test]
        [Timeout(120000)]
        public void ACallThroughAHandleWhoseObjectLeftTheSubscriptionEndsAsGone()
        {
            CalledOwner owner = new CalledOwner("owner", true);
            HandleCaller caller = new HandleCaller("caller", owner, true);
            Run(owner, caller);

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(caller.Failure, Is.Null, caller.Failure);
            Assert.That(caller.AfterRemoval, Is.Not.Null, "no call was made after the removal");
            Assert.That(caller.AfterRemoval.Reason, Is.EqualTo(CallFailureReason.ObjectGone),
                        caller.AfterRemoval.ToString());
            Assert.That(caller.AfterRemoval.Message, Is.EqualTo("the object has left the subscription"),
                        caller.AfterRemoval.ToString());
            Assert.That(caller.ReadAfterRemoval, Is.EqualTo("alive False, name Detached, model Detached"),
                        "the kept object, read once its subscription had seen it leave");
        }

        // Argument bytes the glue cannot decode, or that leave a byte over, are refused at the call with Internal and
        // leave the runtime's holds as they were.
        [Test]
        [Timeout(120000)]
        public void ArgumentsTheGlueRefusesAreRefusedAtTheCallAndFreeNothing()
        {
            CalledOwner owner = new CalledOwner("owner", false, true);
            KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe,
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                          });

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(owner.RefusedWith, Is.Not.Null, "the call was not refused");
            // Bytes that are not the arguments, which generated code never writes: Internal, as on the owned paths.
            Assert.That(owner.RefusedWith.Kind, Is.EqualTo(SenErrorKind.Internal), owner.RefusedWith.ToString());
            Assert.That(owner.RefusedWith.Message, Does.Contain("do not decode as the method's arguments"),
                        owner.RefusedWith.Message);
            Assert.That(owner.LeftOverWith, Is.Not.Null, "a byte over the arguments was not refused");
            Assert.That(owner.LeftOverWith.Kind, Is.EqualTo(SenErrorKind.Internal), owner.LeftOverWith.ToString());
            Assert.That(owner.LeftOverWith.Message, Does.Contain("bytes are left over"), owner.LeftOverWith.Message);
            Assert.That(owner.HandlesAfterRefusal, Is.EqualTo(owner.HandlesBeforeRefusal),
                        "a refused call leaves the runtime's holds as they were: nothing handed out, nothing freed");
        }

        // A property's getter is a method to Sen and none to the generated caller: called by its id it goes by name,
        // which the entry count sees, and Sen answers it, as it does for a class with no glue.
        [Test]
        [Timeout(120000)]
        public void AGetterCalledByItsIdGoesByNameAndIsAnswered()
        {
            GetterCaller caller = new GetterCaller("caller");
            KernelRun.Run(Yaml, caller, caller.WaitUntilDone, caller.Describe,
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                          });

            Assert.That(caller.Failure, Is.Null, caller.Failure);
            Assert.That(caller.Answer, Is.EqualTo("answered called-0"), "the getter's answer, the drone's model");
            Assert.That(caller.EntriesMoved, Is.EqualTo(1UL), "calls that took Sen's reflection entry");
        }

        private static void Run(CalledOwner owner, HandleCaller caller)
        {
            Counts counts = default;
            KernelRun.Run(Yaml, caller, caller.WaitUntilDone, () => caller.Describe() + "; " + owner.Describe(),
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                              config.Add(owner);
                          },
                          kernel => counts = kernel.ReadCounts());
            Assert.That(counts.PendingCalls, Is.EqualTo(0UL), "pending calls after the join");
            Assert.That(counts.Registrations, Is.EqualTo(0UL), "registrations after the join");
        }
    }

    internal sealed class CalledDrone : PlainDrone
    {
        private volatile bool registered_;

        internal CalledDrone(string name)
            : base(name, name)
        {
        }

        // Sen has registered it, so a call by name finds it.
        internal bool IsRegistered
        {
            get { return registered_; }
        }

        protected override void Registered(RunContext context)
        {
            registered_ = true;
        }

        protected override string DescribeImpl(string prefix, bool @fixed)
        {
            return prefix + Model + (@fixed ? " (fixed)" : string.Empty);
        }

        protected override bool TakeOffImpl(TimeStamp at)
        {
            return at.NanosecondsSinceEpoch > 0;
        }
    }

    // Publishes three drones. Once the caller has called them all it registers for one's changes by name; or, removing,
    // it takes the first off its source once the caller holds its handle; or, refusing, it calls the first with
    // argument bytes the glue refuses and is done.
    internal sealed class CalledOwner : TestComponent
    {
        private readonly bool removing_;
        private readonly bool refusing_;
        private readonly List<CalledDrone> drones_ = new List<CalledDrone>();
        private Source air_;
        private IDisposable watch_;
        private volatile SenException refusal_;
        private volatile SenException leftOver_;
        private int handlesBefore_;
        private int handlesAfter_;
        private volatile bool callerCalled_;
        private volatile bool callerHolds_;
        private volatile bool removed_;
        private volatile bool registered_;
        private ulong entriesAfterRegistering_;

        internal CalledOwner(string name, bool removing, bool refusing = false)
            : base(name, 3U)
        {
            removing_ = removing;
            refusing_ = refusing;
        }

        internal SenException RefusedWith
        {
            get { return refusal_; }
        }

        internal SenException LeftOverWith
        {
            get { return leftOver_; }
        }

        internal int HandlesBeforeRefusal
        {
            get { return Volatile.Read(ref handlesBefore_); }
        }

        internal int HandlesAfterRefusal
        {
            get { return Volatile.Read(ref handlesAfter_); }
        }

        internal bool Removed
        {
            get { return removed_; }
        }

        internal bool Registered
        {
            get { return registered_; }
        }

        internal ulong EntriesAfterRegistering
        {
            get { return Interlocked.Read(ref entriesAfterRegistering_); }
        }

        internal void CallerCalled()
        {
            callerCalled_ = true;
        }

        internal void CallerHolds()
        {
            callerHolds_ = true;
        }

        internal override string Describe()
        {
            return "owner: " + drones_.Count + " drones" + (removed_ ? ", removed one" : string.Empty)
                   + (registered_ ? ", registered" : string.Empty)
                   + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            air_ = context.Source("sim.air");
            for (int i = 0; i < 3; i++)
            {
                drones_.Add(new CalledDrone("called-" + i));
            }
            air_.Add(drones_);
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (refusing_ && !IsDone)
                {
                    Refuse();
                    return;
                }
                if (removing_ && callerHolds_ && !removed_)
                {
                    air_.Remove(drones_[0]);
                    removed_ = true;
                }
                if (!removing_ && callerCalled_ && !registered_)
                {
                    // A static property has no generated change registration, so this one stays by name.
                    uint model = MemberIds.Property(NativeApi, "model");
                    watch_ = ObjectCalls.OnChanged(this, drones_[1].NativeHandle, model, delegate { });
                    Interlocked.Exchange(ref entriesAfterRegistering_, NativeApi.ReadCounts().ByNameUses);
                    registered_ = true;
                }
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }

        protected override void OnRunEnded()
        {
            watch_?.Dispose();
        }

        // Three bytes that are no prefix and flag, then a prefix and flag with a byte over: the glue's reader refuses
        // both before anything is sent, and Sen's own reader takes neither as the arguments.
        private void Refuse()
        {
            Volatile.Write(ref handlesBefore_, Handles.Live);
            refusal_ = CallWith(new byte[] { 1, 2, 3 });
            WireWriter over = new WireWriter(16);
            over.WriteUtf8("p: ");
            over.WriteBool(true);
            over.WriteUInt8(0);
            leftOver_ = CallWith(over.ToArray());
            Volatile.Write(ref handlesAfter_, Handles.Live);
            Done();
        }

        private SenException CallWith(byte[] args)
        {
            try
            {
                ObjectCalls.Call(NativeApi, drones_[0].NativeHandle, MemberIds.Method(NativeApi, "describe"), args,
                                 Deadline.Default, answer => answer.Length);
                return null;
            }
            catch (SenException e)
            {
                return e;
            }
        }
    }

    // Publishes one drone and, once Sen has registered it, calls its model's getter by id, as a caller of the C
    // library can and generated code never does, reading the entry count around the call.
    internal sealed class GetterCaller : TestComponent
    {
        private CalledDrone drone_;
        private Task<string> getter_;
        private int cycles_;
        private ulong entriesBefore_;
        private ulong entriesMoved_;
        private volatile string answer_;

        internal GetterCaller(string name)
            : base(name, 3U)
        {
        }

        internal string Answer
        {
            get { return answer_; }
        }

        internal ulong EntriesMoved
        {
            get { return Interlocked.Read(ref entriesMoved_); }
        }

        internal override string Describe()
        {
            return "caller: " + Volatile.Read(ref cycles_) + " cycles, drone registered "
                   + (drone_ != null && drone_.IsRegistered) + ", " + (answer_ ?? "no answer")
                   + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            drone_ = new CalledDrone("called-0");
            context.Source("sim.air").Add(drone_);
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                Volatile.Write(ref cycles_, cycles_ + 1);
                if (IsDone || !drone_.IsRegistered)
                {
                    return;
                }
                if (getter_ == null)
                {
                    uint getter = MemberIds.Method(NativeApi, "getModel");
                    entriesBefore_ = NativeApi.ReadCounts().ByNameUses;
                    try
                    {
                        getter_ = ObjectCalls.Call(NativeApi, drone_.NativeHandle, getter, new byte[0],
                                                   Deadline.Default, Decode.Utf8);
                    }
                    catch (SenException e)
                    {
                        answer_ = e.Kind + ": " + e.Message;
                        Done();
                    }
                    Interlocked.Exchange(ref entriesMoved_, NativeApi.ReadCounts().ByNameUses - entriesBefore_);
                    return;
                }
                if (getter_.IsCompleted)
                {
                    answer_ = Outcomes.Of(getter_);
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }
    }

    // Subscribes to the drones and, once it sees all three, calls each through its generated handle, reading the
    // entry count before and after; or holds the first drone's handle until its owner removes it and this
    // subscription has seen it leave, then calls it and reads it.
    internal sealed class HandleCaller : TestComponent
    {
        // Cycles this subscription may take to see the removal before the test fails on it.
        private const int CyclesToSeeTheRemoval = 500;

        private readonly CalledOwner owner_;
        private readonly bool removing_;
        private readonly List<Task<string>> described_ = new List<Task<string>>();
        private readonly List<Task<bool>> tookOff_ = new List<Task<bool>>();
        private readonly List<string> answers_ = new List<string>();
        private readonly List<bool> tookOffAnswers_ = new List<bool>();
        private Drone.Subscription drones_;
        private Drone held_;
        private bool holding_;
        private Task<string> afterRemoval_;
        private ulong entriesBefore_;
        private ulong entriesAfter_;
        private volatile CallFailedException afterRemovalFailure_;
        private volatile string readAfterRemoval_;
        private int cyclesAfterTheRemoval_;

        internal HandleCaller(string name, CalledOwner owner, bool removing)
            : base(name, 4U)
        {
            owner_ = owner;
            removing_ = removing;
        }

        internal string ReadAfterRemoval
        {
            get { return readAfterRemoval_; }
        }

        internal ulong EntriesBeforeCalls
        {
            get { return Interlocked.Read(ref entriesBefore_); }
        }

        internal ulong EntriesAfterCalls
        {
            get { return Interlocked.Read(ref entriesAfter_); }
        }

        internal string[] Answers
        {
            get { lock (answers_) { return answers_.ToArray(); } }
        }

        internal bool[] TookOff
        {
            get { lock (answers_) { return tookOffAnswers_.ToArray(); } }
        }

        internal CallFailedException AfterRemoval
        {
            get { return afterRemovalFailure_; }
        }

        internal override string Describe()
        {
            return "caller: " + described_.Count + " calls, " + Answers.Length + " answers"
                   + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM sim.air");
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (IsDone)
                {
                    return;
                }
                if (removing_)
                {
                    Remove();
                }
                else
                {
                    Call(cycle);
                }
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }

        protected override void OnRunEnded()
        {
            drones_?.Dispose();
        }

        private void Call(Cycle cycle)
        {
            if (described_.Count == 0)
            {
                if (drones_.Count < 3)
                {
                    return;
                }
                Interlocked.Exchange(ref entriesBefore_, NativeApi.ReadCounts().ByNameUses);
                foreach (Drone drone in drones_.Objects)
                {
                    described_.Add(drone.DescribeAsync("p: ", true, TestOptions.CallDeadline));
                    tookOff_.Add(drone.TakeOffAsync(cycle.Time, TestOptions.CallDeadline));
                }
                return;
            }
            if (answers_.Count == 0)
            {
                if (!described_.TrueForAll(task => task.IsCompleted) || !tookOff_.TrueForAll(task => task.IsCompleted))
                {
                    return;
                }
                Interlocked.Exchange(ref entriesAfter_, NativeApi.ReadCounts().ByNameUses);
                lock (answers_)
                {
                    foreach (Task<string> answer in described_)
                    {
                        answers_.Add(answer.Status == TaskStatus.RanToCompletion ? answer.Result
                                                                                 : "failed: " + answer.Exception);
                    }
                    foreach (Task<bool> answer in tookOff_)
                    {
                        tookOffAnswers_.Add(answer.Status == TaskStatus.RanToCompletion && answer.Result);
                    }
                }
                owner_.CallerCalled();
                return;
            }
            if (owner_.Registered)
            {
                Done();
            }
        }

        private void Remove()
        {
            if (!holding_)
            {
                foreach (Drone drone in drones_.Objects)
                {
                    if (drones_.Count == 3 && drone.Id.Equals(FirstId()))
                    {
                        held_ = drone;
                        holding_ = true;
                        owner_.CallerHolds();
                    }
                }
                return;
            }
            if (afterRemoval_ == null)
            {
                if (!owner_.Removed)
                {
                    return;
                }
                // The call waits for this subscription's own view of the removal, so the runtime answers it.
                Drone still;
                if (drones_.TryGet("called-0", out still))
                {
                    if (++cyclesAfterTheRemoval_ >= CyclesToSeeTheRemoval)
                    {
                        Fail("the subscription still showed called-0 " + CyclesToSeeTheRemoval
                             + " cycles after its removal");
                    }
                    return;
                }
                afterRemoval_ = held_.DescribeAsync("p: ", true, TestOptions.CallDeadline);
            }
            if (!afterRemoval_.IsCompleted)
            {
                return;
            }
            Drone held = held_;
            readAfterRemoval_ = "alive " + held.IsAlive + ", name " + Read(() => held.Name) + ", model "
                                + Read(() => held.Model.ToString());
            if (afterRemoval_.Status == TaskStatus.Faulted)
            {
                afterRemovalFailure_ = afterRemoval_.Exception.InnerException as CallFailedException;
                if (afterRemovalFailure_ == null)
                {
                    Fail("the call failed with " + afterRemoval_.Exception.InnerException);
                }
            }
            else
            {
                string answered = afterRemoval_.Status == TaskStatus.RanToCompletion ? ": " + afterRemoval_.Result
                                                                                     : string.Empty;
                Fail("the call after the removal ended " + afterRemoval_.Status + answered);
            }
            Done();
        }

        private static string Read(Func<string> read)
        {
            try
            {
                return read();
            }
            catch (SenException refused)
            {
                return refused.Kind.ToString();
            }
        }

        // The first drone by name, which the owner removes.
        private ObjectId FirstId()
        {
            return drones_.TryGet("called-0", out Drone handle) ? handle.Id : default(ObjectId);
        }
    }
}
