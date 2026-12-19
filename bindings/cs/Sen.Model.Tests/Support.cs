// === Support.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Airfield;
using Hosting;
using Rpr;
using Sen.Impl;
using Sen.Interop;
using Sen.Util;

namespace Sen.Model.Tests
{
    // What a test's component or object writes down, in order, from its own thread, and the event its test waits on.
    // Bounded, so a run of many cycles cannot grow it without end; what comes past the bound is counted, and Describe
    // says so.
    internal sealed class Notes
    {
        private const int Most = 2000;

        private readonly object lock_ = new object();
        private readonly List<string> seen_ = new List<string>();
        private readonly ManualResetEventSlim done_ = new ManualResetEventSlim(false);
        private int pastTheBound_;

        internal string[] Seen
        {
            get
            {
                lock (lock_)
                {
                    return seen_.ToArray();
                }
            }
        }

        internal bool IsDone
        {
            get { return done_.IsSet; }
        }

        internal void Note(string what)
        {
            lock (lock_)
            {
                if (seen_.Count < Most)
                {
                    seen_.Add(what);
                }
                else
                {
                    pastTheBound_++;
                }
            }
        }

        internal void Done()
        {
            done_.Set();
        }

        internal bool WaitUntilDone(TimeSpan patience)
        {
            return done_.Wait(patience);
        }

        internal void Reset()
        {
            lock (lock_)
            {
                seen_.Clear();
                pastTheBound_ = 0;
            }
            done_.Reset();
        }

        internal string Describe()
        {
            lock (lock_)
            {
                return string.Join(" | ", seen_)
                       + (pastTheBound_ == 0 ? string.Empty : " | and " + pastTheBound_ + " more past the bound");
            }
        }
    }

    // A component a test runs: it keeps the first failure it saw and sets the event its test waits on, on a failure
    // or when it is done.
    internal abstract class TestComponent : Component
    {
        private readonly ManualResetEventSlim done_ = new ManualResetEventSlim(false);
        private string failure_;

        protected TestComponent(string name, uint group)
            : base(name, TestOptions.Group(group))
        {
        }

        protected TestComponent(string name, ComponentOptions options)
            : base(name, options)
        {
        }

        // The first failure, or null.
        internal string Failure
        {
            get { return Volatile.Read(ref failure_); }
        }

        internal bool IsDone
        {
            get { return done_.IsSet; }
        }

        internal bool WaitUntilDone(TimeSpan patience)
        {
            return done_.Wait(patience);
        }

        // How far the component got, for the message of a failed wait.
        internal abstract string Describe();

        protected void Done()
        {
            done_.Set();
        }

        protected void Fail(string what)
        {
            Interlocked.CompareExchange(ref failure_, what, null);
            done_.Set();
        }
    }

    // A component that counts its cycles to a number, so a test can wait for the start-up to be over.
    internal sealed class Idle : TestComponent
    {
        private readonly int cycles_;
        private int count_;

        internal Idle(string name, int cycles)
            : base(name, 4U)
        {
            cycles_ = cycles;
        }

        internal override string Describe()
        {
            return "idle for " + Volatile.Read(ref count_) + " of " + cycles_ + " cycles";
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (Interlocked.Increment(ref count_) >= cycles_)
            {
                Done();
            }
        }
    }

    // The options of the tests' components: the group given, at 100 Hz.
    internal static class TestOptions
    {
        internal static readonly Duration CycleTime = new Duration(10000000L);

        // The bound of a call a test makes, long against a cycle so only a lost answer reaches it.
        internal static readonly Deadline CallDeadline = Deadline.Of(Duration.FromSeconds(5.0));

        internal static ComponentOptions Group(uint group)
        {
            return new ComponentOptions { Group = group, CycleTime = CycleTime };
        }
    }

    // How the tests run a kernel: built from YAML with the component under test, stopped and joined within Patience.
    internal static class KernelRun
    {
        internal static readonly TimeSpan Patience = TimeSpan.FromSeconds(60);

