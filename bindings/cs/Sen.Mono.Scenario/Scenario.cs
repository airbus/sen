// === Scenario.cs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Threading;
using System.Threading.Tasks;
using Airfield;
using Rpr;
using Sen.Interop;
using Sen.Model.Tests;

namespace Sen.Mono.Scenario
{
    // The runtime's netstandard2.0 face under Mono, beside the harness's C++ fleet in one kernel, then its C# fleet in
    // another: the generated rows read and checked, a refused and an accepted request awaited back on the component's
    // thread, the live rows refused on another thread and a snapshot served there, a body's waits and a callback on
    // Stopping on the component's thread, and the library's counts of what it holds zero after each join.
    public static class Program
    {
        internal const ulong ProducerId = 7UL;
        internal const int Visible = 2;
        private static readonly TimeSpan Patience = TimeSpan.FromSeconds(60);

        public static int Run()
        {
            string face = typeof(Kernel).Assembly.GetCustomAttribute<TargetFrameworkAttribute>()?.FrameworkName;
            Console.WriteLine("runtime: " + RuntimeInformation.FrameworkDescription + "; Sen.dll built for " + face);
            List<string> failures = new List<string>();
            if (Type.GetType("Mono.Runtime") == null)
            {
                failures.Add("not running on Mono");
            }
            if (face != ".NETStandard,Version=v2.0")
            {
                failures.Add("the runtime loaded is not its netstandard2.0 face");
            }
            Reader reader = new Reader("reader",
                                       new ComponentOptions { Group = 4U, CycleTime = new Duration(10000000L) });
            try
            {
                RunBesideTheFleet(reader, failures);
            }
            catch (Exception e)
            {
                failures.Add("the scenario threw: " + e);
            }
            failures.AddRange(reader.Failures);

            Reader second = new Reader("reader",
                                       new ComponentOptions { Group = 4U, CycleTime = new Duration(10000000L) });
            HarnessFleet fleet = new HarnessFleet("fleet", new HarnessFleetSetup
            {
                ProducerId = ProducerId, Count = 4, Visible = Visible, NetnCount = 0, NetnVisible = 0,
                PublishHz = 100
            });
            Waiter waiter = new Waiter("waiter",
                                       new ComponentOptions { Group = 5U, CycleTime = new Duration(10000000L) });
            try
            {
                RunBesideTheCSharpFleet(fleet, second, waiter, failures);
            }
            catch (Exception e)
            {
                failures.Add("the C# fleet's run threw: " + e);
            }
            failures.AddRange(second.Failures);
            if (fleet.Failure != null)
            {
                failures.Add("the C# fleet: " + fleet.Failure);
            }
            if (fleet.RequestsSeen == 0UL)
            {
                failures.Add("no request reached the C# drones' hook");
            }
            failures.AddRange(waiter.Failures);

            foreach (string failure in failures)
            {
                Console.WriteLine("FAIL  " + failure);
            }
            Console.WriteLine((failures.Count == 0 ? "PASS  " : "FAILED  ") + reader.Describe()
                              + "; beside the C# fleet: " + second.Describe() + ", " + fleet.RequestsSeen
                              + " value(s) seen by its hook; " + waiter.Describe());
            return failures.Count == 0 ? 0 : 1;
        }

