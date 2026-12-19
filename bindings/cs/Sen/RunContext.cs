// === RunContext.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// What a component is handed as its run starts, and what an object it hosts is handed in its hooks: the reads,
    /// the sources and subscriptions it may take, the waits for a later cycle and the stop's token. An object a
    /// pipeline built from YAML is handed one too, on the pipeline's thread, from its Registered on. A generated
    /// Name.Subscribe takes it to open a subscription.
    /// </summary>
    /// <remarks>
    /// Its reads of the kernel, <see cref="Source(string)"/>, <see cref="NextCycle"/> and <see cref="Delay"/> are for
    /// its host's thread while the run is live: a component's, from OnRunStarting until its last cycle, or a
    /// pipeline's, from an object's Registered through its Unregistered. A pipeline's object reads <see cref="Time"/>,
    /// <see cref="StartTime"/>, <see cref="TargetCycleTime"/>, <see cref="StopRequested"/>,
    /// <see cref="ImportedPackages"/>, <see cref="LoadedComponents"/> and <see cref="TransportProtocolVersion"/> from
    /// its first Update on.
    /// </remarks>
    public sealed class RunContext
    {
        private readonly IObjectHost host_;

        internal RunContext(Component component)
        {
            host_ = component;
        }

        internal RunContext(PipelineHost host)
        {
            host_ = host;
        }

        /// <summary>The cycle boundary its host is at.</summary>
        /// <exception cref="WrongThreadException">Read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State for a pipeline's object before its first Update, or once the kernel is disposed; Detached once the run
        /// has ended.
        /// </exception>
        public TimeStamp Time
        {
            get { return host_.Core.Time; }
        }

        /// <summary>
        /// The instant its host's run began, on the clock <see cref="Time"/> reads, as C++'s getStartTime(): zero under
        /// virtual time unless the component's options set <see cref="ComponentOptions.RealTimeOnly"/>.
        /// </summary>
        /// <exception cref="WrongThreadException">Read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State for a pipeline's object before its first Update, or once the kernel is disposed; Detached once the run
        /// has ended.
        /// </exception>
        public TimeStamp StartTime
        {
            get { return host_.Core.StartTime; }
        }

        /// <summary>
        /// The period its host's cycles run at: for a component, the one its options named or Sen's default; for a
        /// pipeline's object, its pipeline's. Null when its host has no cycles.
        /// </summary>
        /// <exception cref="WrongThreadException">Read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State for a pipeline's object before its first Update, or once the kernel is disposed; Detached once the run
        /// has ended.
        /// </exception>
        public Duration? TargetCycleTime
        {
            get { return host_.Core.TargetCycleTime; }
        }

        /// <summary>Whether a stop has been asked for, so a long cycle can cut its work short.</summary>
        /// <exception cref="WrongThreadException">Read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State for a pipeline's object before its first Update, or once the kernel is disposed; Detached once the run
        /// has ended.
        /// </exception>
        public bool StopRequested
        {
            get { return host_.Core.StopRequested; }
        }

        /// <summary>Whether the kernel runs on virtual time, not on the clock on the wall.</summary>
        /// <exception cref="WrongThreadException">Read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State once the kernel is disposed; Detached once the run has ended.
        /// </exception>
        public bool IsVirtualTime
        {
            get { return host_.Core.IsVirtualTime; }
        }

        /// <summary>
        /// The sessions detected so far, those this process opened included, and so the kernel's own, "local". Each
        /// call asks the kernel again, as the list grows while the kernel runs; avoid it in per-cycle code.
        /// </summary>
        /// <returns>The names of the sessions detected so far.</returns>
        /// <exception cref="WrongThreadException">Called off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State once the kernel is disposed; Detached once the run has ended.
        /// </exception>
        public IReadOnlyList<string> GetSessions()
        {
            return host_.Core.ReadSessions();
        }

        /// <summary>
        /// The bus addresses the configuration named, each as "session.bus", the form <see cref="Source(string)"/>
        /// takes. Read from the kernel once, on first use on its host's thread, and kept: the list does not change.
        /// </summary>
        /// <exception cref="WrongThreadException">First read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State when first read once the kernel is disposed; Detached when first read once the run has ended.
        /// </exception>
        public IReadOnlyList<string> ConfiguredBuses
        {
            get { return host_.Core.ConfiguredBuses; }
        }

        /// <summary>The application name the configuration gave the kernel, empty when it gave none.</summary>
        /// <exception cref="WrongThreadException">Read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State once the kernel is disposed; Detached once the run has ended.
        /// </exception>
        public string ApplicationName
        {
            get { return host_.Core.ApplicationName; }
        }

        /// <summary>The configuration file the kernel was built from, empty for a kernel configured from code.</summary>
        /// <exception cref="WrongThreadException">Read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State once the kernel is disposed; Detached once the run has ended.
        /// </exception>
        public string ConfigurationFilePath
        {
            get { return host_.Core.ConfigurationFilePath; }
        }

        /// <summary>
        /// What the pipeline components imported, with each package's build identity. Read once and kept, as
        /// <see cref="ConfiguredBuses"/> is.
        /// </summary>
        /// <exception cref="WrongThreadException">First read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State when first read by a pipeline's object before its first Update, or once the kernel is disposed;
        /// Detached when first read once the run has ended.
        /// </exception>
        public IReadOnlyList<ComponentInfo> ImportedPackages
        {
            get { return host_.Core.ImportedPackages; }
        }

        /// <summary>
        /// Every component the kernel loaded, its host's own component included, excluding pipeline components and the
        /// kernel's own. Read once and kept, as <see cref="ConfiguredBuses"/> is.
        /// </summary>
        /// <exception cref="WrongThreadException">First read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State when first read by a pipeline's object before its first Update, or once the kernel is disposed;
        /// Detached when first read once the run has ended.
        /// </exception>
        public IReadOnlyList<ComponentInfo> LoadedComponents
        {
            get { return host_.Core.LoadedComponents; }
        }

        /// <summary>The transport protocol's version, or null for a kernel that talks only to itself.</summary>
        /// <exception cref="WrongThreadException">Read off its host's thread.</exception>
        /// <exception cref="SenException">
        /// State for a pipeline's object before its first Update, or once the kernel is disposed; Detached once the run
        /// has ended.
        /// </exception>
        public uint? TransportProtocolVersion
        {
            get { return host_.Core.TransportProtocolVersion; }
        }

        /// <summary>
        /// Canceled as the run ends. A callback registered on it runs on the thread that cancels it. Readable from any
        /// thread, so work handed to another thread can watch it.
        /// </summary>
        /// <remarks>
        /// <list type="bullet">
        /// <item><description>At a component's stop it is canceled on the component's own thread, and the code still
        /// waiting there gets a last chance to run, before OnRunEnded.</description></item>
        /// <item><description>A pipeline's object has it canceled on the pipeline's thread when its pipeline removes
        /// it, at a stop or during the run, and its code still waiting gets that chance before
        /// Unregistered.</description></item>
        /// <item><description>A pipeline's object never removed has it canceled at the kernel's join, on the thread
        /// that joins, and its code still waiting does not run.</description></item>
        /// <item><description>A component that fails, a throw from OnRunStarting included, has it canceled where the
        /// failure happens, and its code still waiting does not run, unless the failure comes as the stop releases its
        /// objects.</description></item>
        /// </list>
        /// </remarks>
        public CancellationToken Stopping
        {
            get { return host_.Core.Stopping; }
        }

        /// <summary>The host, for a subscription: a component, or the pipeline's host of the object it built.</summary>
        internal IObjectHost Owner
        {
            get { return host_; }
        }

        /// <summary>
        /// A task that completes at its host's next cycle: called during a cycle, from whichever hook, in the cycle
        /// after; called before the host's first cycle, in that first cycle.
        /// </summary>
        /// <remarks>
        /// Before the first cycle means in OnRunStarting and, for a pipeline's object, anywhere before its first
        /// Update: in Registered, or in a handler or method body that runs before that Update. The code after an await
        /// of it runs from the queue, after that cycle's rows have advanced and before OnCycle, or before the Update of
        /// a pipeline's object, so it reads that cycle's rows.
        /// </remarks>
        /// <returns>
        /// A task that completes with that cycle, or is canceled as the run ends, when <see cref="Stopping"/> is. Once
        /// the run has ended, from any thread, a task already canceled.
        /// </returns>
        /// <exception cref="WrongThreadException">Called off its host's thread while the run is live.</exception>
        public Task<Cycle> NextCycle()
        {
            RefuseOtherThreadsWhileLive(nameof(NextCycle));
            return host_.Core.NextCycle();
        }

        /// <summary>
        /// A task that completes on Sen's clock, virtual time included: at the first cycle whose time is at least this
        /// cycle's time plus the duration, never in the cycle it is called in.
        /// </summary>
        /// <remarks>
        /// A zero duration completes at the next cycle. The code after an await of it runs where it would after
        /// <see cref="NextCycle"/>. A pipeline's object has no time before its first Update, so it may call this from
        /// that Update on, as it may read <see cref="Time"/>.
        /// </remarks>
        /// <param name="duration">How long to wait, zero or more.</param>
        /// <returns>
        /// A task that completes with the cycle it waited for, or is canceled as the run ends, when
        /// <see cref="Stopping"/> is. Once the run has ended, from any thread, a task already canceled.
        /// </returns>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="duration"/> is negative.</exception>
        /// <exception cref="WrongThreadException">Called off its host's thread while the run is live.</exception>
        /// <exception cref="SenException">State: a pipeline's object called it before its first Update.</exception>
        public Task<Cycle> Delay(Duration duration)
        {
            if (duration.Nanoseconds < 0L)
            {
                throw new ArgumentOutOfRangeException(nameof(duration), duration, "a delay cannot be negative");
            }
            RefuseOtherThreadsWhileLive(nameof(Delay));
            return host_.Core.Delay(duration);
        }

        /// <summary>
        /// The bus at a "session.bus" address, joined for its host. A subscription needs none: it opens on the bus its
        /// query names.
        /// </summary>
        /// <param name="address">
        /// The bus, as "session.bus", such as one of <see cref="ConfiguredBuses"/>; not null.
        /// </param>
        /// <returns>The source, which the host releases as its run ends unless it is disposed first.</returns>
        /// <exception cref="ArgumentNullException"><paramref name="address"/> is null.</exception>
        /// <exception cref="WrongThreadException">Called off its host's thread.</exception>
        /// <exception cref="SenException">
        /// Refused: <paramref name="address"/> is not a session and a bus joined by a '.'. Detached or State: the run
        /// has ended, or a pipeline's object called it outside its Registered life. Internal: Sen could not give the
        /// source.
        /// </exception>
        public Source Source(string address)
        {
            if (address == null)
            {
                throw new ArgumentNullException(nameof(address));
            }
            return host_.Core.TakeSource(host_, address);
        }

        /// <summary>
        /// Asks the kernel to stop, from any thread, as <see cref="Kernel.RequestStop"/> does. For a component it is
        /// the component's own RequestStop.
        /// </summary>
        /// <param name="exitCode">The exit code the kernel answers when this is the first stop asked.</param>
        public void RequestStop(int exitCode = 0)
        {
            host_.RequestStop(exitCode);
        }

        /// <summary>
        /// Writes one line to its host's logger, which is named after it: for a component, its own logger, as the
        /// component's Log writes. From any thread.
        /// </summary>
        /// <param name="level">The line's level; <see cref="LogLevel.Off"/> writes nothing.</param>
        /// <param name="message">The line, written as given; not null.</param>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="level"/> is not a LogLevel value.</exception>
        /// <exception cref="ArgumentNullException"><paramref name="message"/> is null.</exception>
        public void Log(LogLevel level, string message)
        {
            host_.Core.Log(level, host_.Name, message);
        }

        /// <summary>Writes one line to a logger of your own naming, which Sen creates on first use.</summary>
        /// <param name="level">The line's level; <see cref="LogLevel.Off"/> writes nothing.</param>
        /// <param name="logger">The logger's name; not null.</param>
        /// <param name="message">The line, written as given; not null.</param>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="level"/> is not a LogLevel value.</exception>
        /// <exception cref="ArgumentNullException">
        /// <paramref name="logger"/> or <paramref name="message"/> is null.
        /// </exception>
        public void Log(LogLevel level, string logger, string message)
        {
            host_.Core.Log(level, logger, message);
        }

        /// <summary>
        /// Whether a line at that level would be written to its host's logger, from any thread. Ask before building a
        /// message that costs something: a line below the logger's level is dropped, and the string built for it is
        /// wasted.
        /// </summary>
        /// <param name="level">The level to ask about.</param>
        /// <returns>
        /// <see langword="true"/> when a line at <paramref name="level"/> would be written; never for
        /// <see cref="LogLevel.Off"/>.
        /// </returns>
        /// <exception cref="ArgumentOutOfRangeException"><paramref name="level"/> is not a LogLevel value.</exception>
        public bool IsLogged(LogLevel level)
        {
            return host_.Core.IsLogged(level, host_.Name);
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
        public bool IsLogged(LogLevel level, string logger)
        {
            return host_.Core.IsLogged(level, logger);
        }

        /// <summary>
        /// Declines a call's answer: Sen runs the work to its end and the completion is never delivered. The
        /// task completes as canceled. A call already answered is left as it is.
        /// </summary>
        /// <param name="task">The task of a call or a request; not null.</param>
        /// <exception cref="ArgumentNullException"><paramref name="task"/> is null.</exception>
        /// <exception cref="ArgumentException">
        /// <paramref name="task"/> is not the task of a Sen call or request.
        /// </exception>
        /// <exception cref="WrongThreadException">
        /// Called off the thread of the host that made the call, where its answer arrives, while that host's run is
        /// live.
        /// </exception>
        public void Withhold(Task task)
        {
            if (task == null)
            {
                throw new ArgumentNullException(nameof(task));
            }
            // The call is the task's own state, so a withhold needs no table beside the C library's.
            Interop.CallRecord? call = task.AsyncState as Interop.CallRecord;
            if (call == null)
            {
                throw new ArgumentException(
                    "this task is not a Sen call's; only a call or a request may be withheld", nameof(task));
            }
            // After the release every call has ended: nothing is left to withhold, from any thread.
            if (host_.Core.ReleaseHasRun)
            {
                return;
            }
            // Off the thread of the host that made the call, the answer can arrive between the look at the call and
            // the withhold of it.
            int runner = (call.Owner ?? host_).RunnerThread;
            if (runner != 0 && Environment.CurrentManagedThreadId != runner)
            {
                throw new WrongThreadException(
                    "a call is withheld on the thread of the host that made it, where its answer arrives; this is thread "
                    + Environment.CurrentManagedThreadId + " and that thread is " + runner);
            }
            call.Withhold();
        }

        // The waits are kept where only the host's thread reads them while the run is live. Once it has ended there is
        // nothing to keep, and any thread is answered a canceled task.
        private void RefuseOtherThreadsWhileLive(string what)
        {
            if (host_.Core.Stopping.IsCancellationRequested)
            {
                return;
            }
            int runner = host_.RunnerThread;
            if (Environment.CurrentManagedThreadId != runner)
            {
                throw new WrongThreadException(
                    what + " is called on its host's thread, where the wait ends; this is thread "
                    + Environment.CurrentManagedThreadId + " and that thread is " + runner);
            }
        }
    }
}