        // Runs until waitUntilDone returns, then stops the kernel and expects exit code 0. afterJoin reads the joined
        // kernel before it is disposed. The message for a kernel that did not stop leaves out describe(), which may
        // wait on a lock the kernel's thread holds.
        internal static void Run(string yaml, Component component, Func<TimeSpan, bool> waitUntilDone,
                                 Func<string> describe, Action<KernelConfig> configure = null,
                                 Action<Kernel> afterJoin = null)
        {
            using (KernelConfig config = KernelConfig.FromYamlString(yaml))
            {
                configure?.Invoke(config);
                config.Add(component);
                Kernel kernel = Kernel.Create(config);
                bool stuck = false;
                try
                {
                    kernel.Start();
                    bool finished = waitUntilDone(Patience);
                    kernel.RequestStop(0);
                    int exitCode;
                    stuck = !JoinWithin(kernel, Patience, out exitCode);
                    Assert.That(stuck, Is.False, "the kernel did not stop within " + Patience);
                    Assert.That(exitCode, Is.EqualTo(0), describe());
                    Assert.That(finished, Is.True, "not finished within " + Patience + ": " + describe());
                    afterJoin?.Invoke(kernel);
                }
                finally
                {
                    if (!stuck)
                    {
                        kernel.Dispose();
                    }
                }
            }
        }

        // Runs a kernel that stops by itself, as on a component's failure, and expects that exit code.
        internal static void RunToItsOwnStop(string yaml, Action<KernelConfig> configure, int expectedExitCode,
                                             Func<string> describe, Action<Kernel> afterJoin = null)
        {
            using (KernelConfig config = KernelConfig.FromYamlString(yaml))
            {
                configure(config);
                Kernel kernel = Kernel.Create(config);
                bool stuck = false;
                try
                {
                    kernel.Start();
                    int exitCode;
                    stuck = !JoinWithin(kernel, Patience, out exitCode);
                    Assert.That(stuck, Is.False, "the kernel did not stop within " + Patience);
                    Assert.That(exitCode, Is.EqualTo(expectedExitCode), "the kernel's exit code: " + describe());
                    afterJoin?.Invoke(kernel);
                }
                finally
                {
                    if (!stuck)
                    {
                        kernel.Dispose();
                    }
                }
            }
        }

        // The join carries its own bound, on a thread of its own. A kernel still joining after it is left to that
        // thread and not disposed: disposing would race the join and replace the failure with the release's refusal.
        internal static bool JoinWithin(Kernel kernel, TimeSpan patience, out int exitCode)
        {
            int joined = -1;
            Exception failure = null;
            Thread waiter = new Thread(delegate()
            {
                try
                {
                    joined = kernel.Join();
                }
                catch (Exception caught)
                {
                    failure = caught;
                }
            });
            waiter.IsBackground = true;
            waiter.Start();
            bool stopped = waiter.Join(patience);
            Assert.That(failure, Is.Null, "the join threw: " + failure);
            exitCode = joined;
            return stopped;
        }

        // A path the build tree sets for the tests: a missing one fails the test that needs it.
        internal static string Env(string name)
        {
            string value = Environment.GetEnvironmentVariable(name);
            Assert.That(value, Is.Not.Null.And.Not.Empty, name + " names a built file; the build tree sets it");
            return value;
        }
    }

    // A directory of its own for one test's files, deleted with what it holds.
    internal sealed class TemporaryDirectory : IDisposable
    {
        internal TemporaryDirectory(string prefix)
        {
            Path = System.IO.Path.Combine(System.IO.Path.GetTempPath(), prefix + "-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(Path);
        }

        internal string Path { get; }

        public void Dispose()
        {
            Directory.Delete(Path, true);
        }
    }

    // The harness's C++ fleet in the kernel of the component under test. Every value the fleet stages is a function
    // of the drone and the cycle: x is the sequence, y the producer, z the drone's index, and the orientation and
    // velocity follow from the sequence.
    internal static class CppFleet
    {
        internal const int InWorld = 4;
        internal const int Visible = 2;
        internal const ulong ProducerId = 7UL;
        internal const string VisibleQuery = "SELECT airfield.Drone FROM sim.air WHERE model = \"visible\"";

        // One kernel: the fleet, which also imports the airfield and harness packages, and the component under test.
        internal static void RunBeside(bool staticSpatial, Component component, Func<TimeSpan, bool> waitUntilDone,
                                       Func<string> describe)
        {
            using (TemporaryDirectory output = new TemporaryDirectory("sen-model-tests"))
            {
                KernelRun.Run(Yaml(staticSpatial, output.Path), component, waitUntilDone, describe);
            }
        }

