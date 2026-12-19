// === OwnerHookTests.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Airfield;
using Rpr;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // An owner's PreDrain and PreCommit, which Sen calls only on an object that asks for them, asked for by overriding
    // either; and an object built where no component's hook runs, which has no owner and is refused.
    [TestFixture]
    public sealed class OwnerHookTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_owner_hooks\n";

        // A class asks Sen for PreDrain or PreCommit only by overriding it, itself or through a parent.
        [Test]
        public void PreDrainAndPreCommitAreAskedForOnlyByAnOverride()
        {
            Assert.That(OwnedHooks.DrainHooksOf(typeof(PlainDrone)), Is.EqualTo(new[] { false, false }), "neither");
            Assert.That(OwnedHooks.DrainHooksOf(typeof(DrainOnly)), Is.EqualTo(new[] { true, false }), "PreDrain");
            Assert.That(OwnedHooks.DrainHooksOf(typeof(CommitOnly)), Is.EqualTo(new[] { false, true }), "PreCommit");
            Assert.That(OwnedHooks.DrainHooksOf(typeof(DrainThenCommit)), Is.EqualTo(new[] { true, true }),
                        "PreDrain from a parent, PreCommit from the class");
        }

        // An overridden PreDrain and PreCommit run every cycle in Sen's order: every PreDrain, the drain, every Update,
        // the component's cycle, every PreCommit, then the commit (libs/kernel/src/runner.h, Runner::exec and
        // Runner::drainInputs).
        [Test]
        [Timeout(120000)]
        public void AnOverriddenPreDrainAndPreCommitRunInSensOrderEveryCycle()
        {
            OrderedOwner owner = new OrderedOwner("ordered");
            KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
            });

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(owner.Trace, Does.StartWith("DUKCDUKCDUKC"), "D PreDrain, U Update, K the cycle, C PreCommit");
        }

        // An object built where no component's hook runs, before the run or on a pool thread during it, is refused
        // and holds nothing; one built in its component's cycle is not.
        [Test]
        [Timeout(120000)]
        public void AnObjectBuiltOutsideItsComponentsHooksIsRefused()
        {
            int handlesBefore = Handles.Live;
            SenException refused = Assert.Throws<SenException>(() => new PlainDrone("off", "plain"));
            Assert.That(refused.Kind, Is.EqualTo(SenErrorKind.State));
            Assert.That(refused.Message,
                        Is.EqualTo("an object is built inside one of its component's hooks, on its thread"));
            Assert.That(Handles.Live, Is.EqualTo(handlesBefore), "nothing held for the refused object");

            OffHookBuilder builder = new OffHookBuilder("builder");
            KernelRun.Run(Yaml, builder, builder.WaitUntilDone, builder.Describe, config =>
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
            });
            Assert.That(builder.OnAPoolThread,
                        Is.EqualTo("State: an object is built inside one of its component's hooks, on its thread"),
                        "a pool thread while the component runs");
            Assert.That(builder.InItsCycle, Is.EqualTo("built"), "the component's own cycle, for contrast");
        }
    }

    internal abstract class DrainOnly : Drone.Base
    {
        protected DrainOnly(string name)
            : base(name, default(EntityTypeStruct), default(EntityIdentifierStruct), default(EntityTypeStruct), "drain")
        {
        }

        protected override void PreDrain()
        {
        }
    }

    internal abstract class CommitOnly : Drone.Base
    {
        protected CommitOnly(string name)
            : base(name, default(EntityTypeStruct), default(EntityIdentifierStruct), default(EntityTypeStruct),
                   "commit")
        {
        }

        protected override void PreCommit()
        {
        }
    }

    internal abstract class DrainThenCommit : DrainOnly
    {
        protected DrainThenCommit(string name)
            : base(name)
        {
        }

        protected override void PreCommit()
        {
        }
    }

    // Writes its hooks into its owner's trace, on the owner's thread.
    internal sealed class Ordered : PlainDrone
    {
        private readonly StringBuilder trace_;

        internal Ordered(string name, StringBuilder trace)
            : base(name, "ordered")
        {
            trace_ = trace;
        }

        protected override void PreDrain()
        {
            trace_.Append('D');
        }

        protected override void Update(RunContext context)
        {
            trace_.Append('U');
        }

        protected override void PreCommit()
        {
            trace_.Append('C');
        }
    }

    // Publishes one Ordered as its run starts and marks its own cycles in the same trace.
    internal sealed class OrderedOwner : TestComponent
    {
        private const int Cycles = 6;

        private readonly StringBuilder trace_ = new StringBuilder();
        private Source air_;
        private int cycles_;
        private volatile string traceText_;

        internal OrderedOwner(string name)
            : base(name, 3U)
        {
        }

        // Copied on the component's thread at the cycle that finishes, so the test reads no builder still written.
        internal string Trace { get { return traceText_; } }

        internal override string Describe()
        {
            return Volatile.Read(ref cycles_) + " cycles" + (Failure == null ? string.Empty : ", failed: " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                air_ = context.Source("local.ordered");
                air_.Add(new Ordered("o-1", trace_));
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            trace_.Append('K');
            Volatile.Write(ref cycles_, cycles_ + 1);
            if (cycles_ == Cycles)
            {
                traceText_ = trace_.ToString();
                Done();
            }
        }
    }

    // Builds a drone on a pool thread while it runs, and one in its own cycle.
    internal sealed class OffHookBuilder : TestComponent
    {
        private int cycles_;
        private volatile string onAPoolThread_;
        private volatile string inItsCycle_;

        internal OffHookBuilder(string name)
            : base(name, 3U)
        {
        }

        internal string OnAPoolThread { get { return onAPoolThread_; } }

        internal string InItsCycle { get { return inItsCycle_; } }

        internal override string Describe()
        {
            return Volatile.Read(ref cycles_) + " cycles, on a pool thread " + onAPoolThread_ + ", in its cycle "
                   + inItsCycle_;
        }

        // The second cycle, so the first is over and the run is live.
        protected override void OnCycle(Cycle cycle)
        {
            Volatile.Write(ref cycles_, cycles_ + 1);
            if (cycles_ != 2)
            {
                return;
            }
            onAPoolThread_ = Task.Run(() => Build("pool")).Result;
            inItsCycle_ = Build("own");
            Done();
        }

        private static string Build(string name)
        {
            return Outcomes.Of(() => new PlainDrone(name, "plain").Dispose(), "built");
        }
    }
}
