// === DroneHookFailureTests.cs ========================================================================================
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
using Sen.Interop;

namespace Sen.Model.Tests
{
    // What a throw in an owner's own code does: a checked hook's refuses the value, thrown again at the owner's own
    // set and refusing a consumer's request; an Update's fails the component, which stops the kernel with exit code 1.
    [TestFixture]
    public sealed class DroneHookFailureTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_hook_failure\n";

        // A checked hook that throws refuses the owner's own set with the hook's exception and a request with Sen's
        // refusal of the value.
        [Test]
        [Timeout(120000)]
        public void ACheckedHookThatThrowsRefusesTheOwnersSetWithItsOwnExceptionAndARequest()
        {
            ThrowingHookOwner owner = new ThrowingHookOwner("owner");
            GrumpyRequester requester = new GrumpyRequester("requester");
            KernelRun.Run(Yaml, requester, requester.WaitUntilDone, requester.Describe, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
                config.Add(owner);
            });

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(requester.Failure, Is.Null, requester.Failure);
            Assert.That(owner.OwnSet, Is.EqualTo("InvalidOperationException: grumpy refuses the value"),
                        "the hook's own exception, on the owner's set line");
            Assert.That(requester.Outcome, Does.StartWith("refused: "), "a request over the throwing hook");
            Assert.That(requester.Outcome, Does.Contain("invalid value for property cruiseSpeed"));
        }

        // An Update that throws fails its component once, the kernel stops with exit code 1, and the runtime releases
        // the owned object and its handle.
        [Test]
        [Timeout(120000)]
        public void AnUpdateThatThrowsFailsItsComponentAndTheKernelStopsWithExitCodeOne()
        {
            FailingOwner owner = new FailingOwner("failing");
            Counts counts = default(Counts);
            KernelRun.RunToItsOwnStop(Yaml, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
                config.Add(owner);
            }, 1, owner.Describe, kernel => counts = kernel.ReadCounts());

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(owner.StoppedByItsCycle, Is.False, "the stop came from the failure, not the fallback");
            Assert.That(owner.Throws, Is.EqualTo(1), "the one Update that threw");
            Assert.That(counts.OwnedObjects, Is.EqualTo(0UL), "owned objects after the join");
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL),
                        "detached handles left after the runtime's own release");
        }
    }

    internal sealed class Grumpy : PlainDrone
    {
        internal Grumpy(string name)
            : base(name, "grumpy")
        {
        }

        protected override bool CruiseSpeedAcceptsSet(Speed value)
        {
            if (value.Value > 500.0)
            {
                throw new InvalidOperationException("grumpy refuses the value");
            }
            return true;
        }
    }

    // Sets 600 on its own Grumpy before publishing it, which the hook throws over.
    internal sealed class ThrowingHookOwner : TestComponent
    {
        private Source air_;
        private volatile string ownSet_;

        internal ThrowingHookOwner(string name)
            : base(name, 3U)
        {
        }

        internal string OwnSet { get { return ownSet_; } }

        internal override string Describe()
        {
            return "own set " + ownSet_ + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                air_ = context.Source("local.grumpy");
                Grumpy grumpy = new Grumpy("g-1");
                try
                {
                    grumpy.CruiseSpeed = 600.0;
                    ownSet_ = "accepted";
                }
                catch (Exception e)
                {
                    ownSet_ = e.GetType().Name + ": " + e.Message;
                }
                air_.Add(grumpy);
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }
    }

    // Requests 600 of the Grumpy it sees, and keeps how the request ended.
    internal sealed class GrumpyRequester : TestComponent
    {
        private Drone.Subscription drones_;
        private Task<RequestOutcome> request_;
        private volatile string outcome_;
        private int cycles_;

        internal GrumpyRequester(string name)
            : base(name, 4U)
        {
        }

        internal string Outcome { get { return outcome_; } }

        internal override string Describe()
        {
            return Volatile.Read(ref cycles_) + " cycles, outcome " + outcome_
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM local.grumpy");
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                Volatile.Write(ref cycles_, cycles_ + 1);
                if (request_ == null && drones_.Count == 1)
                {
                    request_ = drones_.Objects[0].SetNextCruiseSpeedAsync(600.0, TestOptions.CallDeadline);
                }
                if (request_ != null && request_.IsCompleted && outcome_ == null)
                {
                    outcome_ = request_.Status != TaskStatus.RanToCompletion
                               ? "ended " + request_.Status + ": " + request_.Exception
                               : request_.Result.Refused ? "refused: " + request_.Result.Message : "accepted";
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

    // Its third Update throws; it counts the throws on itself, so no count outlives the test.
    internal sealed class Thrower : PlainDrone
    {
        private int updates_;
        private int throws_;

        internal Thrower(string name)
            : base(name, "thrower")
        {
        }

        internal int Throws
        {
            get { return Volatile.Read(ref throws_); }
        }

        protected override void Update(RunContext context)
        {
            if (++updates_ == 3)
            {
                Interlocked.Increment(ref throws_);
                throw new InvalidOperationException("the third update fails");
            }
        }
    }

    // Publishes a Thrower; should the failure not stop the kernel, stops it itself with 0 after 50 cycles.
    internal sealed class FailingOwner : TestComponent
    {
        private const int Fallback = 50;

        private Source air_;
        private Thrower published_;
        private int cycles_;
        private volatile bool stoppedByItsCycle_;

        internal FailingOwner(string name)
            : base(name, 3U)
        {
        }

        internal bool StoppedByItsCycle { get { return stoppedByItsCycle_; } }

        // The throws of the drone it published, none before it published one.
        internal int Throws
        {
            get
            {
                Thrower published = Volatile.Read(ref published_);
                return published == null ? 0 : published.Throws;
            }
        }

        internal override string Describe()
        {
            return Volatile.Read(ref cycles_) + " cycles, " + Throws + " throw(s)"
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                Thrower thrower = new Thrower("t-1");
                air_ = context.Source("local.failing");
                air_.Add(thrower);
                Volatile.Write(ref published_, thrower);
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            Volatile.Write(ref cycles_, cycles_ + 1);
            if (cycles_ == Fallback)
            {
                stoppedByItsCycle_ = true;
                RequestStop(0);
            }
        }
    }
}