        private static string Yaml(bool staticSpatial, string output)
        {
            string imports = "['" + KernelRun.Env("SEN_TEST_AIRFIELD") + "', '" + KernelRun.Env("SEN_TEST_HARNESS")
                             + "']";
            return "build:\n"
                   + "  - name: fleet\n"
                   + "    group: 3\n"
                   + "    freqHz: 100\n"
                   + "    imports: " + imports + "\n"
                   + "    objects:\n"
                   + "      - class: harness.FleetImpl\n"
                   + "        name: fleet\n"
                   + "        bus: sim.air\n"
                   + "        dronesBus: sim.air\n"
                   + "        producerId: " + ProducerId + "\n"
                   + "        count: " + InWorld + "\n"
                   + "        visible: " + Visible + "\n"
                   + "        netnCount: 0\n"
                   + "        netnVisible: 0\n"
                   + "        staticSpatial: " + (staticSpatial ? "true" : "false") + "\n"
                   + "        output: '" + System.IO.Path.Combine(output, "producer.json") + "'\n";
        }
    }

    // The lines the runtime writes for components while the capture is open, as "logger, Level: text"; disposing it
    // puts the runtime's hook back. Only the lines the filter keeps, when one is given.
    internal sealed class LogCapture : IDisposable
    {
        private readonly List<string> lines_ = new List<string>();
        private readonly Func<string, LogLevel, bool> keep_;

        internal LogCapture(Func<string, LogLevel, bool> keep = null)
        {
            keep_ = keep;
            OwnedHooks.LogWatch = Watch;
        }

        internal string[] Lines
        {
            get
            {
                lock (lines_)
                {
                    return lines_.ToArray();
                }
            }
        }

        internal string Describe()
        {
            return string.Join(" | ", Lines);
        }

        public void Dispose()
        {
            OwnedHooks.LogWatch = null;
        }

        private void Watch(string logger, LogLevel level, string text)
        {
            if (keep_ != null && !keep_(logger, level))
            {
                return;
            }
            lock (lines_)
            {
                lines_.Add(logger + ", " + level + ": " + text);
            }
        }
    }

    // The ids Sen's hash gives members by name, for a call or a read by id through the C library.
    internal static class MemberIds
    {
        internal static uint Property(NativeApi api, string name)
        {
            return Id(api, 1, name);
        }

        internal static uint Method(NativeApi api, string name)
        {
            return Id(api, 2, name);
        }

        internal static uint Event(NativeApi api, string name)
        {
            return Id(api, 3, name);
        }

        // The kinds are sen.h's sen_member_kind.
        private static uint Id(NativeApi api, int kind, string name)
        {
            uint id;
            if (api.MemberId(kind, Memory.NulTerminatedUtf8(name), out id) != Status.Ok)
            {
                throw new InvalidOperationException("no member id for " + name);
            }
            return id;
        }
    }

    // An answer that came back as bytes, read as the type the method returns.
    internal static class Decode
    {
        internal static string Utf8(byte[] bytes)
        {
            WireCursor wire = new WireCursor(bytes, 0, bytes.Length);
            return wire.ReadUtf8().ToString();
        }

        internal static bool Bool(byte[] bytes)
        {
            WireCursor wire = new WireCursor(bytes, 0, bytes.Length);
            return wire.ReadBool();
        }
    }

    // How a call ended, as the tests compare it.
    internal static class Outcomes
    {
        // "answered <value>", or the reason of its CallFailedException and Sen's text.
        internal static string Of(Task<string> ended)
        {
            return ended.Status == TaskStatus.RanToCompletion ? "answered " + ended.Result : Failed(ended);
        }

        // "answered", or the reason of its CallFailedException and Sen's text.
        internal static string Of(Task ended)
        {
            return ended.Status == TaskStatus.RanToCompletion ? "answered" : Failed(ended);
        }

        // done when the action returns, else the kind of its SenException or the type of its exception, and the text.
        internal static string Of(Action act, string done)
        {
            try
            {
                act();
                return done;
            }
            catch (SenException e)
            {
                return e.Kind + ": " + e.Message;
            }
            catch (Exception e)
            {
                return e.GetType().Name + ": " + e.Message;
            }
        }

