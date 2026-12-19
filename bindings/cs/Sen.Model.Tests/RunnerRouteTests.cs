// === RunnerRouteTests.cs =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using Airfield;

namespace Sen.Model.Tests
{
    // The author's code off the cycle hook: handlers and a call's continuation run as the hooks do, on the component's
    // thread, and an await of a call in the body resumes there too. In the run-ended hook a subscription keeps its last
    // rows and its handles are gone; a withhold and a registration's disposal belong to the runner during the run,
    // and after it are anyone's and have nothing left to do.
    [TestFixture]
    public sealed class RunnerRouteTests
    {
        private const string Yaml = "kernel:\n  appName: sen_cs_routes\n";

        // An object built and published inside an event's handler is published, and Sen registers it.
        [Test]
        [Timeout(120000)]
        public void AnObjectIsBuiltAndPublishedFromInsideAHandler()
        {
            HandlerBuilder watcher = Run(owner => new HandlerBuilder("watcher", owner));

            Assert.That(watcher.Built, Is.EqualTo("built"), "an object built and published in an event's handler");
        }

        // An await started inside an event's handler resumes on the component's thread.
        [Test]
        [Timeout(120000)]
        public void AnAwaitStartedInsideAHandlerResumesOnTheComponentsThread()
        {
            HandlerFollower watcher = Run(owner => new HandlerFollower("watcher", owner));

            Assert.That(watcher.ResumedOn, Is.EqualTo(watcher.RunnerThread),
                        "the thread an await started inside a handler resumed on, against the runner");
        }

        // An object built and published inside a call's continuation is published, and Sen registers it.
        [Test]
        [Timeout(120000)]
        public void AnObjectIsBuiltAndPublishedFromInsideACallsContinuation()
        {
            ContinuationBuilder watcher = Run(owner => new ContinuationBuilder("watcher", owner));

            Assert.That(watcher.Built, Is.EqualTo("built"), "an object built and published in a call's continuation");
        }

        // An await of a call made in a hook is resumed later by the cycle hook, not inside the call's completion.
        [Test]
        [Timeout(120000)]
        public void AnAwaitMadeInAHookIsResumedByTheCycleHookNotInsideTheCompletion()
        {
            CallAwaiter watcher = Run(owner => new CallAwaiter("watcher", owner));

            Assert.That(watcher.ProbeSeesTheCompletion, Is.True,
                        "a continuation run inside a call's completion shows the frame the probe looks for");
            Assert.That(watcher.Awaited, Is.EqualTo("xraised-0"), "the awaited call's answer");
            Assert.That(watcher.ResumedWhere, Is.EqualTo("by the cycle hook"),
                        "where an await of a call, made in a hook, resumed");
        }

        // An await made in a hook, whose task a handler completes, is resumed by the cycle hook and not inside that
        // handler.
        [Test]
        [Timeout(120000)]
        public void AnAwaitMadeInAHookIsResumedByTheCycleHookNotInsideTheHandlerThatCompletesItsTask()
        {
            HandlerCompletionAwaiter watcher = Run(owner => new HandlerCompletionAwaiter("watcher", owner));

            Assert.That(watcher.Awaited, Is.EqualTo("completed"), "the task a handler completed");
            Assert.That(watcher.ResumedWhere, Is.EqualTo("by the cycle hook"),
                        "where an await made in a hook resumed, its task completed inside a handler");
        }

        // The code after an await of a call made in the body runs on the component's thread, from the cycle hook's
        // drain and not inside the completion.
        [Test]
        [Timeout(120000)]
        public void TheCodeAfterAnAwaitOfACallMadeInTheBodyRunsOnTheComponentsThread()
        {
            BodyCallAwaiter watcher = Run(owner => new BodyCallAwaiter("watcher", owner));

            Assert.That(watcher.ProbeSeesTheCompletion, Is.True,
                        "a continuation run inside a call's completion shows the frame the probe looks for");
            Assert.That(watcher.Awaited, Is.EqualTo("xraised-0"), "the awaited call's answer");
            Assert.That(watcher.ResumedWhere, Is.EqualTo("by the cycle hook"),
                        "where the body resumed after the call");
            Assert.That(watcher.ResumedOn, Is.EqualTo(watcher.RunnerThread),
                        "the thread the body resumed on after the call, against the runner");
        }

