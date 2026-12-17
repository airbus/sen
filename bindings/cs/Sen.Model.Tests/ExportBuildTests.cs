// === ExportBuildTests.cs =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Airfield;
using Sen.Interop;

namespace Sen.Model.Tests
{
    // C# classes exported at Link and built by a pipeline from its YAML objects entries, as C++ classes exported from
    // a package are, and the exports Sen refuses. Exports are the process's; each test exports again, which replaces
    // the factories.
    [TestFixture]
    public sealed class ExportBuildTests
    {
        // An object on no bus that the pipeline published would have registered within these cycles of the idle
        // component, so they bound the check that it never was.
        private const int CyclesForARegistrationToShow = 20;

        [SetUp]
        public void ForgetTheLastBuiltDrone()
        {
            ExportedDrone.Reset();
        }

        // Two implementations of one class, each built from its entry, are read and called from a C# component over the
        // bus: the statics and an initial value come from the YAML, the hooks run on the pipeline's thread, an event is
        // raised, and the C library refuses a release and a failure off a hook.
        [Test]
        [Timeout(120000)]
        public void TwoDronesBuiltFromYamlAreReadAndCalledFromAComponent()
        {
            using (KernelConfig first = KernelConfig.FromYamlString("kernel:\n  appName: sen_cs_exports_made\n"))
            {
                // The exports' own handles are the process's, so they are counted before the run.
                ExportAirfield(first, "first");
            }
            int handlesBefore = Handles.Live;
            Counts counts = default(Counts);
            BuiltDroneReader reader = new BuiltDroneReader("reader", "sim.exports", 2);
            string yaml = ExportYaml.Pipeline(
                ExportYaml.DroneEntry("sim.exports", "airfield.ExportedDrone", "built1", "model-one", true)
                + ExportYaml.DroneEntry("sim.exports", "airfield.OtherDrone", "built2", "model-two", false));
            KernelRun.Run(yaml, reader, reader.WaitUntilDone, reader.Describe,
                          config => ExportAirfield(config, "two drones"), kernel => counts = kernel.ReadCounts());

            Assert.That(reader.Failure, Is.Null, reader.Describe());
            Assert.That(counts.HeldUsers, Is.EqualTo(0UL), "the C# side of each built object ends with it");
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL), "the built object's handle, freed with its host");
            Assert.That(Handles.Live, Is.EqualTo(handlesBefore), "handles to the built objects after the run");
            Assert.That(reader.Described, Is.EquivalentTo(new[] { "seen exported model-one", "seen other model-two" }));
            Assert.That(reader.Autopilots, Is.EquivalentTo(new[] { "built1 True", "built2 False" }));
            Assert.That(reader.Arrived, Is.EqualTo("built1 at runway"), reader.Describe());
            Assert.That(reader.OtherTakeOff, Does.Contain("other drones stay parked"),
                        "a body's failure reaches the caller");