        private static string Failed(Task ended)
        {
            CallFailedException failed = ended.Exception?.InnerException as CallFailedException;
            return failed == null ? ended.Status + ": " + ended.Exception : failed.Reason + ": " + failed.Message;
        }
    }

    // A drone whose methods answer plainly, for the tests that need a drone and not its method bodies.
    internal class PlainDrone : Drone.Base
    {
        internal PlainDrone(string name, string model)
            : base(name, default(EntityTypeStruct), default(EntityIdentifierStruct), default(EntityTypeStruct), model)
        {
        }

        internal PlainDrone(string name, Drone.Statics statics)
            : base(name, statics.EntityType, statics.EntityIdentifier, statics.AlternateEntityType, statics.Model)
        {
        }

        protected override string DescribeImpl(string prefix, bool @fixed)
        {
            return prefix;
        }

        protected override bool TakeOffImpl(TimeStamp at)
        {
            return false;
        }
    }

    // A ship whose methods answer plainly: it docks, plots to where it is asked, and keeps no secret.
    internal class PlainShip : Ship.Base
    {
        internal PlainShip(string name, string hull)
            : base(name, hull)
        {
        }

        public override uint Secret()
        {
            return 0U;
        }

        protected override bool DockImpl(uint berth)
        {
            return true;
        }

        protected override void SteerImpl(double course)
        {
        }

        protected override Task<string> PlotImpl(string to)
        {
            return Task.FromResult(to);
        }
    }

    // Ships a subscription shows, found by name.
    internal static class Ships
    {
        internal static bool TryFind(Ship.Subscription ships, string name, out Ship found)
        {
            foreach (Ship ship in ships.Objects)
            {
                if (ship.Name == name)
                {
                    found = ship;
                    return true;
                }
            }
            found = default(Ship);
            return false;
        }

        // The draft of the ticker TickerHost publishes, or null before the ticker shows.
        internal static string TickerDraft(Ship.Subscription ships)
        {
            Ship ticker;
            return TryFind(ships, TickerHost.Ticker, out ticker)
                       ? ticker.Draft.ToString(CultureInfo.InvariantCulture)
                       : null;
        }
    }

    // Publishes a ship on sim.cycle whose draft changes every cycle, so a read of an earlier cycle shows.
    internal sealed class TickerHost : Component
    {
        internal const string Ticker = "ticker";
        private PlainShip ticker_;
        private double draft_;

        internal TickerHost(string name)
            : base(name)
        {
        }

        protected override void OnRunStarting(RunContext context)
        {
            ticker_ = new PlainShip(Ticker, "birch");
            context.Source("sim.cycle").Add(ticker_);
        }

        protected override void OnCycle(Cycle cycle)
        {
            draft_ += 1.0;
            ticker_.Draft = draft_;
        }
    }

    // A component's ship whose plot never answers: a call to it stays pending until its caller leaves.
    internal sealed class ShipKeeper : Component
    {
        internal const string Never = "never";
        private readonly string bus_;

        internal ShipKeeper(string name, string bus)
            : base(name)
        {
            bus_ = bus;
        }

        protected override void OnRunStarting(RunContext context)
        {
            context.Source(bus_).Add(new NeverShip(Never, "iron"));
        }

        private sealed class NeverShip : PlainShip
        {
            private readonly List<TaskCompletionSource<string>> kept_ = new List<TaskCompletionSource<string>>();

            internal NeverShip(string name, string hull)
                : base(name, hull)
            {
            }

            protected override Task<string> PlotImpl(string to)
            {
                TaskCompletionSource<string> never = new TaskCompletionSource<string>();
                kept_.Add(never);
                return never.Task;
            }
        }
    }

    // The YAML of a pipeline that builds the objects of exported C# classes, as the export tests write it.
    internal static class ExportYaml
    {
        private const string EntityType =
            "{entityKind: 1, domain: 2, countryCode: 3, category: 4, subcategory: 5, specific: 6, extra: 7}";

        private const string EntityIdentifier =
            "{federateIdentifier: {siteID: 11, applicationID: 12}, entityNumber: 13}";

        internal static string Pipeline(string objects)
        {
            return "kernel:\n  appName: sen_cs_exports\n"
                   + "build:\n"
                   + "  - name: exporting\n"
                   + "    group: 3\n"
                   + "    freqHz: 100\n"
                   + "    imports: []\n"
                   + "    objects:\n" + objects;
        }