        // NextCycle and a zero Delay made inside an event's handler end in the cycle after the handler's, and the code
        // after each runs from the queue, not inside the loop that ends the waits.
        [Test]
        [Timeout(120000)]
        public void AHandlersNextCycleAndZeroDelayEndInTheNextCycleAndResumeFromTheQueue()
        {
            HandlerWaiter watcher = Run(owner => new HandlerWaiter("watcher", owner));

            long next = watcher.FirstCycleAfterTheHandler;
            Assert.That(watcher.ProbeSeesTheCompletion, Is.True,
                        "a continuation run inside the loop that ends the waits shows the frame the probe looks for");
            Assert.That(watcher.HandlerWaits, Is.EqualTo("NextCycle " + next + " from the queue, Delay(0) " + next
                                                         + " from the queue"),
                        "the handler ran at " + watcher.HandlerCalledAt);
        }

        // In the run-ended hook a subscription keeps its last objects and rows, and a call or a registration through
        // a drone it held finds the drone gone.
        [Test]
        [Timeout(120000)]
        public void InItsRunEndedHookASubscriptionKeepsItsLastObjectsAndRowsAndACallThroughOneIsGone()
        {
            RunEndReader watcher = Run(owner => new RunEndReader("watcher", owner));

            Assert.That(watcher.AtEnd,
                        Is.EqualTo("count 2, rows raised-0 raised-1, objects raised-0=raised-0 raised-1=raised-1, "
                                   + "found raised-0, kept raised-0=raised-0, alive False"),
                        "the subscription, read in the run-ended hook, after the library released it");
            Assert.That(watcher.SpreadAtEnd, Is.EqualTo("none"), "the spread, which needs the store the library freed");
            Assert.That(watcher.CallAtEnd, Is.EqualTo("ObjectGone"), "a call through an object kept to that hook");
            Assert.That(watcher.RegistrationAtEnd, Is.EqualTo("Detached"), "a registration through the same object");
        }

        // A registration disposed off the runner during the run is refused; after the join, its disposal and a
        // withhold of an answered call's task do nothing and throw nothing.
        [Test]
        [Timeout(120000)]
        public void ARegistrationAndACallAreTheRunnersDuringTheRunAndAnyonesAfterIt()
        {
            RegistrationKeeper watcher = Run(owner => new RegistrationKeeper("watcher", owner));

            Assert.That(watcher.DisposedDuringTheRun, Does.StartWith("WrongThreadException: "),
                        "a registration disposed from a pool thread while the run is live");
            Assert.That(watcher.DisposeAfterTheRun(), Is.EqualTo("nothing thrown"),
                        "the same registration, never disposed by its author, disposed here after the join");
            Assert.That(watcher.WithholdAfterTheRun(), Is.EqualTo("nothing thrown"),
                        "a call's task withheld here after the join");
        }

        // A withhold from a pool thread is refused and leaves its call alone, and the task of a call through a handle
        // that names no object is withheld as settled.
        [Test]
        [Timeout(120000)]
        public void AWithholdOffTheRunnerIsRefusedAndAGoneCallsTaskIsWithheldAsSettled()
        {
            Withholder watcher = Run(owner => new Withholder("watcher", owner));

            Assert.That(watcher.WithheldGone, Is.EqualTo("nothing thrown"),
                        "withholding the task of a call through a handle that names no object");
            Assert.That(watcher.OffTheRunner, Does.StartWith("WrongThreadException: "),
                        "withholding a pending call from a pool thread");
            Assert.That(watcher.LiveAnswer, Is.EqualTo("answered xraised-0"),
                        "the same call, which the refused withhold left alone");
        }

        private static T Run<T>(Func<RaisingOwner, T> watcherFor)
            where T : RouteWatcher
        {
            RaisingOwner owner = new RaisingOwner("owner", EventScenario.Raise);
            T watcher = watcherFor(owner);
            KernelRun.Run(Yaml, watcher, watcher.WaitUntilDone, () => watcher.Describe() + "; " + owner.Describe(),
                          config =>
                          {
                              config.Link<Airfield.Fom.Package>();
                              config.Link<Airfield.Package>();
                              config.Add(owner);
                          });
            Assert.That(owner.Failure, Is.Null, owner.Failure);
            Assert.That(watcher.Failure, Is.Null, watcher.Failure);
            return watcher;
        }
    }