        private static void RunBesideTheFleet(Reader reader, List<string> failures)
        {
            string output = Path.Combine(Path.GetTempPath(), "sen-mono-scenario-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(output);
            try
            {
                using (KernelConfig config = KernelConfig.FromYamlString(Yaml(output)))
                {
                    config.Add(reader);
                    RunAndJoin(config, reader.WaitUntilDone, failures);
                }
            }
            finally
            {
                Directory.Delete(output, true);
            }
        }

        // The same reader beside the harness's fleet published from this process, its drones' hook in C#.
        private static void RunBesideTheCSharpFleet(HarnessFleet fleet, Reader reader, Waiter waiter, List<string> failures)
        {
            using (KernelConfig config = KernelConfig.FromYamlString("kernel:\n  appName: sen_mono_scenario\n"))
            {
                config.Link<Airfield.Fom.Package>();
                config.Link<Airfield.Package>();
                config.Add(fleet);
                config.Add(waiter);
                config.Add(reader);
                // The others wait only for what is left of the patience, so the run's bound is the message's.
                RunAndJoin(config, patience =>
                {
                    Stopwatch waited = Stopwatch.StartNew();
                    return reader.WaitUntilDone(patience) && waiter.WaitUntilDone(Left(patience, waited));
                }, failures);
            }
        }

        private static TimeSpan Left(TimeSpan patience, Stopwatch waited)
        {
            return patience > waited.Elapsed ? patience - waited.Elapsed : TimeSpan.Zero;
        }

        private static void RunAndJoin(KernelConfig config, Func<TimeSpan, bool> waitUntilDone, List<string> failures)
        {
            Kernel kernel = Kernel.Create(config);
            bool stuck = false;
            try
            {
                kernel.Start();
                if (!waitUntilDone(Patience))
                {
                    failures.Add("not finished within " + Patience);
                }
                kernel.RequestStop(0);
                int exitCode;
                Exception joinFailure;
                stuck = !JoinWithin(kernel, out exitCode, out joinFailure) || joinFailure != null;
                if (stuck)
                {
                    failures.Add(joinFailure == null ? "the kernel did not stop within " + Patience
                                                     : "the join threw: " + joinFailure);
                    return;
                }
                if (exitCode != 0)
                {
                    failures.Add("the kernel's exit code is " + exitCode);
                }
                Counts counts = kernel.ReadCounts();
                Zero(failures, "held users", counts.HeldUsers);
                Zero(failures, "owned objects", counts.OwnedObjects);
                Zero(failures, "subscriptions", counts.Subscriptions);
                Zero(failures, "registrations", counts.Registrations);
                Zero(failures, "pending calls", counts.PendingCalls);
                Zero(failures, "mapped bytes", counts.MappedBytes);
                Zero(failures, "detached handles", counts.DetachedHandles);
            }
            finally
            {
                // A kernel still joining, or whose join threw, is left alone: disposing would race the join
                // or replace its failure with the release's.
                if (!stuck)
                {
                    kernel.Dispose();
                }
            }
        }

        private static void Zero(List<string> failures, string what, ulong count)
        {
            if (count != 0UL)
            {
                failures.Add(what + " after the join: " + count);
            }
        }

        private static bool JoinWithin(Kernel kernel, out int exitCode, out Exception failure)
        {
            int joined = -1;
            Exception thrown = null;
            Thread waiter = new Thread(delegate()
            {
                try
                {
                    joined = kernel.Join();
                }
                catch (Exception caught)
                {
                    thrown = caught;
                }
            });
            waiter.IsBackground = true;
            waiter.Start();
            bool stopped = waiter.Join(Patience);
            exitCode = joined;
            failure = thrown;
            return stopped;
        }

        // The fleet, which also imports the airfield and harness packages, as the model tests run it.
        private static string Yaml(string output)
        {
            return "build:\n"
                   + "  - name: fleet\n"
                   + "    group: 3\n"
                   + "    freqHz: 100\n"
                   + "    imports: ['" + Env("SEN_TEST_AIRFIELD") + "', '" + Env("SEN_TEST_HARNESS") + "']\n"
                   + "    objects:\n"
                   + "      - class: harness.FleetImpl\n"
                   + "        name: fleet\n"
                   + "        bus: sim.air\n"
                   + "        dronesBus: sim.air\n"
                   + "        producerId: " + ProducerId + "\n"
                   + "        count: 4\n"
                   + "        visible: " + Visible + "\n"
                   + "        netnCount: 0\n"
                   + "        netnVisible: 0\n"
                   + "        staticSpatial: false\n"
                   + "        output: '" + Path.Combine(output, "producer.json") + "'\n";
        }

        private static string Env(string name)
        {
            string value = Environment.GetEnvironmentVariable(name);
            if (string.IsNullOrEmpty(value))
            {
                throw new InvalidOperationException(name + " names a built package; the build tree sets it");
            }
            return value;
        }
    }