        internal static string DroneEntry(string bus, string klass, string name, string model, bool autopilot)
        {
            return "      - class: " + klass + "\n"
                   + "        name: " + name + "\n"
                   + "        bus: " + bus + "\n"
                   + "        model: " + model + "\n"
                   + "        entityType: " + EntityType + "\n"
                   + "        entityIdentifier: " + EntityIdentifier + "\n"
                   + "        alternateEntityType: " + EntityType + "\n"
                   + "        autopilot: " + (autopilot ? "true" : "false") + "\n";
        }

        internal static string ShipEntry(string bus, string klass, string name, string hull)
        {
            return "      - class: " + klass + "\n"
                   + "        name: " + name + "\n"
                   + "        bus: " + bus + "\n"
                   + "        hull: " + hull + "\n";
        }
    }

    // The RPR spatial values the spatial tests share: one value per alternative with distinct numbers in every field,
    // the bytes Sen encodes it as, and what a Situation carries of it.
    internal static class SpatialValues
    {
        internal const uint Alternatives = 9;

        // Distinct values in every field; even keys are frozen, odd ones not.
        internal static SpatialVariantStruct Alternative(uint key)
        {
            WorldLocationStruct location = new WorldLocationStruct(1.5 + key, -2.25, 1.0e6);
            bool frozen = key % 2 == 0;
            OrientationStruct orientation = new OrientationStruct(0.125F, -0.25F, 0.5F);
            VelocityVectorStruct velocity = new VelocityVectorStruct(1.0F, 2.0F, 3.0F);
            AccelerationVectorStruct acceleration = new AccelerationVectorStruct(4.0F, 5.0F, 6.0F);
            AngularVelocityVectorStruct angular = new AngularVelocityVectorStruct(7.0F, 8.0F, 9.0F);
            SpatialFPStruct fp = new SpatialFPStruct(location, frozen, orientation, velocity);
            SpatialRPStruct rp = new SpatialRPStruct(location, frozen, orientation, velocity, angular);
            SpatialRVStruct rv = new SpatialRVStruct(location, frozen, orientation, velocity, acceleration, angular);
            SpatialFVStruct fv = new SpatialFVStruct(location, frozen, orientation, velocity, acceleration);
            switch (key)
            {
                case 0:
                    return SpatialVariantStruct.FromSpatialStaticStruct(
                        new SpatialStaticStruct(location, frozen, orientation));
                case 1: return SpatialVariantStruct.FromSpatialFPStruct1(fp);
                case 2: return SpatialVariantStruct.FromSpatialRPStruct2(rp);
                case 3: return SpatialVariantStruct.FromSpatialRVStruct3(rv);
                case 4: return SpatialVariantStruct.FromSpatialFVStruct4(fv);
                case 5: return SpatialVariantStruct.FromSpatialFPStruct5(fp);
                case 6: return SpatialVariantStruct.FromSpatialRPStruct6(rp);
                case 7: return SpatialVariantStruct.FromSpatialRVStruct7(rv);
                default: return SpatialVariantStruct.FromSpatialFVStruct8(fv);
            }
        }

        // RPR-Base's records: static is location, frozen, orientation; FP adds velocity; RP velocity and angular
        // velocity; RV velocity, acceleration and angular velocity; FV velocity and acceleration. 5 to 8 repeat 1 to 4.
        internal static byte[] Encoded(uint key)
        {
            List<byte> bytes = new List<byte>();
            U32(bytes, key);
            F64(bytes, 1.5 + key);
            F64(bytes, -2.25);
            F64(bytes, 1.0e6);
            bytes.Add(key % 2 == 0 ? (byte)1 : (byte)0);
            F32(bytes, 0.125F, -0.25F, 0.5F);
            uint shape = Shape(key);
            if (shape != 0)
            {
                F32(bytes, 1.0F, 2.0F, 3.0F);
            }
            if (shape == 3 || shape == 4)
            {
                F32(bytes, 4.0F, 5.0F, 6.0F);
            }
            if (shape == 2 || shape == 3)
            {
                F32(bytes, 7.0F, 8.0F, 9.0F);
            }
            return bytes.ToArray();
        }