    // Holds the owner's first drone once it sees both, then takes the one route its class names with it.
    internal abstract class RouteWatcher : TestComponent
    {
        // The frames of the library's call completion and of the loop that ends a component's waits.
        protected const string CallsFrame = "Interop.Calls.";
        protected const string WaitsFrame = "Interop.HostCore.";

        private readonly List<IDisposable> registrations_ = new List<IDisposable>();
        private Drone.Subscription drones_;
        private Drone held_;
        private bool started_;
        private Task<bool> probe_;

        protected RouteWatcher(string name, RaisingOwner owner)
            : base(name, 4U)
        {
            Owner = owner;
        }

        // Whether a continuation of a second task, completed the same way, saw the frame the probe looks for.
        internal bool ProbeSeesTheCompletion
        {
            get
            {
                Task<bool> probe = Volatile.Read(ref probe_);
                return probe != null && probe.IsCompleted && probe.Result;
            }
        }

        protected RaisingOwner Owner { get; }

        protected RunContext Context { get; private set; }

        protected Source Air { get; private set; }

        protected Drone.Subscription Drones
        {
            get { return drones_; }
        }

        protected Drone Held
        {
            get { return held_; }
        }

        protected bool Started
        {
            get { return started_; }
        }

        protected bool ProbeAnswered
        {
            get
            {
                Task<bool> probe = Volatile.Read(ref probe_);
                return probe != null && probe.IsCompleted;
            }
        }

        internal override string Describe()
        {
            return "watcher: " + GetType().Name + (started_ ? ", started" : string.Empty) + Progress()
                   + (Failure == null ? string.Empty : ", " + Failure);
        }

        // Once the first drone is held.
        protected abstract void Start();

        // In every cycle after the start, until the route is done.
        protected virtual void Settle()
        {
        }

        protected virtual string Progress()
        {
            return string.Empty;
        }

        protected void Keep(IDisposable registration)
        {
            registrations_.Add(registration);
        }

        // Whether the stack this runs on shows the frame: how the code after an await tells where it ran.
        protected static bool StackShows(string frame)
        {
            return new StackTrace().ToString().Contains(frame);
        }

        // A continuation that runs inside the completion of a task completed the way the awaited one is, so a probe
        // that cannot see that frame, renamed or inlined away, fails the test instead of passing it.
        protected void WatchProbe(Task completedTheSameWay, string frame)
        {
            Volatile.Write(ref probe_,
                           completedTheSameWay.ContinueWith(ended => StackShows(frame), CancellationToken.None,
                                                            TaskContinuationOptions.ExecuteSynchronously,
                                                            TaskScheduler.Default));
        }

        protected override void OnRunStarting(RunContext context)
        {
            Context = context;
            Air = context.Source("sim.air");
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
                if (!started_)
                {
                    if (drones_.Count < 2 || !drones_.TryGet("raised-0", out held_))
                    {
                        return;
                    }
                    started_ = true;
                    Start();
                    return;
                }
                Settle();
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }

        protected override void OnRunEnded()
        {
            foreach (IDisposable registration in registrations_)
            {
                registration.Dispose();
            }
            drones_?.Dispose();
        }
    }

    // Builds and publishes a drone of its own where a subclass calls Build; the failure is kept as text.
    internal abstract class BuildingWatcher : RouteWatcher
    {
        private RaisedDrone born_;
        private volatile string built_;
        private volatile bool bornRegistered_;

        protected BuildingWatcher(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        internal string Built
        {
            get { return built_; }
        }

        protected override string Progress()
        {
            return ", built " + (built_ ?? "nothing") + ", registered " + bornRegistered_;
        }

        // Done once Sen registered the drone, or at once when the build failed, so the test reads why.
        protected override void Settle()
        {
            string built = built_;
            if (built != null && (built != "built" || bornRegistered_))
            {
                Done();
            }
        }

        protected void Build()
        {
            if (built_ != null)
            {
                return;
            }
            try
            {
                born_ = new RaisedDrone("born");
                born_.WhenRegistered = () => bornRegistered_ = true;
                Air.Add(born_);
                built_ = "built";
            }
            catch (Exception e)
            {
                built_ = e.GetType().Name + ": " + e.Message;
            }
        }
    }