    // A body on Mono's base library: the code after each NextCycle runs on the component's thread, and a callback on
    // Stopping registered with useSynchronizationContext: true, which that library runs through the context's Send,
    // runs on the same thread as the run ends, before OnRunEnded. That library runs the callback under a copy of the
    // context it was registered under, so work the callback posts there shows whether the copy posts to the queue.
    internal sealed class Waiter : Component
    {
        private const int Cycles = 3;

        private readonly object gate_ = new object();
        private readonly ManualResetEventSlim done_ = new ManualResetEventSlim(false);
        private int runner_;
        private int resumedHome_;
        private bool calledBackHome_;
        private bool postedHome_;
        private bool ended_;

        internal Waiter(string name, ComponentOptions options)
            : base(name, options)
        {
        }

        // Read once the kernel has joined.
        internal List<string> Failures
        {
            get
            {
                List<string> failures = new List<string>();
                lock (gate_)
                {
                    if (resumedHome_ != Cycles)
                    {
                        failures.Add("the code after NextCycle ran on the component's thread " + resumedHome_ + " of "
                                     + Cycles + " times");
                    }
                    if (!calledBackHome_)
                    {
                        failures.Add("the callback on Stopping did not run on the component's thread before "
                                     + "OnRunEnded");
                    }
                    if (!postedHome_)
                    {
                        failures.Add("work the callback on Stopping posted did not run on the component's thread "
                                     + "before OnRunEnded");
                    }
                }
                return failures;
            }
        }

        internal bool WaitUntilDone(TimeSpan patience)
        {
            return done_.Wait(patience);
        }

        internal string Describe()
        {
            lock (gate_)
            {
                return "the body resumed home " + resumedHome_ + " time(s), its callback on Stopping "
                       + (calledBackHome_ ? "ran at home" : "did not run at home") + ", the callback's post "
                       + (postedHome_ ? "ran at home" : "did not run at home");
            }
        }

        protected override async Task RunAsync(RunContext context)
        {
            lock (gate_)
            {
                runner_ = Environment.CurrentManagedThreadId;
            }
            context.Stopping.Register(() =>
            {
                lock (gate_)
                {
                    calledBackHome_ = Environment.CurrentManagedThreadId == runner_ && !ended_;
                }
                SynchronizationContext.Current?.Post(delegate
                {
                    lock (gate_)
                    {
                        postedHome_ = Environment.CurrentManagedThreadId == runner_ && !ended_;
                    }
                }, null);
            }, useSynchronizationContext: true);
            for (int i = 0; i < Cycles; i++)
            {
                await context.NextCycle();
                lock (gate_)
                {
                    if (Environment.CurrentManagedThreadId == runner_)
                    {
                        resumedHome_++;
                    }
                }
            }
            done_.Set();
        }

        protected override void OnRunEnded()
        {
            lock (gate_)
            {
                ended_ = true;
            }
        }
    }

    internal sealed class Reader : Component
    {
        private const int AdvancesWanted = 5;
        private const int CyclesBeforeAsking = 3;
        private const double OutOfRange = 800.0;
        private const string Query = "SELECT airfield.Drone FROM sim.air WHERE model = \"visible\"";

        private readonly object gate_ = new object();
        private readonly ManualResetEventSlim done_ = new ManualResetEventSlim(false);
        private readonly List<string> failures_ = new List<string>();
        private readonly Dictionary<double, ulong> lastSequence_ = new Dictionary<double, ulong>();
        private readonly Dictionary<double, int> advances_ = new Dictionary<double, int>();
        private Drone.Subscription drones_;
        private int runner_;
        private int cyclesWithRows_;
        private bool threadChecked_;
        private ObjectId asked_;
        private Task settled_;
        private bool answered_;
        private RequestOutcome outOfRange_;
        private RequestOutcome accepted_;
        private bool continuedElsewhere_;
        private bool readBack_;