        // What the alternative of the key carries of these values, stamped origin, the rest zero.
        internal static Situation Carried(uint key, TimeStamp origin)
        {
            Situation value = default;
            value.TimeStamp = origin;
            value.WorldLocation = new Location(1.5 + key, -2.25, 1.0e6);
            value.IsFrozen = key % 2 == 0;
            value.Orientation = new Orientation(0.125F, -0.25F, 0.5F);
            uint shape = Shape(key);
            if (shape != 0)
            {
                value.VelocityVector = new Velocity(1.0F, 2.0F, 3.0F);
            }
            if (shape == 3 || shape == 4)
            {
                value.AccelerationVector = new Acceleration(4.0F, 5.0F, 6.0F);
            }
            if (shape == 2 || shape == 3)
            {
                value.AngularVelocity = new AngularVelocity(7.0F, 8.0F, 9.0F);
            }
            return value;
        }

        // Every member but the instant, as numbers, so a comparison names the one that differs.
        internal static double[] Fields(Situation value)
        {
            return new[]
            {
                value.IsFrozen ? 1.0 : 0.0, value.WorldLocation.X, value.WorldLocation.Y, value.WorldLocation.Z,
                value.Orientation.Psi, value.Orientation.Theta, value.Orientation.Phi, value.VelocityVector.X,
                value.VelocityVector.Y, value.VelocityVector.Z, value.AngularVelocity.X, value.AngularVelocity.Y,
                value.AngularVelocity.Z, value.AccelerationVector.X, value.AccelerationVector.Y,
                value.AccelerationVector.Z, value.AngularAcceleration.X, value.AngularAcceleration.Y,
                value.AngularAcceleration.Z
            };
        }

        // "same" when every member and the instant are equal, NaN equal to NaN; otherwise the first difference.
        internal static string Difference(Situation got, Situation expected)
        {
            double[] a = Fields(got);
            double[] b = Fields(expected);
            for (int i = 0; i < a.Length; i++)
            {
                if (a[i] != b[i] && !(double.IsNaN(a[i]) && double.IsNaN(b[i])))
                {
                    return "member " + i + " is " + a[i].ToString("R") + " where " + b[i].ToString("R");
                }
            }
            return got.TimeStamp == expected.TimeStamp
                       ? "same"
                       : "the instant is " + got.TimeStamp + " where " + expected.TimeStamp;
        }

        // 0 static, 1 FP, 2 RP, 3 RV, 4 FV.
        private static uint Shape(uint key)
        {
            return key == 0 ? 0 : ((key - 1) % 4) + 1;
        }

        private static void U32(List<byte> bytes, uint value)
        {
            byte[] le = new byte[4];
            BinaryPrimitives.WriteUInt32LittleEndian(le, value);
            bytes.AddRange(le);
        }

        private static void F64(List<byte> bytes, double value)
        {
            byte[] le = new byte[8];
            BinaryPrimitives.WriteDoubleLittleEndian(le, value);
            bytes.AddRange(le);
        }

        private static void F32(List<byte> bytes, params float[] values)
        {
            foreach (float value in values)
            {
                byte[] le = new byte[4];
                BinaryPrimitives.WriteSingleLittleEndian(le, value);
                bytes.AddRange(le);
            }
        }
    }

    // What a test's component observed, one answer per question, written on its thread and read by the tests once
    // the run is over. An observation that throws is answered with what it threw, so the questions after it are
    // still asked; the first answer to a question is the one kept.
    internal sealed class Observations
    {
        private readonly object lock_ = new object();
        private readonly Dictionary<string, object> answers_ = new Dictionary<string, object>();

        internal void Record(string question, Func<object> observe)
        {
            object answer;
            try
            {
                answer = observe();
            }
            catch (Exception e)
            {
                answer = "threw " + e.GetType().Name + ": " + e.Message;
            }
            lock (lock_)
            {
                if (!answers_.ContainsKey(question))
                {
                    answers_.Add(question, answer);
                }
            }
        }

        // The answer, or a text no expectation matches when the run never reached the question.
        internal object Of(string question)
        {
            lock (lock_)
            {
                object answer;
                return answers_.TryGetValue(question, out answer) ? answer : "never observed: " + question;
            }
        }

        // What a refusal threw, as its type and text, or "built" when nothing was refused.
        internal static string Refusal(Func<object> build)
        {
            try
            {
                build();
                return "built";
            }
            catch (Exception e)
            {
                return e.GetType().Name + ": " + e.Message;
            }
        }
    }
}