    // Builds its drone inside arrived's handler.
    internal sealed class HandlerBuilder : BuildingWatcher
    {
        internal HandlerBuilder(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        protected override void Start()
        {
            Keep(Held.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) => Build()));
            Owner.WatcherReady();
        }
    }

    // Builds its drone inside the continuation of a call to the held drone, run where the call completes.
    internal sealed class ContinuationBuilder : BuildingWatcher
    {
        internal ContinuationBuilder(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        protected override void Start()
        {
            Held.DescribeAsync("x", false, TestOptions.CallDeadline).ContinueWith(
                delegate(Task<string> ended) { Build(); }, CancellationToken.None,
                TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
        }
    }

    // Starts an await inside arrived's handler and writes down the thread it resumed on.
    internal sealed class HandlerFollower : RouteWatcher
    {
        private bool following_;
        private int resumedOn_;

        internal HandlerFollower(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        internal int ResumedOn
        {
            get { return Volatile.Read(ref resumedOn_); }
        }

        protected override void Start()
        {
            Keep(Held.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) =>
            {
                if (!following_)
                {
                    following_ = true;
                    _ = Follow();
                }
            }));
            Owner.WatcherReady();
        }

        protected override void Settle()
        {
            if (ResumedOn != 0)
            {
                Done();
            }
        }

        private async Task Follow()
        {
            await Task.Yield();
            Volatile.Write(ref resumedOn_, Environment.CurrentManagedThreadId);
        }
    }

    // Awaits, from the cycle hook, a call to the held drone, and writes down whether it resumed inside the call's
    // completion.
    internal sealed class CallAwaiter : RouteWatcher
    {
        private volatile string awaited_;
        private volatile string resumedWhere_;

        internal CallAwaiter(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        internal string Awaited
        {
            get { return awaited_; }
        }

        internal string ResumedWhere
        {
            get { return resumedWhere_; }
        }

        protected override void Start()
        {
            WatchProbe(Held.DescribeAsync("control", false, TestOptions.CallDeadline), CallsFrame);
            _ = Await(Held.DescribeAsync("x", false, TestOptions.CallDeadline));
        }

        protected override void Settle()
        {
            if (awaited_ != null && ProbeAnswered)
            {
                Done();
            }
        }

        private async Task Await(Task<string> call)
        {
            string answer = await call;
            resumedWhere_ = StackShows(CallsFrame) ? "inside the completion" : "by the cycle hook";
            awaited_ = answer;
        }
    }

    // Awaits, from the cycle hook, a task that arrived's handler completes; the handler marks the time it is
    // completing it, so code after the await that ran inside the handler sees the mark.
    internal sealed class HandlerCompletionAwaiter : RouteWatcher
    {
        private TaskCompletionSource<string> completedInAHandler_;
        private volatile bool completing_;
        private volatile string awaited_;
        private volatile string resumedWhere_;

        internal HandlerCompletionAwaiter(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        internal string Awaited
        {
            get { return awaited_; }
        }

        internal string ResumedWhere
        {
            get { return resumedWhere_; }
        }

        protected override void Start()
        {
            completedInAHandler_ = new TaskCompletionSource<string>();
            _ = Await(completedInAHandler_.Task);
            Keep(Held.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) =>
            {
                completing_ = true;
                try
                {
                    completedInAHandler_.TrySetResult("completed");
                }
                finally
                {
                    completing_ = false;
                }
            }));
            Owner.WatcherReady();
        }

        protected override void Settle()
        {
            if (awaited_ != null)
            {
                Done();
            }
        }

        private async Task Await(Task<string> completed)
        {
            string answer = await completed;
            resumedWhere_ = completing_ ? "inside the handler that completed it" : "by the cycle hook";
            awaited_ = answer;
        }
    }

    // In its body, once the cycle hook holds the drone, awaits a call to it and writes down where and on which
    // thread the code after the await ran.
    internal sealed class BodyCallAwaiter : RouteWatcher
    {
        private volatile string awaited_;
        private volatile string resumedWhere_;
        private int resumedOn_;