            ExportedDrone built = ExportedDrone.Last;
            Assert.That(built, Is.Not.Null);
            Assert.That(built.Built, Is.EqualTo("built1 model-one 1/3/7 11.12.13"));
            Assert.That(built.Tag, Is.EqualTo("two drones"),
                        "the factory of the run's own Export, which replaced the first");
            Assert.That(built.RegisteredOn, Is.Not.EqualTo(0));
            Assert.That(built.RegisteredOn, Is.Not.EqualTo(built.BuiltOn), "the factory runs on the kernel's thread");
            Assert.That(built.UpdatedOn, Is.EqualTo(built.RegisteredOn), "the hooks run on the pipeline's thread");
            Assert.That(built.UpdateTime.NanosecondsSinceEpoch, Is.GreaterThan(0L));
            Assert.That(built.Refusals, Is.EqualTo("release Unsupported, failure State"),
                        "the C library's refusals on a built object: its release, a failure off a hook");
        }

        // The C library refuses a build outside an export's make, and an export that names a class of another package,
        // a name with a dot, an unknown class or an abstract one.
        [Test]
        public void TheCLibraryRefusesABuildOutsideAMakeAndAnExportOfTheWrongClass()
        {
            using (KernelConfig config = KernelConfig.FromYamlString("kernel:\n  appName: sen_cs_export_make\n"))
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
                config.Link<Hosting.Package>();
                NativeApi api = NativeApi.Get();
                ExportMakeFn never = (user, name, ctor, length) => Status.Internal;
                IntPtr make = Marshal.GetFunctionPointerForDelegate(never);
                Assert.That(Export(api, Airfield.Drone.Meta.ClassId, "airfield", "Has.Dot", make),
                            Is.EqualTo(Status.InvalidArgument));
                Assert.That(Export(api, Airfield.Drone.Meta.ClassId, "hosting", "Elsewhere", make),
                            Is.EqualTo(Status.InvalidArgument));
                Assert.That(Export(api, 0x1234567U, "airfield", "Nobody", make), Is.EqualTo(Status.NotFound));
                Assert.That(Export(api, Hosting.Squadron.Meta.ClassId, "hosting", "Abstract", make),
                            Is.EqualTo(Status.Unsupported));
                GC.KeepAlive(never);

                ImplTable table = default(ImplTable);
                table.Size = (uint)Marshal.SizeOf(typeof(ImplTable));
                IntPtr owned;
                Status outside = api.OwnedTakeExported(Airfield.Drone.Meta.ClassId, Memory.NulTerminatedUtf8("loose"),
                                                       new byte[0], UIntPtr.Zero, ref table, out owned);
                Assert.That(outside, Is.EqualTo(Status.State));
                Assert.That(api.LastError(), Does.Contain("inside its export's make"));
            }
        }

        // An object on no bus is never published: the pipeline's unload destroys it, and its C# side ends then.
        [Test]
        [Timeout(120000)]
        public void ABuiltObjectOnNoBusEndsAtThePipelinesUnload()
        {
            Counts counts = default(Counts);
            Idle idle = new Idle("idle", CyclesForARegistrationToShow);
            string entry = ExportYaml.DroneEntry("sim.unused", "airfield.ExportedDrone", "unpublished", "model-u",
                                                 false)
                                     .Replace("        bus: sim.unused\n", string.Empty);
            KernelRun.Run(ExportYaml.Pipeline(entry), idle, idle.WaitUntilDone, idle.Describe, ExportAirfield,
                          kernel => counts = kernel.ReadCounts());

            Assert.That(ExportedDrone.Last, Is.Not.Null, "the factory ran");
            Assert.That(ExportedDrone.Last.RegisteredOn, Is.EqualTo(0), "never published, so never registered");
            Assert.That(counts.HeldUsers, Is.EqualTo(0UL),
                        "its C# side ended with the object, at the pipeline's unload");
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL), "the built object's handle, freed with its host");
        }

        // A second Export of a class replaces its factory; an export is refused when another C# class took the name,
        // when it is named like a class the package carries, or when it is made on a package that was not linked.
        [Test]
        public void AnExportIsRefusedWhenTakenNamedLikeThePackagesOwnClassOrMadeOffALink()
        {
            using (KernelConfig config = KernelConfig.FromYamlString("kernel:\n  appName: sen_cs_export_refusals\n"))
            {
                Airfield.Package package = config.Link<Airfield.Package>();
                ExportAirfield(package);

                Assert.DoesNotThrow(
                    () => package.Drone.Export<ExportedDrone>(
                        (name, statics) => new ExportedDrone(name, statics, "again")),
                    "a second Export of a class replaces its factory");

                SenException taken = Assert.Throws<SenException>(
                    () => package.Drone.Export<Elsewhere.ExportedDrone>(
                        (name, statics) => new Elsewhere.ExportedDrone(name, statics)));
                Assert.That(taken.Kind, Is.EqualTo(SenErrorKind.Refused));
                Assert.That(taken.Message, Does.Contain(
                                "airfield.ExportedDrone: it is exported already as Sen.Model.Tests.ExportedDrone"));

                SenException carried = Assert.Throws<SenException>(
                    () => package.Drone.Export<DroneImpl>((name, statics) => new DroneImpl(name, statics)));
                Assert.That(carried.Kind, Is.EqualTo(SenErrorKind.Refused));
                Assert.That(carried.Message,
                            Does.Contain("airfield.DroneImpl is a type the linked package airfield carries"));

                SenException unlinked = Assert.Throws<SenException>(
                    () => new Airfield.Package().Drone.Export<OtherDrone>(
                        (name, statics) => new OtherDrone(name, statics)));
                Assert.That(unlinked.Kind, Is.EqualTo(SenErrorKind.State));
                Assert.That(unlinked.Message, Does.Contain("call Export on the package that config.Link<"));
            }
        }

        // A factory that throws fails the pipeline's start, as a C++ maker's throw does: the kernel's start fails with
        // its text, and the process goes on.
        [Test]
        [Timeout(120000)]
        public void AFactoryThatThrowsFailsTheKernelsStartWithItsText()
        {
            string yaml = ExportYaml.Pipeline(
                ExportYaml.DroneEntry("sim.failing", "airfield.FailingDrone", "failing", "model-f", false));
            using (KernelConfig config = KernelConfig.FromYamlString(yaml))
            {
                ExportAirfield(config);
                config.Add(new Idle("idle", 0));
                using (Kernel kernel = Kernel.Create(config))
                {
                    SenException failed = Assert.Throws<SenException>(kernel.Start);
                    Assert.That(failed.Message,
                                Does.Contain("building 'failing' as airfield.FailingDrone: "
                                             + "InvalidOperationException: no failing drone"));
                }
            }
        }

        private static Status Export(NativeApi api, uint classId, string package, string className, IntPtr make)
        {
            return api.ExportClass(classId, Memory.NulTerminatedUtf8(package), Memory.NulTerminatedUtf8(className),
                                   make, IntPtr.Zero);
        }

        private static void ExportAirfield(KernelConfig config)
        {
            ExportAirfield(config, "default");
        }

        private static void ExportAirfield(KernelConfig config, string tag)
        {
            config.Link<Airfield.Fom.Package>();
            ExportAirfield(config.Link<Airfield.Package>(), tag);
        }

        private static void ExportAirfield(Airfield.Package package, string tag = "default")
        {
            package.Drone.Export<ExportedDrone>((name, statics) => new ExportedDrone(name, statics, tag))
                   .Drone.Export<OtherDrone>((name, statics) => new OtherDrone(name, statics))
                   .Drone.Export<FailingDrone>(
                       (name, statics) => throw new InvalidOperationException("no failing drone"));
        }
    }

    // A drone built for an entry: what it was built with, and the threads its factory and hooks ran on.
    internal sealed class ExportedDrone : PlainDrone
    {
        private static ExportedDrone last_;

        internal ExportedDrone(string name, Drone.Statics statics, string tag)
            : base(name, statics)
        {
            Tag = tag;
            Built = name + " " + statics.Model + " " + statics.EntityType.EntityKind + "/"
                    + statics.EntityType.CountryCode + "/" + statics.EntityType.Extra + " "
                    + statics.EntityIdentifier.FederateIdentifier.SiteID + "."
                    + statics.EntityIdentifier.FederateIdentifier.ApplicationID + "."
                    + statics.EntityIdentifier.EntityNumber;
            BuiltOn = Environment.CurrentManagedThreadId;
            Volatile.Write(ref last_, this);
        }

        internal static ExportedDrone Last
        {
            get { return Volatile.Read(ref last_); }
        }

        internal string Built { get; }

        internal string Tag { get; }

        internal int BuiltOn { get; }

        internal int RegisteredOn { get; private set; }

        internal int UpdatedOn { get; private set; }

        internal TimeStamp UpdateTime { get; private set; }

        internal string Refusals { get; private set; }

        internal static void Reset()
        {
            Volatile.Write(ref last_, null);
        }

        protected override void Registered(RunContext context)
        {
            RegisteredOn = Environment.CurrentManagedThreadId;
            Refusals = "release " + Owner.NativeApi.OwnedRelease(NativeHandle);
        }

        protected override void Update(RunContext context)
        {
            UpdatedOn = Environment.CurrentManagedThreadId;
            UpdateTime = context.Time;
        }

        protected override string DescribeImpl(string prefix, bool @fixed)
        {
            Refusals += ", failure "
                        + Owner.NativeApi.OwnedFailHook(NativeHandle, Memory.NulTerminatedUtf8("off a hook"));
            return prefix + "exported " + Model;
        }

        protected override bool TakeOffImpl(TimeStamp at)
        {
            Arrived("runway", at, Emit.OnCommit);
            return true;
        }
    }

    // A second implementation of the same class, whose take-off body throws.
    internal sealed class OtherDrone : PlainDrone
    {
        internal OtherDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
        }

        protected override string DescribeImpl(string prefix, bool @fixed)
        {
            return prefix + "other " + Model;
        }

        protected override bool TakeOffImpl(TimeStamp at)
        {
            throw new InvalidOperationException("other drones stay parked");
        }
    }

    // Never built: its factory throws.
    internal sealed class FailingDrone : PlainDrone
    {
        private FailingDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
        }
    }

    // Named like the class the airfield package exports from C++.
    internal sealed class DroneImpl : PlainDrone
    {
        internal DroneImpl(string name, Drone.Statics statics)
            : base(name, statics)
        {
        }
    }

    // Reads the drones a pipeline built: their statics, an initial value, a call to each, an event.
    internal sealed class BuiltDroneReader : TestComponent
    {
        private readonly string bus_;
        private readonly int expected_;
        private readonly List<Task<string>> described_ = new List<Task<string>>();
        private readonly List<string> autopilots_ = new List<string>();
        private Drone.Subscription drones_;
        private volatile int seenCount_;
        private Task<bool> tookOff_;
        private Task<bool> otherTookOff_;
        private IDisposable arrivals_;
        private volatile string arrived_;
        private string[] answers_;

        internal BuiltDroneReader(string name, string bus, int expected)
            : base(name, 4U)
        {
            bus_ = bus;
            expected_ = expected;
        }

        internal string[] Described
        {
            get { return Volatile.Read(ref answers_) ?? new string[0]; }
        }

        internal string[] Autopilots
        {
            get
            {
                lock (autopilots_)
                {
                    return autopilots_.ToArray();
                }
            }
        }

        internal string Arrived
        {
            get { return arrived_; }
        }

        // How the other drone's take-off, whose body throws, ended for the caller.
        internal string OtherTakeOff
        {
            get
            {
                Task<bool> call = otherTookOff_;
                return call == null || !call.IsCompleted ? "not ended" : Outcomes.Of(call);
            }
        }

        internal override string Describe()
        {
            return "reader saw " + seenCount_ + " of " + expected_ + ", described " + string.Join(", ", Described)
                   + ", arrived " + arrived_ + (Failure == null ? string.Empty : ", " + Failure);
        }

        protected override void OnRunStarting(RunContext context)
        {
            drones_ = Drone.Subscribe(context, "SELECT airfield.Drone FROM " + bus_);
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                seenCount_ = drones_.Count;
                if (seenCount_ < expected_)
                {
                    return;
                }
                if (described_.Count == 0)
                {
                    CallEach(cycle);
                    return;
                }
                if (Volatile.Read(ref answers_) == null && described_.TrueForAll(task => task.IsCompleted))
                {
                    List<string> answers = new List<string>();
                    foreach (Task<string> answer in described_)
                    {
                        answers.Add(answer.Status == TaskStatus.RanToCompletion ? answer.Result
                                                                                : "failed: " + answer.Exception);
                    }
                    Volatile.Write(ref answers_, answers.ToArray());
                }
                if (Volatile.Read(ref answers_) != null && tookOff_ != null && tookOff_.IsCompleted && arrived_ != null
                    && otherTookOff_ != null && otherTookOff_.IsCompleted)
                {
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
            arrivals_?.Dispose();
        }

        // Describes every drone and reads its autopilot; takes off built1, whose arrival it watches, and the other.
        private void CallEach(Cycle cycle)
        {
            foreach (Drone drone in drones_.Objects)
            {
                described_.Add(drone.DescribeAsync("seen ", false, TestOptions.CallDeadline));
                lock (autopilots_)
                {
                    autopilots_.Add(drone.Name + " " + drone.Autopilot);
                }
                if (drone.Name == "built1")
                {
                    arrivals_ = drone.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) =>
                    {
                        arrived_ = "built1 at " + args.Waypoint;
                    });
                    tookOff_ = drone.TakeOffAsync(cycle.Time, TestOptions.CallDeadline);
                }
                else
                {
                    otherTookOff_ = drone.TakeOffAsync(cycle.Time, TestOptions.CallDeadline);
                }
            }
        }
    }
}

namespace Sen.Model.Tests.Elsewhere
{
    // Named like Sen.Model.Tests.ExportedDrone, so its export takes the same name.
    internal sealed class ExportedDrone : PlainDrone
    {
        internal ExportedDrone(string name, Drone.Statics statics)
            : base(name, statics)
        {
        }
    }
}
