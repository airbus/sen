// === DroneRefusalTests.cs ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using NUnit.Framework;
using Airfield;

namespace Sen.Model.Tests
{
    // Sen's refusal of an add whose name another component already publishes on the bus. The add returns, and the
    // callback is called once for the whole batch, before the component's next cycle.
    [TestFixture]
    public sealed class DroneRefusalTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_refusal\n";

        // A batch whose first name another component already publishes is refused whole, once, with DuplicateName,
        // and the callback comes after the add returned and before the next cycle; the one Sen took is taken back.
        [Test]
        [Timeout(120000)]
        public void SensRefusalOfABatchReachesItsCallbackOnceBeforeTheNextCycle()
        {
            NamePublisher first = new NamePublisher("first", 0, TestOptions.Group(3U));
            NamePublisher second = new NamePublisher("second", 1, TestOptions.Group(4U));
            KernelRun.Run(Yaml, second, second.WaitUntilDone, second.Describe, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
                config.Add(first);
            });

            Assert.That(first.Failure, Is.Null, first.Failure);
            Assert.That(second.Failure, Is.Null, second.Failure);
            Assert.That(second.SecondAdd,
                        Is.EqualTo("State: publishing on local.dup: second-other is published, or Sen's refusal of its "
                                   + "last add has not reached it yet"),
                        "an add again in the same cycle, before Sen's refusal reached the object");
            Assert.That(first.Refusals, Is.EqualTo(0), "the first to publish the name is not refused");
            Assert.That(second.Refusals, Is.EqualTo(1), "once for the batch");
            Assert.That(second.Reason, Is.EqualTo(PublicationRefusalReason.DuplicateName));
            Assert.That(second.Refused, Is.EqualTo(2), "the whole batch");
            Assert.That(second.Hooks, Is.EqualTo("dup 0/0, other 1/1"),
                        "the one Sen took was taken back; dup, which it refused, ran no hook");
            Assert.That(second.CyclesBetween, Is.EqualTo(0), "given after the add returned and before the next cycle");
            Assert.That(second.AfterLetGo, Does.StartWith("ObjectDisposedException: "),
                        "let go in the callback, gone after it");
        }
    }

    // A drone that counts its lifecycle hooks; it takes off when asked.
    internal sealed class Plain : PlainDrone
    {
        internal Plain(string name)
            : base(name, "plain")
        {
        }

        internal int Registrations { get; private set; }

        internal int Unregistrations { get; private set; }

        protected override bool TakeOffImpl(TimeStamp at)
        {
            return true;
        }

        protected override void Registered(RunContext context)
        {
            Registrations++;
        }

        protected override void Unregistered(RunContext context)
        {
            Unregistrations++;
        }
    }

    // Publishes "dup" and one other drone, counting Sen's refusals: as its run starts when namesakesFirst is 0, else
    // once that many drones named "dup" show on the bus, so Sen already holds the name it refuses.
    internal sealed class NamePublisher : TestComponent
    {
        // Cycles after the add before the test ends: the callback comes before the next cycle, so these only bound the
        // check that it is not called a second time.
        private const int SettleCycles = 10;
        private const string Namesake = "dup";

        private readonly int namesakesFirst_;
        private Source air_;
        private Drone.Subscription onTheBus_;
        private int cycles_;
        private int addedAtCycle_ = -1;
        private int refusedAtCycle_ = -1;
        private int refusals_;
        private int refused_;
        private int cyclesBetween_ = -1;
        private PublicationRefusalReason reason_;
        private NativeObject[] batch_;
        private volatile string afterLetGo_;
        private volatile string secondAdd_;
        private volatile string hooks_;

        internal NamePublisher(string name, int namesakesFirst, ComponentOptions options)
            : base(name, options)
        {
            namesakesFirst_ = namesakesFirst;
        }

        internal int Refusals
        {
            get { return Volatile.Read(ref refusals_); }
        }

        internal int Refused
        {
            get { return Volatile.Read(ref refused_); }
        }

        internal int CyclesBetween
        {
            get { return Volatile.Read(ref cyclesBetween_); }
        }

        internal PublicationRefusalReason Reason
        {
            get { return reason_; }
        }

        internal string AfterLetGo
        {
            get { return afterLetGo_; }
        }

        internal string SecondAdd
        {
            get { return secondAdd_; }
        }

        // Each object's Registered and Unregistered as the refusal found them.
        internal string Hooks
        {
            get { return hooks_; }
        }

        internal override string Describe()
        {
            return cycles_ + " cycles, added at " + addedAtCycle_ + ", " + refusals_ + " refusal(s)"
                   + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            air_ = context.Source("local.dup");
            if (namesakesFirst_ == 0)
            {
                Publish();
            }
            else
            {
                onTheBus_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM local.dup");
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            cycles_++;
            if (addedAtCycle_ < 0 && onTheBus_ != null && Namesakes() >= namesakesFirst_)
            {
                Publish();
            }
            if (refusedAtCycle_ >= 0 && cycles_ == refusedAtCycle_ + 1)
            {
                Plain dup = (Plain)batch_[0];
                afterLetGo_ = Outcomes.Of(() => { _ = dup.Model; }, "live");
            }
            if (addedAtCycle_ >= 0 && cycles_ >= addedAtCycle_ + SettleCycles)
            {
                Done();
            }
        }

        protected override void OnRunEnded()
        {
            onTheBus_?.Dispose();
        }

        private int Namesakes()
        {
            int count = 0;
            foreach (Drone drone in onTheBus_.Objects)
            {
                if (drone.Name == Namesake)
                {
                    count++;
                }
            }
            return count;
        }

        private void Publish()
        {
            try
            {
                addedAtCycle_ = cycles_;
                batch_ = new NativeObject[] { new Plain(Namesake), new Plain(Name + "-other") };
                air_.Add(batch_, refusal =>
                {
                    Interlocked.Increment(ref refusals_);
                    refusedAtCycle_ = cycles_;
                    reason_ = refusal.Reason;
                    Volatile.Write(ref refused_, refusal.Objects.Count);
                    Volatile.Write(ref cyclesBetween_, cycles_ - addedAtCycle_);
                    Plain dup = (Plain)batch_[0];
                    Plain other = (Plain)batch_[1];
                    hooks_ = "dup " + dup.Registrations + "/" + dup.Unregistrations + ", other " + other.Registrations
                             + "/" + other.Unregistrations;
                    foreach (NativeObject obj in refusal.Objects)
                    {
                        obj.Dispose();
                    }
                });
                secondAdd_ = Outcomes.Of(() => air_.Add(batch_[1]), "accepted");
            }
            catch (Exception e)
            {
                Fail("the add threw: " + e);
            }
        }
    }
}