        internal BodyCallAwaiter(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        internal string Awaited
        {
            get { return awaited_; }
        }

        internal string ResumedWhere
        {
            get { return resumedWhere_; }
        }

        internal int ResumedOn
        {
            get { return Volatile.Read(ref resumedOn_); }
        }

        protected override async Task RunAsync(RunContext context)
        {
            while (!Started)
            {
                await context.NextCycle();
            }
            WatchProbe(Held.DescribeAsync("control", false, TestOptions.CallDeadline), CallsFrame);
            string answer = await Held.DescribeAsync("x", false, TestOptions.CallDeadline);
            resumedWhere_ = StackShows(CallsFrame) ? "inside the completion" : "by the cycle hook";
            awaited_ = answer;
            Volatile.Write(ref resumedOn_, Environment.CurrentManagedThreadId);
        }

        protected override void Start()
        {
        }

        protected override void Settle()
        {
            if (ResumedOn != 0 && ProbeAnswered)
            {
                Done();
            }
        }
    }

    // Inside arrived's handler: NextCycle and a zero Delay, each awaited by a method of its own, so each says where
    // the code after it ran; and the first cycle that comes after the handler's.
    internal sealed class HandlerWaiter : RouteWatcher
    {
        private bool handlerWaited_;
        private long handlerCalledAt_;
        private long firstCycleAfterTheHandler_;
        private volatile string handlerWaits_;

        internal HandlerWaiter(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        internal long HandlerCalledAt
        {
            get { return Volatile.Read(ref handlerCalledAt_); }
        }

        internal long FirstCycleAfterTheHandler
        {
            get { return Volatile.Read(ref firstCycleAfterTheHandler_); }
        }

        internal string HandlerWaits
        {
            get { return handlerWaits_; }
        }

        protected override void Start()
        {
            Keep(Held.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) =>
            {
                if (!handlerWaited_)
                {
                    handlerWaited_ = true;
                    _ = WaitFromHandler();
                }
            }));
            Owner.WatcherReady();
        }

        protected override void Settle()
        {
            long called = HandlerCalledAt;
            long now = Context.Time.NanosecondsSinceEpoch;
            if (called != 0L && now > called && FirstCycleAfterTheHandler == 0L)
            {
                Volatile.Write(ref firstCycleAfterTheHandler_, now);
            }
            if (handlerWaits_ != null && FirstCycleAfterTheHandler != 0L && ProbeAnswered)
            {
                Done();
            }
        }

        private async Task WaitFromHandler()
        {
            try
            {
                Volatile.Write(ref handlerCalledAt_, Context.Time.NanosecondsSinceEpoch);
                WatchProbe(Context.NextCycle(), WaitsFrame);
                Task<string> next = WhereItEnded(Context.NextCycle());
                Task<string> none = WhereItEnded(Context.Delay(new Duration(0L)));
                handlerWaits_ = "NextCycle " + await next + ", Delay(0) " + await none;
            }
            catch (Exception e)
            {
                Fail(e.ToString());
            }
        }

        // The time of the cycle a wait ended in, and whether the code after it ran inside the loop that ends the waits.
        private static async Task<string> WhereItEnded(Task<Cycle> wait)
        {
            Cycle ended = await wait;
            bool inside = StackShows(WaitsFrame);
            return ended.Time.NanosecondsSinceEpoch + (inside ? " inside the loop that ends them" : " from the queue");
        }
    }

    // Reads its subscription and the held drone in the run-ended hook, once the run has shown both drones.
    internal sealed class RunEndReader : RouteWatcher
    {
        private volatile string atEnd_;
        private volatile string spreadAtEnd_;
        private volatile string callAtEnd_;
        private volatile string registrationAtEnd_;

