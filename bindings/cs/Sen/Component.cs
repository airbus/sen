// === Component.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Sen.Impl;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// A component written in C#. Override the hooks you need; the kernel turns the cycles on a thread of its
    /// own. An exception you throw never reaches the C library: a throw fails the start or stops the kernel. What the
    /// component reads of its kernel is on the <see cref="RunContext"/> that OnRunStarting and RunAsync are handed.
    /// Log, IsLogged and RequestStop are here as well, for the hooks before the run, and work in every hook.
    /// </summary>
    public abstract class Component : IObjectHost
    {
        // The host whose hook or owned object's hook this thread is in, so an object built there, and a call or a
        // registration made there, finds its owner.
        [ThreadStatic]
        private static IObjectHost? current_;

        private readonly HostCore core_ = new HostCore();
        private NativeApi? api_;
        private IntPtr handle_;
        // The kernel RequestStop asks, set by Kernel.Create and cleared before the kernel is freed, under the lock, so a
        // stop asked from any thread reaches a kernel that is there or none.
        private readonly object kernelLock_ = new object();
        private IntPtr kernel_;
        private bool kernelGone_;
        // Set at the component's first hook: from then on the kernel has started, so one not running has stopped.
        private volatile bool started_;
        private int thread_;
        private RunContext? runContext_;
        private volatile bool failed_;
        // Whether a failure ended the run, which the line counting the work left behind says.
        private volatile bool endedByFailure_;
        // The body while it runs: started in the run-starting hook, looked at around OnCycle, null once it has ended.
        private Task? body_;
        // The first exception of the author's that failed this component, with the text Sen was given for it, so a
        // failed start can carry the exception and its stack; and when it came, among every component's first failure.
        private Exception? firstFailure_;
        private string? firstFailureText_;
        private long firstFailureOrder_;
        private static long failures_;

        // Rounds of posted work run before the run-ended hook: enough for an await that follows an await.
        private const int LastDrains = 8;

        // What a failure of the body is reported with, before its exception's kind and message.
        private const string BodyThrew = "RunAsync threw: ";

        /// <summary>A component with the options every one starts from: group one, at Sen's default rate.</summary>
        /// <param name="name">The name the kernel and its peers know the component by.</param>
        /// <exception cref="ArgumentException"><paramref name="name"/> is null or empty.</exception>
        protected Component(string name)
            : this(name, new ComponentOptions())
        {
        }

        /// <summary>A component with the given options: its group and its cycle time among them.</summary>
        /// <param name="name">The name the kernel and its peers know the component by.</param>
        /// <param name="options">The options, which the component copies; null gives the defaults.</param>
        /// <exception cref="ArgumentException"><paramref name="name"/> is null or empty.</exception>
        protected Component(string name, ComponentOptions? options)
        {
            if (string.IsNullOrEmpty(name))
            {
                throw new ArgumentException("a component needs a name", nameof(name));
            }
            Name = name;
            Options = options == null ? new ComponentOptions() : options.Copy();
            core_.Context.Dropped = () => OwnedHooks.LogLine(
                this, LogLevel.Warn, "work for " + Name + "'s thread, such as the code after an await, arrived after "
                                         + "its run ended and did not run; later work is dropped without another line");
        }

        /// <summary>The name this component was configured under.</summary>
        public string Name { get; }

        /// <summary>The cycle boundary this component is at. The author reads it off the context or the cycle.</summary>
        internal TimeStamp Time
        {
            get { return core_.Time; }
        }

        internal ComponentOptions Options { get; }

        /// <summary>The managed thread the run is on, recorded when the run starts. Zero before that.</summary>
        internal int RunnerThread
        {
            get { return Volatile.Read(ref thread_); }
        }

        internal IntPtr NativeHandle
        {
            get { return handle_; }
        }

        /// <summary>For tests only, which call the C library's host entries with it: the component as a host.</summary>
        internal IntPtr NativeHost
        {
            get { return core_.Native; }
        }

        /// <summary>What this component keeps for its objects: its queue, its handles, its reads, its host.</summary>
        internal HostCore Core
        {
            get { return core_; }
        }

        // The C library this component was attached to, whose entries a call and a registration need.
        internal NativeApi NativeApi
        {
            get { return Api(); }
        }

        /// <summary>
        /// Asks the kernel to stop, from any hook and any thread, as <see cref="Kernel.RequestStop"/> does. A stop
        /// asked during the start, from OnPreload, OnLoad or OnInit, is kept until the kernel can take it.
        /// </summary>
        /// <param name="exitCode">The exit code the kernel answers when this is the first stop asked.</param>
        /// <exception cref="SenException">
        /// State: no kernel has been created with this component yet, or its kernel has not been started.
        /// </exception>
        protected void RequestStop(int exitCode = 0)
        {
            lock (kernelLock_)
            {
                if (kernel_ == IntPtr.Zero)
                {
                    if (kernelGone_)
                    {
                        return;
                    }
                    throw new SenException(SenErrorKind.State, "this component is in no kernel: one is taken by Kernel.Create");
                }
                NativeApi api = Api();
                Status status = api.KernelRequestStop(kernel_, exitCode);
                // State: the kernel is not running. After the component's first hook it has started, so it has stopped.
                if (status != Status.State || !started_)
                {
                    Errors.Check(api, status, "asking the kernel to stop");
                }
            }
        }

        /// <summary>
        /// Writes one line to this component's own logger, which is named after it, as
        /// <see cref="RunContext.Log(LogLevel, string)"/> does. It is the logger of the hooks before the run,
        /// OnPreload, OnLoad and OnInit, and it works in every hook and from any thread.
        /// </summary>
        /// <param name="level">The line's level; <see cref="LogLevel.Off"/> writes nothing.</param>
        /// <param name="message">The line, written as given; not null.</param>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="level"/> is not a LogLevel value.</exception>
        /// <exception cref="ArgumentNullException"><paramref name="message"/> is null.</exception>
        /// <exception cref="SenException">State: the component has not been added to a configuration.</exception>
        protected void Log(LogLevel level, string message)
        {
            Log(level, Name, message);
        }

        /// <summary>Writes one line to a logger of your own naming, which Sen creates on first use.</summary>
        /// <param name="level">The line's level; <see cref="LogLevel.Off"/> writes nothing.</param>
        /// <param name="logger">The logger's name; not null.</param>
        /// <param name="message">The line, written as given; not null.</param>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="level"/> is not a LogLevel value.</exception>
        /// <exception cref="ArgumentNullException">
        /// <paramref name="logger"/> or <paramref name="message"/> is null.
        /// </exception>
        /// <exception cref="SenException">State: the component has not been added to a configuration.</exception>
        protected void Log(LogLevel level, string logger, string message)
        {
            Api();
            core_.Log(level, logger, message);
        }

        /// <summary>
        /// Whether a line at that level would be written to this component's logger, as
        /// <see cref="RunContext.IsLogged(LogLevel)"/> answers, in every hook and from any thread.
        /// </summary>
        /// <param name="level">The level to ask about.</param>
        /// <returns>
        /// <see langword="true"/> when a line at <paramref name="level"/> would be written; never for
        /// <see cref="LogLevel.Off"/>.
        /// </returns>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="level"/> is not a LogLevel value.</exception>
        /// <exception cref="SenException">State: the component has not been added to a configuration.</exception>
        protected bool IsLogged(LogLevel level)
        {
            return IsLogged(level, Name);
        }

        /// <summary>Whether a line at that level would be written to a logger of your own naming.</summary>
        /// <param name="level">The level to ask about.</param>
        /// <param name="logger">The logger's name; not null.</param>
        /// <returns>
        /// <see langword="true"/> when a line at <paramref name="level"/> would be written; never for
        /// <see cref="LogLevel.Off"/>.
        /// </returns>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="level"/> is not a LogLevel value.</exception>
        /// <exception cref="ArgumentNullException"><paramref name="logger"/> is null.</exception>
        /// <exception cref="SenException">State: the component has not been added to a configuration.</exception>
        protected bool IsLogged(LogLevel level, string logger)
        {
            Api();
            return core_.IsLogged(level, logger);
        }

        /// <summary>
        /// Called once, first, on a thread of the kernel, as C++'s preload: for what the component holds alone. A
        /// throw fails the start, as <see cref="Kernel.Start"/> says.
        /// </summary>
        protected virtual void OnPreload()
        {
        }

        /// <summary>
        /// Called once after OnPreload, on a thread of the kernel, as C++'s load. A throw fails the start, as
        /// <see cref="Kernel.Start"/> says.
        /// </summary>
        protected virtual void OnLoad()
        {
        }

        /// <summary>
        /// Called on a thread of the kernel until it answers <see cref="InitResult.Done"/>, as C++'s init;
        /// <see cref="InitResult.Delay"/> asks to be called again. Kernel.Start waits for every component's Done, and a
        /// throw fails the start, as <see cref="Kernel.Start"/> says.
        /// </summary>
        /// <returns>
        /// <see cref="InitResult.Done"/> once the component is initialised, or <see cref="InitResult.Delay"/> to be
        /// called again later. The default answers Done.
        /// </returns>
        protected virtual InitResult OnInit()
        {
            return InitResult.Done;
        }

        /// <summary>
        /// Called once on the component's own thread, before its first cycle: where it subscribes and publishes. A
        /// throw marks the component as failed and stops the kernel with exit code 1.
        /// </summary>
        /// <param name="context">
        /// The context of the component's run, the one RunAsync is handed, valid for the whole run.
        /// </param>
        protected virtual void OnRunStarting(RunContext context)
        {
        }

        /// <summary>
        /// The component's body, for work that waits. It starts on the component's own thread right after
        /// OnRunStarting, in the same hook. The default does nothing.
        /// </summary>
        /// <remarks>
        /// The code after each await made on that thread runs on that thread, whatever was awaited: before a later
        /// OnCycle, or inside OnCycle when OnCycle itself completes the task awaited. A body that ends leaves the
        /// component cycling. At the stop its waits are canceled and its catch and finally run before OnRunEnded; a
        /// cancellation then is not a failure, and a throw is logged.
        /// </remarks>
        /// <param name="context">
        /// The context OnRunStarting was handed, with <see cref="RunContext.NextCycle"/>,
        /// <see cref="RunContext.Delay"/> and <see cref="RunContext.Stopping"/>.
        /// </param>
        /// <returns>
        /// The body's task. A throw, or a task that is null, faults or is canceled before the stop, marks the component
        /// as failed and stops the kernel with exit code 1, as a throw from OnRunStarting or OnCycle does.
        /// </returns>
        protected virtual Task RunAsync(RunContext context)
        {
            return Task.CompletedTask;
        }

        /// <summary>
        /// Called once a cycle on the component's own thread, as the body of C++'s run loop. A throw marks the
        /// component as failed and stops the kernel with exit code 1.
        /// </summary>
        /// <param name="cycle">The cycle, with its time.</param>
        protected virtual void OnCycle(Cycle cycle)
        {
        }

        /// <summary>
        /// Called once on the component's own thread after its last cycle, as the kernel stops. A throw is logged and
        /// leaves the exit code as it is.
        /// </summary>
        protected virtual void OnRunEnded()
        {
        }

        /// <summary>
        /// Called once on a thread of the kernel after the component's thread has ended, as C++'s unload. A throw is
        /// logged.
        /// </summary>
        protected virtual void OnUnload()
        {
        }

        /// <summary>
        /// A last clean-up, run once after every component of the kernel has unloaded, whatever its group.
        /// Nothing of the component is reachable from here, as in OnUnload. A throw is logged.
        /// </summary>
        protected virtual void OnPostUnloadCleanup()
        {
        }

        internal void Attached(NativeApi api, IntPtr handle)
        {
            api_ = api;
            handle_ = handle;
            // The component as a host, borrowed for its life: every read and take of its objects goes through it.
            IntPtr host;
            Errors.Check(api, api.ComponentHost(handle, out host), "taking the component's host");
            core_.NativeApi = api;
            core_.Native = host;
        }

        /// <summary>Whether a configuration has taken this component: what it keeps of one run is not reset for another.</summary>
        internal bool WasAdded
        {
            get { return api_ != null; }
        }

        /// <summary>The host whose hook, or whose object's hook, this thread is in, or null outside every hook.</summary>
        internal static IObjectHost? CurrentHost
        {
            get { return current_; }
        }

        /// <summary>
        /// Enters a callback into this component's code on its thread, as its own hooks are entered: the context an
        /// await resumes on, the hook mark and the current component, each given back by Leave.
        /// </summary>
        internal Entered Enter()
        {
            return EnterHost(this, core_.Context);
        }

        /// <summary>
        /// Enters a delivery or a completion, which the library runs inside its drain: as Enter, under the drain's own
        /// context, so an await made in a hook is still resumed by the cycle hook, after the cycle's read.
        /// </summary>
        internal Entered EnterDrain()
        {
            return EnterHost(this, core_.DrainContext);
        }

        /// <summary>Enters a hook of a host's object, a component's or a pipeline's: the context, the hook mark, the host.</summary>
        internal static Entered EnterHost(IObjectHost host, SynchronizationContext context)
        {
            Entered entered = new Entered(SynchronizationContext.Current, HookThread.Enter(), current_);
            SynchronizationContext.SetSynchronizationContext(context);
            current_ = host;
            return entered;
        }

        internal static void Leave(in Entered entered)
        {
            current_ = entered.Host;
            HookThread.Leave(entered.WasInAHook);
            SynchronizationContext.SetSynchronizationContext(entered.Context);
        }

        NativeApi IObjectHost.NativeApi
        {
            get { return NativeApi; }
        }

        int IObjectHost.RunnerThread
        {
            get { return RunnerThread; }
        }

        /// <summary>The context handed to the run and to its owned objects' hooks; null before the run starts.</summary>
        RunContext IObjectHost.ContextForObjects
        {
            // Read only by an owned object's Registered, Update and Unregistered, which run once the run has started:
            // an object is published through a Source, which exists only from OnRunStarting on, after this is set.
            get { return runContext_!; }
        }

        Entered IObjectHost.Enter()
        {
            return Enter();
        }

        /// <summary>
        /// A failure of this component's code the kernel cannot be told any other way, whichever of its objects the
        /// hook was. The run ends with it: once it is recorded, the waits end, on the thread that reports.
        /// </summary>
        void IObjectHost.ReportFailure(IntPtr native, string what)
        {
            if (api_ != null && handle_ != IntPtr.Zero)
            {
                RecordAndEndTheRun(what, true);
            }
        }

        /// <summary>
        /// Queues work for this component's thread, run before its next cycle; dropped once the release at the stop
        /// has run.
        /// </summary>
        void IObjectHost.HandToRunner(SendOrPostCallback work, object? state)
        {
            if (core_.ReleaseHasRun)
            {
                return;
            }
            core_.Context.Post(work, state);
        }

        HostCore IObjectHost.Core
        {
            get { return core_; }
        }

        Entered IObjectHost.EnterDrain()
        {
            return EnterDrain();
        }

        /// <summary>Whether a hook or a handler of this component has thrown: none of its handlers runs after that.</summary>
        bool IObjectHost.HasFailed
        {
            get { return HasFailed; }
        }

        /// <summary>Takes a disposable handed to the author, released at the stop if the author does not.</summary>
        void IObjectHost.Track(IDisposable handle)
        {
            core_.Track(handle);
        }

        /// <summary>Drops one the author disposed, so a long run does not accumulate them.</summary>
        void IObjectHost.Untrack(IDisposable handle)
        {
            core_.Untrack(handle);
        }

        void IObjectHost.RequestStop(int exitCode)
        {
            RequestStop(exitCode);
        }

        /// <summary>
        /// The kernel this component belongs to, so RequestStop has something to ask: set when the kernel is taken, and
        /// cleared before its disposal frees it. A refused release gives it back.
        /// </summary>
        internal void AttachedToKernel(IntPtr kernel)
        {
            lock (kernelLock_)
            {
                kernel_ = kernel;
                kernelGone_ = kernel == IntPtr.Zero;
            }
        }

        /// <summary>For tests only: how many handles the release at the stop released; zero when the author disposed them.</summary>
        internal int ReleasedAtStop
        {
            get { return core_.ReleasedAtStop; }
        }

        /// <summary>For tests only: the thread the release at the stop first ran on, the runner unless no hook fired.</summary>
        internal int ReleaseThread
        {
            get { return core_.ReleaseThread; }
        }

        /// <summary>
        /// Releases what the author did not: after OnRunEnded on the runner, or at the join for a component no
        /// managed hook fired for or one that failed. Then the queue closes.
        /// </summary>
        internal void ReleaseHandles()
        {
            try
            {
                core_.ReleaseHandles();
            }
            finally
            {
                CloseQueue();
            }
        }

        /// <summary>What Enter replaced on this thread, which Leave puts back.</summary>
        internal readonly struct Entered
        {
            internal Entered(SynchronizationContext? context, bool wasInAHook, IObjectHost? host)
            {
                Context = context;
                WasInAHook = wasInAHook;
                Host = host;
            }

            internal SynchronizationContext? Context { get; }

            internal bool WasInAHook { get; }

            internal IObjectHost? Host { get; }
        }

        /// <summary>Gives the library's component handle back. Its free callback then lets this object go.</summary>
        internal void Release()
        {
            IntPtr handle = handle_;
            handle_ = IntPtr.Zero;
            core_.Detach();  // its host goes with it, once no stop asked from another thread is using it
            if (handle != IntPtr.Zero && api_ != null)
            {
                api_.ComponentRelease(handle);
            }
        }

        /// <summary>
        /// Whether this component's release at the stop has run: nothing it handed out is live after.
        /// </summary>
        internal bool ReleaseHasRun
        {
            get { return core_.ReleaseHasRun; }
        }

        /// <summary>Whether a hook or a handler of this component has thrown.</summary>
        internal bool HasFailed
        {
            get { return failed_ || core_.HasKeptFailure; }
        }

        internal Status EnterHook(IntPtr component, HookKind kind)
        {
            // Marked for the same frame as the context: the kernel's blocking entries are refused on both
            // threads a hook is entered on, and Kernel.Dispose reads this before it calls anything.
            Entered entered = Enter();
            bool inTheRun = kind == HookKind.RunStarting || kind == HookKind.Cycle;
            try
            {
                Exception? kept = core_.TakeKeptFailure();
                if (kept != null)
                {
                    return Fail(kept, "a handler threw: ", inTheRun);
                }
                string? bodyFailure = Run(component, kind);
                return bodyFailure == null ? Status.Ok : Fail(bodyFailure, inTheRun);
            }
            catch (Exception failure)
            {
                return Fail(failure, string.Empty, inTheRun);
            }
            finally
            {
                Leave(in entered);
            }
        }

        internal Pass EnterInit(IntPtr component, out long retryAfterNs)
        {
            retryAfterNs = 0L;
            Entered entered = Enter();
            try
            {
                handle_ = component;
                InitResult result = OnInit();
                if (result.IsDone)
                {
                    return Pass.Done;
                }
                retryAfterNs = result.RetryAfter.Nanoseconds;
                return Pass.NotDone;
            }
            catch (Exception failure)
            {
                Fail(failure, string.Empty, false);
                return Pass.Failed;
            }
            finally
            {
                Leave(in entered);
            }
        }

        // Runs the hook and answers the body's failure the hook reports, or null.
        private string? Run(IntPtr component, HookKind kind)
        {
            handle_ = component;
            started_ = true;
            switch (kind)
            {
                case HookKind.Preload:
                    OnPreload();
                    return null;
                case HookKind.Load:
                    OnLoad();
                    return null;
                case HookKind.RunStarting:
                    // The runner exists here and not before, so this is where the thread every later check
                    // compares against is recorded.
                    Volatile.Write(ref thread_, Environment.CurrentManagedThreadId);
                    RunContext context = new RunContext(this);
                    runContext_ = context;
                    core_.StartingRun = true;
                    try
                    {
                        OnRunStarting(context);
                        return StartBody(context);
                    }
                    finally
                    {
                        core_.StartingRun = false;
                    }
                case HookKind.Cycle:
                    return TurnCycle();
                case HookKind.RunEnded:
                    EndRun();
                    return null;
                case HookKind.Unload:
                    OnUnload();
                    return null;
                case HookKind.PostUnloadCleanup:
                    OnPostUnloadCleanup();
                    return null;
                default:
                    throw new InvalidOperationException("unknown hook " + kind);
            }
        }

        // The body starts after OnRunStarting, in its hook. One that has failed by its first await fails the start.
        private string? StartBody(RunContext context)
        {
            Task body;
            try
            {
                body = RunAsync(context);
            }
            catch (Exception failure)
            {
                return BodyThrew + Errors.TextOf(failure);
            }
            if (body == null)
            {
                return "RunAsync returned null: return Task.CompletedTask when there is nothing to await";
            }
            body_ = body;
            return BodyFailure();
        }

        // The rows advance before the waits end and the queue drains, so the code after an await reads this cycle's
        // rows too. A body that has failed by then fails the cycle in place of OnCycle, and one that OnCycle resumed
        // and that failed inside it fails the cycle too.
        private string? TurnCycle()
        {
            core_.AdvanceReads();
            core_.ReleaseCycleWaits();
            core_.Context.Drain();
            string? bodyFailure = BodyFailure();
            if (bodyFailure != null)
            {
                return bodyFailure;
            }
            OnCycle(new Cycle(Time));
            return BodyFailure();
        }

        // The library released the subscriptions before this hook: each keeps its last rows, its objects gone. The
        // waits end first, so the body's catch and finally run in the rounds of posted work; then OnRunEnded makes the
        // author's own disposals, and what was forgotten is released last. OnRunEnded and the release each run if the
        // step before throws; a throw while the waits end skips the rounds, and the close counts their work.
        private void EndRun()
        {
            core_.EndReads();
            try
            {
                try
                {
                    core_.CancelWaits(LogStopFailure);
                    core_.DrainRounds(LastDrains, LogStopFailure);
                    ReportBodyAtTheStop();
                }
                finally
                {
                    OnRunEnded();
                }
            }
            finally
            {
                ReleaseHandles();
            }
        }

        // The failure of a body that has ended, or null while it runs and after it ran to completion.
        private string? BodyFailure()
        {
            Task? body = body_;
            if (body == null || !body.IsCompleted)
            {
                return null;
            }
            body_ = null;
            Exception? thrown = Thrown(body);
            return thrown == null ? null : BodyThrew + Errors.TextOf(thrown);
        }

        // At the stop the body's cancellation is quiet and its throw is logged: the exit code is the stop's.
        private void ReportBodyAtTheStop()
        {
            Task? body = body_;
            if (body != null && body.IsCanceled)
            {
                body_ = null;
                return;
            }
            string? bodyFailure = BodyFailure();
            if (bodyFailure != null)
            {
                OwnedHooks.LogLine(this, LogLevel.Error, "as " + Name + "'s run ended, " + bodyFailure);
            }
        }

        private void LogStopFailure(Exception failure)
        {
            OwnedHooks.LogLine(this, LogLevel.Error,
                               "work for " + Name + " threw as its run ended: " + Errors.TextOf(failure));
        }

        // The waits end, if neither the run-ended hook nor a failure ended them, and the queue closes: what is still in
        // it is counted in one line, and later work is dropped.
        private void CloseQueue()
        {
            // Entered as a hook is: at the join, the code after an await that resumes inline runs here.
            Entered entered = EnterDrain();
            try
            {
                core_.CancelWaits(LogStopFailure);
            }
            finally
            {
                Leave(in entered);
            }
            int dropped = core_.Context.Close();
            if (dropped > 0)
            {
                OwnedHooks.LogLine(this, LogLevel.Warn, dropped + " piece(s) of work queued for " + Name
                                                            + " did not run: "
                                                            + (endedByFailure_ ? "it failed" : "its run had ended"));
            }
        }

        // What awaiting an ended task throws: a fault's own exception or its cancellation's, or null.
        private static Exception? Thrown(Task ended)
        {
            try
            {
                ended.GetAwaiter().GetResult();
            }
            catch (Exception failure)
            {
                return failure;
            }
            return null;
        }

        private Status Fail(Exception failure, string where, bool inTheRun)
        {
            string text = where + Errors.TextOf(failure);
            if (Interlocked.CompareExchange(ref firstFailure_, failure, null) == null)
            {
                firstFailureText_ = text;
                Volatile.Write(ref firstFailureOrder_, Interlocked.Increment(ref failures_));
            }
            return Fail(text, inTheRun);
        }

        /// <summary>
        /// The author's exception behind a failure Sen reported with this message: this component's first, when the
        /// message carries its text. Order answers when it came among every component's first failure; zero for none.
        /// </summary>
        internal Exception? FailureBehind(string message, out long order)
        {
            order = Volatile.Read(ref firstFailureOrder_);
            string? text = firstFailureText_;
            if (order == 0L || text == null || message == null || message.IndexOf(text, StringComparison.Ordinal) < 0)
            {
                order = 0L;
                return null;
            }
            return firstFailure_;
        }

        // A hook's failure. The library reads the text the hook returns with and reports the component failed; the
        // exception itself stays here. The text is set last, as a callback on Stopping may call the library, which
        // replaces it.
        private Status Fail(string text, bool inTheRun)
        {
            failed_ = true;
            RecordAndEndTheRun(text, inTheRun);
            NativeApi? api = api_;
            if (api != null)
            {
                api.SetLastError(Memory.NulTerminatedUtf8(text));
            }
            return Status.Internal;
        }

        // A failure that ends the run: recorded when asked, then the waits end on this thread. Recorded first, so the
        // library keeps this failure and its stop with exit code 1 before a callback on Stopping can fail or stop. Only
        // RunStarting and Cycle record a hook's own failure here: the library records the start-up hooks' once they
        // return, and logs those from RunEnded on.
        private void RecordAndEndTheRun(string text, bool record)
        {
            NativeApi? api = api_;
            if (record && api != null && handle_ != IntPtr.Zero)
            {
                api.ComponentReportFailure(handle_, Memory.NulTerminatedUtf8(text));
            }
            if (core_.CancelWaits(LogStopFailure))
            {
                endedByFailure_ = true;
            }
        }

        private NativeApi Api()
        {
            NativeApi? api = api_;
            if (api == null)
            {
                throw new SenException(SenErrorKind.State, "this component has not been added to a configuration");
            }
            return api;
        }
    }
}