        internal Reader(string name, ComponentOptions options)
            : base(name, options)
        {
        }

        internal List<string> Failures { get { lock (gate_) { return new List<string>(failures_); } } }

        internal bool WaitUntilDone(TimeSpan patience)
        {
            return done_.Wait(patience);
        }

        internal string Describe()
        {
            lock (gate_)
            {
                return cyclesWithRows_ + " cycles with both drones, advances " + string.Join("/", advances_.Values)
                       + ", requests " + (settled_ == null ? "not made"
                                          : answered_      ? outOfRange_ + " then " + accepted_
                                                           : "not answered")
                       + ", read back " + readBack_;
            }
        }

        protected override void OnRunStarting(RunContext context)
        {
            drones_ = Drone.Subscribe(context, Query);
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                lock (gate_)
                {
                    runner_ = Environment.CurrentManagedThreadId;
                    if (drones_.Count != Program.Visible)
                    {
                        return;
                    }
                    cyclesWithRows_++;
                    ReadOnlySpan<Drone.Row> rows = drones_.Rows;
                    ObjectList<Drone> handles = drones_.Objects;
                    for (int i = 0; i < rows.Length; i++)
                    {
                        Check(in rows[i]);
                        readBack_ |= settled_ != null && handles[i].Id == asked_
                                     && rows[i].CruiseSpeed.Value == HarnessExpected.AcceptedSpeed;
                    }
                    if (!threadChecked_)
                    {
                        threadChecked_ = true;
                        CheckAnotherThread();
                    }
                    if (settled_ == null && cyclesWithRows_ >= CyclesBeforeAsking)
                    {
                        Ask(handles[0]);
                    }
                    if (failures_.Count > 0 || Finished())
                    {
                        done_.Set();
                    }
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        private void Check(in Drone.Row row)
        {
            if (row.Model != "visible")
            {
                Fail("a row of the visible query carries the model " + row.Model);
                return;
            }
            if (row.Spatial.Kind != SpatialVariantStruct.Kinds.SpatialFPStruct1)
            {
                Fail("the fleet stages no alternative " + row.Spatial.Kind);
                return;
            }
            SpatialFPStruct moving = row.Spatial.SpatialFPStruct1;
            double x = moving.WorldLocation.X.Value;
            double z = moving.WorldLocation.Z.Value;
            ulong sequence = (ulong)x;
            if (x != sequence || moving.WorldLocation.Y.Value != Program.ProducerId)
            {
                Fail("a world location the fleet never staged: " + x + ", " + moving.WorldLocation.Y.Value);
                return;
            }
            if (moving.Orientation.Psi.Value != HarnessExpected.Psi(sequence)
                || moving.Orientation.Theta.Value != HarnessExpected.Theta(sequence)
                || moving.Orientation.Phi.Value != HarnessExpected.Phi(sequence))
            {
                Fail("the orientation at sequence " + sequence + " is " + moving.Orientation.Psi.Value + ", "
                     + moving.Orientation.Theta.Value + ", " + moving.Orientation.Phi.Value);
                return;
            }
            if (moving.VelocityVector.XVelocity.Value != HarnessExpected.XVelocity(sequence)
                || moving.VelocityVector.YVelocity.Value != 1.0F || moving.VelocityVector.ZVelocity.Value != 2.0F)
            {
                Fail("the velocity at sequence " + sequence + " is " + moving.VelocityVector.XVelocity.Value + ", "
                     + moving.VelocityVector.YVelocity.Value + ", " + moving.VelocityVector.ZVelocity.Value);
                return;
            }
            if (z < 0.0 || z >= Program.Visible || z != Math.Floor(z))
            {
                Fail("a drone index the fleet never staged: " + z);
                return;
            }
            ulong last;
            if (lastSequence_.TryGetValue(z, out last))
            {
                if (sequence < last)
                {
                    Fail("drone " + z + " went back from " + last + " to " + sequence);
                    return;
                }
                if (sequence > last)
                {
                    int count;
                    advances_.TryGetValue(z, out count);
                    advances_[z] = count + 1;
                }
            }
            lastSequence_[z] = sequence;
        }

        // Another thread is refused the live rows and served a snapshot.
        private void CheckAnotherThread()
        {
            Exception refusal = null;
            bool served = false;
            using (Snapshot<Drone.Row> snapshot = drones_.Snapshot())
            {
                Thread other = new Thread(delegate()
                {
                    try
                    {
                        int unused = drones_.Count;
                    }
                    catch (Exception e)
                    {
                        refusal = e;
                    }
                    try
                    {
                        served = snapshot.Rows.Length == Program.Visible && snapshot.Rows[0].Model == "visible";
                    }
                    catch (Exception)
                    {
                        served = false;
                    }
                });
                other.Start();
                other.Join();
            }
            if (!(refusal is WrongThreadException))
            {
                Fail("a read of the live rows from another thread was "
                     + (refusal == null ? "served" : "refused with " + refusal.GetType().Name));
            }
            if (!served)
            {
                Fail("the snapshot was not served on another thread");
            }
        }

        private void Ask(Drone drone)
        {
            asked_ = drone.Id;
            Deadline deadline = Deadline.Of(Duration.FromSeconds(5.0));
            Task<RequestOutcome> outOfRange = drone.SetNextCruiseSpeedAsync(OutOfRange, deadline);
            Task<RequestOutcome> accepted = drone.SetNextCruiseSpeedAsync(HarnessExpected.AcceptedSpeed, deadline);
            settled_ = Settle(SynchronizationContext.Current, outOfRange, accepted);
        }

        // Awaited as an author would. The yield is posted to the component's context and drained on its thread;
        // without that context it would resume on the thread pool, which the check below sees.
        private async Task Settle(SynchronizationContext hooks, Task<RequestOutcome> outOfRange,
                                  Task<RequestOutcome> accepted)
        {
            await Task.Yield();
            bool yieldedHome = hooks != null && SynchronizationContext.Current == hooks
                               && Environment.CurrentManagedThreadId == runner_;
            RequestOutcome first = await outOfRange;
            RequestOutcome second = await accepted;
            bool answeredHome = SynchronizationContext.Current == hooks
                                && Environment.CurrentManagedThreadId == runner_;
            lock (gate_)
            {
                outOfRange_ = first;
                accepted_ = second;
                answered_ = true;
                continuedElsewhere_ = !yieldedHome || !answeredHome;
            }
        }

        private bool Finished()
        {
            if (settled_ != null && settled_.IsCompleted && settled_.Status != TaskStatus.RanToCompletion)
            {
                Fail("the requests ended " + settled_.Status + ": " + settled_.Exception);
                return true;
            }
            if (!answered_ || !readBack_ || advances_.Count < Program.Visible)
            {
                return false;
            }
            foreach (int count in advances_.Values)
            {
                if (count < AdvancesWanted)
                {
                    return false;
                }
            }
            if (!outOfRange_.Refused || !outOfRange_.Message.Contains("is out of the range"))
            {
                Fail("the request outside Speed's range answered " + outOfRange_);
            }
            else if (!accepted_.Accepted)
            {
                Fail("the request inside the range answered " + accepted_);
            }
            if (continuedElsewhere_)
            {
                Fail("an await resumed off the component's thread or outside its context");
            }
            return true;
        }

        private void Fail(string what)
        {
            lock (gate_)
            {
                failures_.Add(what);
            }
            done_.Set();
        }
    }
}