        internal RunEndReader(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        internal string AtEnd
        {
            get { return atEnd_; }
        }

        internal string SpreadAtEnd
        {
            get { return spreadAtEnd_; }
        }

        internal string CallAtEnd
        {
            get { return callAtEnd_; }
        }

        internal string RegistrationAtEnd
        {
            get { return registrationAtEnd_; }
        }

        protected override void Start()
        {
            Done();
        }

        protected override void OnRunEnded()
        {
            ReadAtTheEnd();
            base.OnRunEnded();
        }

        private void ReadAtTheEnd()
        {
            try
            {
                Drone found;
                List<string> models = new List<string>();
                foreach (Drone.Row row in Drones.Rows)
                {
                    models.Add(row.Model.ToString());
                }
                models.Sort(StringComparer.Ordinal);
                List<string> objects = new List<string>();
                foreach (Drone drone in Drones.Objects)
                {
                    objects.Add(drone.Name + "=" + drone.Model);
                }
                objects.Sort(StringComparer.Ordinal);
                atEnd_ = "count " + Drones.Count + ", rows " + string.Join(" ", models) + ", objects "
                         + string.Join(" ", objects) + ", found "
                         + (Drones.TryGet("raised-0", out found) ? found.Name : "nothing") + ", kept " + Held.Name
                         + "=" + Held.Model + ", alive " + Held.IsAlive;
                Spread spread = Drones.Spread;
                spreadAtEnd_ = spread.Smallest.NanosecondsSinceEpoch == 0L && spread.Largest.NanosecondsSinceEpoch == 0L
                                   ? "none"
                                   : "some";
                Task<string> call = Held.DescribeAsync("x", false, TestOptions.CallDeadline);
                CallFailedException failed = call.Exception?.InnerException as CallFailedException;
                callAtEnd_ = failed == null ? call.Status.ToString() : failed.Reason.ToString();
                try
                {
                    Keep(Held.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) => { }));
                    registrationAtEnd_ = "taken";
                }
                catch (SenException e)
                {
                    registrationAtEnd_ = e.Kind.ToString();
                }
            }
            catch (Exception e)
            {
                atEnd_ = e.GetType().Name + ": " + e.Message;
            }
        }
    }

    // Registers on the held drone and tries to dispose the registration from a pool thread; keeps it and a call's
    // task past the run, for the test to dispose and withhold after the join.
    internal sealed class RegistrationKeeper : RouteWatcher
    {
        private IDisposable kept_;
        private Task<string> live_;
        private volatile string disposedDuringTheRun_;

        internal RegistrationKeeper(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        internal string DisposedDuringTheRun
        {
            get { return disposedDuringTheRun_; }
        }

        // Called by the test after the join, on its own thread: the registration this component never disposed.
        internal string DisposeAfterTheRun()
        {
            return Outcomes.Of(() => kept_.Dispose(), "nothing thrown");
        }

        // Called by the test after the join, on its own thread: a call's task, long since answered.
        internal string WithholdAfterTheRun()
        {
            return Outcomes.Of(() => Context.Withhold(live_), "nothing thrown");
        }

        protected override void Start()
        {
            // Kept off the list the run-ended hook disposes, so the release is what frees it.
            kept_ = Held.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) => { });
            IDisposable kept = kept_;
            disposedDuringTheRun_ = Task.Run(() => Outcomes.Of(() => kept.Dispose(), "nothing thrown")).Result;
            live_ = Held.DescribeAsync("x", false, TestOptions.CallDeadline);
        }

        protected override void Settle()
        {
            if (live_.IsCompleted)
            {
                Done();
            }
        }
    }

    // Withholds the task of a call through a handle that names no object, then a pending call's task from a pool
    // thread while the call is still pending, and writes down how that call ended.
    internal sealed class Withholder : RouteWatcher
    {
        private Task<string> live_;
        private volatile string withheldGone_;
        private volatile string offTheRunner_;
        private volatile string liveAnswer_;

        internal Withholder(string name, RaisingOwner owner)
            : base(name, owner)
        {
        }

        internal string WithheldGone
        {
            get { return withheldGone_; }
        }

        internal string OffTheRunner
        {
            get { return offTheRunner_; }
        }

        internal string LiveAnswer
        {
            get { return liveAnswer_; }
        }

        protected override void Start()
        {
            Task<string> gone = default(Drone).DescribeAsync("x", false, TestOptions.CallDeadline);
            withheldGone_ = Outcomes.Of(() => Context.Withhold(gone), "nothing thrown");
            live_ = Held.DescribeAsync("x", false, TestOptions.CallDeadline);
            Task<string> live = live_;
            RunContext context = Context;
            offTheRunner_ = Task.Run(() => Outcomes.Of(() => context.Withhold(live), "taken")).Result;
        }

        protected override void Settle()
        {
            if (live_.IsCompleted)
            {
                liveAnswer_ = Outcomes.Of(live_);
                Done();
            }
        }
    }
}
