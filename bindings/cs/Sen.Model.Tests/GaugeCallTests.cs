// === GaugeCallTests.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Hosting;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // A call from the generated handle whose argument its type refuses, a depth outside its range: refused at the call
    // with Sen's text, as a stage is, the body never run and nothing handed out; the same call in range is answered.
    // And the owner's raise of the same value, refused the same way.
    [TestFixture]
    public sealed class GaugeCallTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_gauge\n";

        // A call whose depth is outside its range throws Refused with Sen's text before anything is handed out or any
        // body runs, and the same call inside the range is answered.
        [Test]
        [Timeout(120000)]
        public void AnArgumentOutsideItsRangeIsRefusedAtTheCallWithSensText()
        {
            GaugeOwner owner = new GaugeOwner("owner");
            GaugeCaller caller = new GaugeCaller("caller");
            KernelRun.Run(Yaml, caller, caller.WaitUntilDone, () => caller.Describe() + "; " + owner.Describe(),
                          config =>
                          {
                              config.Link<Hosting.Package>();
                              config.Add(owner);
                          });

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(caller.Failure, Is.Null, caller.Failure);
            Assert.That(caller.RefusedWith, Is.Not.Null, "the call outside the range was not refused");
            Assert.That(caller.RefusedWith.Kind, Is.EqualTo(SenErrorKind.Refused), caller.RefusedWith.ToString());
            Assert.That(caller.RefusedWith.Message, Is.EqualTo("99.000000 is out of the range [0.000000, 50.000000]"),
                        "Sen's text, as a stage outside the range gives it");
            Assert.That(caller.HandlesAfterRefusal, Is.EqualTo(caller.HandlesBeforeRefusal),
                        "a refused call leaves the runtime's live handles as they were: nothing handed out or freed");
            Assert.That(caller.InRange, Is.EqualTo("answered 25"), "the same call inside the range");
            Assert.That(owner.Sounded, Is.EqualTo(1), "bodies run: the refused call's never");
        }

        // The owner's raise of sounded with a depth outside its range is refused with Sen's text, and the same raise
        // inside the range is accepted.
        [Test]
        [Timeout(120000)]
        public void ARaiseOutsideItsRangeIsRefusedWithSensText()
        {
            GaugeOwner owner = new GaugeOwner("owner", true);
            KernelRun.Run(Yaml, owner, owner.WaitUntilDone, owner.Describe, config => config.Link<Hosting.Package>());

            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(owner.RaisedOutside, Is.EqualTo("Refused: 99.000000 is out of the range [0.000000, 50.000000]"),
                        "a depth outside its range, refused with Sen's text, as a stage and a call are");
            Assert.That(owner.RaisedInside, Is.EqualTo("accepted"), "the same raise inside the range");
        }
    }

    // A gauge that counts the soundings its body answers and raises sounded when told to.
    internal sealed class SoundedGauge : Gauge.Base
    {
        private int sounded_;

        internal SoundedGauge(string name)
            : base(name)
        {
        }

        internal int Soundings
        {
            get { return Volatile.Read(ref sounded_); }
        }

        internal void RaiseSounded(double depth)
        {
            Sounded(new Depth(depth));
        }

        protected override double SoundImpl(Depth to)
        {
            Interlocked.Increment(ref sounded_);
            return to.Value * 2.0;
        }
    }

    // Publishes one gauge and leaves it to the caller; or, raising, raises sounded on it outside its depth's range and
    // inside, once it is published, and is then done.
    internal sealed class GaugeOwner : TestComponent
    {
        // The gauge, added as the run starts, is published by the second cycle; a raise before that is refused.
        private const int RaiseAtCycle = 2;

        private readonly bool raising_;
        private SoundedGauge gauge_;
        private int cycles_;
        private volatile string raisedOutside_;
        private volatile string raisedInside_;

        internal GaugeOwner(string name, bool raising = false)
            : base(name, 3U)
        {
            raising_ = raising;
        }

        internal string RaisedOutside
        {
            get { return raisedOutside_; }
        }

        internal string RaisedInside
        {
            get { return raisedInside_; }
        }

        internal int Sounded
        {
            get { return gauge_ == null ? -1 : gauge_.Soundings; }
        }

        internal override string Describe()
        {
            return "owner: " + (gauge_ == null ? "no gauge" : Sounded + " sounded")
                   + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            try
            {
                gauge_ = new SoundedGauge("g-1");
                context.Source("local.sea").Add(gauge_);
            }
            catch (Exception e)
            {
                Fail("publishing threw: " + e);
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (!raising_ || IsDone || ++cycles_ < RaiseAtCycle)
            {
                return;
            }
            raisedOutside_ = Outcomes.Of(() => gauge_.RaiseSounded(99.0), "accepted");
            raisedInside_ = Outcomes.Of(() => gauge_.RaiseSounded(12.5), "accepted");
            Done();
        }
    }

    // Once it sees the gauge, calls it outside the range, counting the runtime's live handles around the refusal, then
    // inside.
    internal sealed class GaugeCaller : TestComponent
    {
        private Gauge.Subscription gauges_;
        private Task<double> inRange_;
        private int handlesBefore_;
        private int handlesAfter_;
        private volatile SenException refusal_;
        private volatile string inRangeText_;

        internal GaugeCaller(string name)
            : base(name, 4U)
        {
        }

        internal SenException RefusedWith
        {
            get { return refusal_; }
        }

        internal int HandlesBeforeRefusal
        {
            get { return Volatile.Read(ref handlesBefore_); }
        }

        internal int HandlesAfterRefusal
        {
            get { return Volatile.Read(ref handlesAfter_); }
        }

        internal string InRange
        {
            get { return inRangeText_; }
        }

        internal override string Describe()
        {
            return "caller: refused " + (refusal_ == null ? "nothing" : refusal_.Kind.ToString()) + ", in range "
                   + (inRangeText_ ?? "pending") + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            gauges_ = Gauge.Subscribe(context, "SELECT hosting.Gauge FROM local.sea");
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                if (IsDone)
                {
                    return;
                }
                if (inRange_ == null)
                {
                    if (gauges_.Count == 1)
                    {
                        Call(gauges_.Objects[0]);
                    }
                    return;
                }
                if (inRange_.IsCompleted)
                {
                    inRangeText_ = inRange_.Status == TaskStatus.RanToCompletion
                                     ? "answered " + inRange_.Result
                                     : inRange_.Status + ": " + inRange_.Exception;
                    Done();
                }
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }

        protected override void OnRunEnded()
        {
            gauges_?.Dispose();
        }

        private void Call(Gauge gauge)
        {
            Volatile.Write(ref handlesBefore_, Handles.Live);
            try
            {
                gauge.SoundAsync(new Depth(99.0), TestOptions.CallDeadline);
            }
            catch (SenException e)
            {
                refusal_ = e;
            }
            Volatile.Write(ref handlesAfter_, Handles.Live);
            inRange_ = gauge.SoundAsync(new Depth(12.5), TestOptions.CallDeadline);
        }
    }
}
