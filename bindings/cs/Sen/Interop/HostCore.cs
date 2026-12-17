// === HostCore.cs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Sen.Impl;

namespace Sen.Interop
{
    /// <summary>What a host keeps for its objects, a component's and a pipeline's alike: the queue its awaits resume on
    /// and the drain's context over it, what the author may forget, the reads each cycle advances, the waits for a
    /// later cycle and the stop's token, a handler's kept failure, and the library's host handle.
    /// </summary>
    internal sealed class HostCore
    {
        // In the order taken, and indexed by identity, so an author's Dispose does not search the list.
        private readonly object held_ = new object();
        private readonly LinkedList<IDisposable> heldHandles_ = new LinkedList<IDisposable>();
        private readonly Dictionary<IDisposable, LinkedListNode<IDisposable>> handleNodes_ =
            new Dictionary<IDisposable, LinkedListNode<IDisposable>>(SameObject.Instance);
        // Filled before the run or on its thread, walked on its thread, and emptied by the release once the thread
        // has stopped, so it takes no lock.
        private readonly List<ICycleRead> reads_ = new List<ICycleRead>();
        // The waits, kept as the reads are: made and ended on the host's thread, or ended once that thread has stopped.
        // They run from the latest due to the next one due, so a cycle looks only at the end; the second list is where
        // the ones ending wait while they complete.
        private readonly CancellationTokenSource stopping_ = new CancellationTokenSource();
        private readonly List<CycleWait> waits_ = new List<CycleWait>();
        private readonly List<TaskCompletionSource<Cycle>> ending_ = new List<TaskCompletionSource<Cycle>>();
        // A third context over the queue, current only while the waits end. An await made under either of the other
        // two is then queued and never resumed inside that loop; one made with ConfigureAwait(false) goes to the thread
        // pool, as .NET runs such code inline only while no context, or the default one, is current.
        private readonly RunnerContext endingContext_;
        private int releasedAtStop_;
        private int releaseThread_;
        private Exception? keptFailure_;
        // Read once on first use: the configuration's buses, Sen's list of imports and the loaded components do not
        // change while the host runs.
        private IReadOnlyList<string>? configuredBuses_;
        private IReadOnlyList<ComponentInfo>? importedPackages_;
        private IReadOnlyList<ComponentInfo>? loadedComponents_;
        // Held around a stop asked from any thread and around the host's release, so a stop never reaches a freed host.
        private readonly object nativeLock_ = new object();
        private IntPtr native_;

        internal HostCore()
        {
            Context = new RunnerContext();
            DrainContext = new RunnerContext(Context);
            endingContext_ = new RunnerContext(Context);
        }

        /// <summary>What an await made in a hook resumes on: drained before the next cycle's hook.</summary>
        internal RunnerContext Context { get; }

        /// <summary>The context a delivery or a completion runs under, inside the drain, over the same queue.</summary>
        internal RunnerContext DrainContext { get; }

        /// <summary>The library's host handle: a component's, borrowed for its life, or a pipeline owner's.</summary>
        internal IntPtr Native
        {
            get { return Volatile.Read(ref native_); }
            set { Volatile.Write(ref native_, value); }
        }

        /// <summary>
        /// Gives the host handle up before the library frees it, once no stop asked from another thread is using it.
        /// Answers the handle it held.
        /// </summary>
        internal IntPtr Detach()
        {
            lock (nativeLock_)
            {
                IntPtr native = native_;
                Native = IntPtr.Zero;
                return native;
            }
        }

        /// <summary>Takes a disposable handed to the author, released at the stop if the author does not.</summary>
        internal void Track(IDisposable handle)
        {
            lock (held_)
            {
                if (!handleNodes_.ContainsKey(handle))
                {
                    handleNodes_.Add(handle, heldHandles_.AddLast(handle));
                }
            }
        }

        /// <summary>Drops one the author disposed, so a long run does not accumulate them.</summary>
        internal void Untrack(IDisposable handle)
        {
            lock (held_)
            {
                LinkedListNode<IDisposable>? node;
                if (handleNodes_.TryGetValue(handle, out node))
                {
                    handleNodes_.Remove(handle);
                    heldHandles_.Remove(node);
                }
            }
        }

        /// <summary>For tests only, through Component: how many handles the release at the stop released.</summary>
        internal int ReleasedAtStop
        {
            get { lock (held_) { return releasedAtStop_; } }
        }

        /// <summary>For tests only, through Component: the thread the release at the stop first ran on; zero before.</summary>
        internal int ReleaseThread
        {
            get { lock (held_) { return releaseThread_; } }
        }

        /// <summary>Whether the release at the stop has run: nothing the host handed out is live after it.</summary>
        internal bool ReleaseHasRun
        {
            get { lock (held_) { return releaseThread_ != 0; } }
        }

        /// <summary>
        /// Releases at the stop what the author did not. Emptying the list under the lock makes it once, on any thread.
        /// </summary>
        internal void ReleaseHandles()
        {
            IDisposable[] handles;
            lock (held_)
            {
                // Recorded at the first release and not overwritten: a kernel's join runs one for every component,
                // so a release that has already happened on the runner would otherwise read as the join's.
                if (releaseThread_ == 0)
                {
                    releaseThread_ = Environment.CurrentManagedThreadId;
                }
                handles = new IDisposable[heldHandles_.Count];
                heldHandles_.CopyTo(handles, 0);
                heldHandles_.Clear();
                handleNodes_.Clear();
                releasedAtStop_ += handles.Length;
            }
            List<Exception>? failures = null;
            foreach (IDisposable handle in handles)
            {
                try
                {
                    // The release is not the author, so it does not meet the author's thread rule. A registration's
                    // detached handle is released from any thread; a subscription or a source is only dropped.
                    IReleasedAtStop? released = handle as IReleasedAtStop;
                    if (released != null)
                    {
                        released.ReleaseAtStop();
                    }
                    else
                    {
                        handle.Dispose();
                    }
                }
                catch (Exception failure)
                {
                    // The rest of the list is still released: it has been taken off already, so a throw here would
                    // strand every handle after this one with nothing left holding a reference.
                    failures = failures ?? new List<Exception>();
                    failures.Add(failure);
                }
            }
            if (failures != null)
            {
                throw new AggregateException("releasing what the author did not", failures);
            }
        }

        /// <summary>A subscription built over this host, advanced from the next cycle on.</summary>
        internal void Opened(ICycleRead read)
        {
            reads_.Add(read);
        }

        /// <summary>A subscription disposed or dropped, so a store the C library has freed is never read.</summary>
        internal void Closed(ICycleRead read)
        {
            reads_.Remove(read);
        }

        /// <summary>Every read moves to this cycle's rows, before the drain and the hook.</summary>
        internal void AdvanceReads()
        {
            for (int i = 0; i < reads_.Count; i++)
            {
                reads_[i].Advance();
            }
        }

        /// <summary>The library released the subscriptions: each keeps its last rows, its objects gone.</summary>
        internal void EndReads()
        {
            for (int i = 0; i < reads_.Count; i++)
            {
                reads_[i].RunEnded();
            }
        }

        /// <summary>Canceled as the run ends, before the last rounds of queued work.</summary>
        internal CancellationToken Stopping
        {
            get { return stopping_.Token; }
        }

        /// <summary>
        /// Set while a component's run-starting hook runs. A wait made there completes at the first cycle, which can
        /// share that hook's time.
        /// </summary>
        internal bool StartingRun { get; set; }

        /// <summary>A task that completes at the host's next cycle; a canceled one once the run has ended.</summary>
        internal Task<Cycle> NextCycle()
        {
            if (stopping_.IsCancellationRequested)
            {
                return Task.FromCanceled<Cycle>(stopping_.Token);
            }
            long made = MadeAt();
            return Wait(made, made);
        }

        /// <summary>
        /// A task that completes at the first later cycle whose time is at least the call's time plus a duration that
        /// is not negative; a canceled one once the run has ended.
        /// </summary>
        internal Task<Cycle> Delay(Duration duration)
        {
            if (stopping_.IsCancellationRequested)
            {
                return Task.FromCanceled<Cycle>(stopping_.Token);
            }
            long now = ReadTime("Delay reads the time to count from");
            // Past the end of the clock it is due never, not at a time that wrapped round into the past.
            long due = now > long.MaxValue - duration.Nanoseconds ? long.MaxValue : now + duration.Nanoseconds;
            return Wait(StartingRun ? long.MinValue : now, due);
        }

        /// <summary>
        /// Completes the waits a cycle ends, after its reads advance and before its drain: each one due and made in an
        /// earlier cycle. Reads nothing and makes nothing when nothing waits.
        /// </summary>
        internal void ReleaseCycleWaits()
        {
            if (waits_.Count == 0)
            {
                return;
            }
            long now = Time.NanosecondsSinceEpoch;
            // From the end: every wait due before now, then those due now and made before now. A wait due now and made
            // now is a zero wait of this cycle, and every one before it in the list is due later or was made later.
            int first = waits_.Count;
            while (first > 0 && waits_[first - 1].Due <= now && waits_[first - 1].Made < now)
            {
                first--;
            }
            if (first == waits_.Count)
            {
                return;
            }
            TakeWaits(first);
            EndWaits(new Cycle(new TimeStamp(now)), false, null);
        }

        /// <summary>
        /// Ends the waits as the run ends, once: Stopping is canceled, then every NextCycle and delay. A throw from a
        /// callback registered on Stopping goes to onFailure, and the rest still end. Answers whether this call ended
        /// them.
        /// </summary>
        internal bool CancelWaits(Action<Exception> onFailure)
        {
            if (stopping_.IsCancellationRequested)
            {
                return false;
            }
            TakeWaits(0);
            EndWaits(default(Cycle), true, onFailure);
            return true;
        }

        /// <summary>A handler's throw, kept for the host's next hook to report as its own. The first is kept.</summary>
        internal void KeepFailure(Exception failure)
        {
            if (keptFailure_ == null)
            {
                keptFailure_ = failure;
            }
        }

        internal bool HasKeptFailure
        {
            get { return keptFailure_ != null; }
        }

        /// <summary>The kept failure, given once.</summary>
        internal Exception? TakeKeptFailure()
        {
            Exception? kept = keptFailure_;
            keptFailure_ = null;
            return kept;
        }

        /// <summary>
        /// Runs what is queued, a few rounds, so an await that follows an await completes: each round runs what the
        /// last one posted. A throw stops nothing: the rest still run, and each throw goes to onFailure as thrown.
        /// </summary>
        internal void DrainRounds(int rounds, Action<Exception> onFailure)
        {
            for (int round = 0; round < rounds && Context.Pending > 0; round++)
            {
                try
                {
                    Context.Drain();
                }
                catch (AggregateException failures)
                {
                    foreach (Exception failure in failures.InnerExceptions)
                    {
                        onFailure(failure);
                    }
                }
            }
        }

        // Set by the host before anything reads it: in PipelineHost's constructor, or at Component.Attached.
        /// <summary>The C library the host handle belongs to.</summary>
        internal NativeApi NativeApi { get; set; } = null!;

        internal TimeStamp Time
        {
            get { return new TimeStamp(ReadTime("reading the time")); }
        }

        internal TimeStamp StartTime
        {
            get
            {
                long ns;
                Errors.Check(NativeApi, NativeApi.HostStartTime(Live(), out ns), "reading the kernel's start instant");
                return new TimeStamp(ns);
            }
        }

        internal bool StopRequested
        {
            get
            {
                byte requested;
                Errors.Check(NativeApi, NativeApi.HostStopRequested(Live(), out requested), "reading whether a stop was asked for");
                return requested != 0;
            }
        }

        internal Duration? TargetCycleTime
        {
            get
            {
                long cycleNs;
                byte present;
                Errors.Check(NativeApi, NativeApi.HostTargetCycle(Live(), out cycleNs, out present), "reading the cycle period");
                return present == 0 ? (Duration?)null : new Duration(cycleNs);
            }
        }

        internal bool IsVirtualTime
        {
            get
            {
                byte virtualTime;
                Errors.Check(NativeApi, NativeApi.HostIsVirtualTime(Live(), out virtualTime), "reading the run mode");
                return virtualTime != 0;
            }
        }

        /// <summary>The sessions detected so far, read from the kernel at each call.</summary>
        internal IReadOnlyList<string> ReadSessions()
        {
            return Array.AsReadOnly(ReadNameList(NativeApi.HostSessions.Invoke, "reading the detected sessions"));
        }

        internal IReadOnlyList<string> ConfiguredBuses
        {
            get
            {
                return configuredBuses_ ?? (configuredBuses_ = Array.AsReadOnly(
                                                ReadNameList(NativeApi.HostConfiguredBuses.Invoke, "reading the configured buses")));
            }
        }

        internal string ApplicationName
        {
            get { return ReadText(NativeApi.HostAppName.Invoke, "reading the application name"); }
        }

        internal string ConfigurationFilePath
        {
            get { return ReadText(NativeApi.HostConfigFilePath.Invoke, "reading the configuration file's path"); }
        }

        internal IReadOnlyList<ComponentInfo> ImportedPackages
        {
            get
            {
                return importedPackages_ ?? (importedPackages_ = Array.AsReadOnly(
                                                 ReadRecords(NativeApi.HostImportedPackages.Invoke, "reading the imported packages")));
            }
        }

        internal IReadOnlyList<ComponentInfo> LoadedComponents
        {
            get
            {
                return loadedComponents_ ?? (loadedComponents_ = Array.AsReadOnly(
                                                 ReadRecords(NativeApi.HostLoadedComponents.Invoke, "reading the loaded components")));
            }
        }

        internal uint? TransportProtocolVersion
        {
            get
            {
                uint version;
                byte present;
                Errors.Check(NativeApi, NativeApi.HostTransportVersion(Live(), out version, out present), "reading the transport version");
                return present == 0 ? (uint?)null : version;
            }
        }

        /// <summary>
        /// Asks the host's kernel to stop, from any thread, for a pipeline's object, which has a host only once its
        /// kernel runs; a component asks through its kernel, as it may before its run. Once the run has ended, its
        /// kernel stopped or the host given up, there is nothing to stop and nothing happens.
        /// </summary>
        internal void RequestStop(int exitCode)
        {
            lock (nativeLock_)
            {
                if (native_ == IntPtr.Zero)
                {
                    return;
                }
                Status status = NativeApi.HostRequestStop(native_, exitCode);
                // State: the host's kernel is not running, and a host exists only once its kernel has started.
                if (status != Status.State)
                {
                    Errors.Check(NativeApi, status, "asking the kernel to stop");
                }
            }
        }

        /// <summary>
        /// Writes one line to a logger, from any thread: the one implementation behind Component.Log and RunContext.Log.
        /// </summary>
        internal void Log(LogLevel level, string logger, string message)
        {
            CheckLogArguments(level, logger);
            if (message == null)
            {
                throw new ArgumentNullException(nameof(message));
            }
            Errors.Check(NativeApi, NativeApi.Log((int)level, Memory.NulTerminatedUtf8(logger), Memory.NulTerminatedUtf8(message)),
                         "writing a log line");
        }

        /// <summary>Whether a line at that level would be written to a logger, from any thread.</summary>
        internal bool IsLogged(LogLevel level, string logger)
        {
            CheckLogArguments(level, logger);
            byte enabled;
            Errors.Check(NativeApi, NativeApi.LogEnabled((int)level, Memory.NulTerminatedUtf8(logger), out enabled),
                         "asking whether a level is logged");
            return enabled != 0;
        }

        // Sen refuses both; the caller's mistake is named here in .NET's terms.
        private static void CheckLogArguments(LogLevel level, string logger)
        {
            if (level < LogLevel.Warn || level > LogLevel.Off)
            {
                throw new ArgumentOutOfRangeException(nameof(level), level, "not one of Sen's log levels");
            }
            if (logger == null)
            {
                throw new ArgumentNullException(nameof(logger));
            }
        }

        /// <summary>Takes the source at a "session.bus" address, on the host's thread.</summary>
        internal Source TakeSource(IObjectHost owner, string address)
        {
            IntPtr native;
            Status status = NativeApi.HostSourceTake(Live(), Memory.NulTerminatedUtf8(address), out native);
            if (status != Status.Ok)
            {
                throw Errors.For(NativeApi, status, "taking the source at " + address);
            }
            Source source = new Source(owner, address, native);
            Track(source);
            return source;
        }

        /// <summary>Opens a subscription on the bus its query names; the C library takes that source itself.</summary>
        internal SubscriptionHandle OpenSubscription(IObjectHost owner, string query, string classQualifiedName,
                                                     uint[]? propertyIds)
        {
            uint[] ids = propertyIds ?? new uint[0];
            IntPtr native;
            Status status = NativeApi.SubscriptionTakeNew(Live(), IntPtr.Zero, Memory.NulTerminatedUtf8(query),
                                                     Memory.NulTerminatedUtf8(classQualifiedName), ids,
                                                     (UIntPtr)(ulong)ids.Length, out native);
            if (status != Status.Ok)
            {
                throw Errors.For(NativeApi, status, "opening a subscription on \"" + query + "\"");
            }
            NativeSubscription subscription;
            try
            {
                subscription = new NativeSubscription(NativeApi, native);
            }
            catch
            {
                // Nothing holds the handle yet, so a failure to read its store gives it back here.
                NativeApi.SubscriptionRelease(native);
                throw;
            }
            return new SubscriptionHandle(subscription, owner);
        }

        private delegate Status SizedRead(IntPtr host, byte[] buffer, UIntPtr cap, out UIntPtr needed);

        // The host handle, or State for a host that has gone: a component released, a pipeline's host given back.
        private IntPtr Live()
        {
            IntPtr native = Native;
            if (native == IntPtr.Zero)
            {
                throw new SenException(SenErrorKind.State, "this host has no kernel: its component was released or "
                                                                     + "its object has left its pipeline");
            }
            return native;
        }

        private long ReadTime(string what)
        {
            long ns;
            Errors.Check(NativeApi, NativeApi.HostTime(Live(), out ns), what);
            return ns;
        }

        // The time a wait is made at. A wait made at a cycle's time completes at a later cycle; Sen's time grows from
        // cycle to cycle. A wait made before the host's first cycle completes at that cycle, whose time it can share:
        // in a component's run-starting hook, or in a pipeline's object before its first Update, when Sen does not
        // give the time yet.
        private long MadeAt()
        {
            if (StartingRun)
            {
                return long.MinValue;
            }
            long ns;
            Status status = NativeApi.HostTime(Live(), out ns);
            if (status == Status.State)
            {
                return long.MinValue;
            }
            Errors.Check(NativeApi, status, "reading the time");
            return ns;
        }

        // Puts a wait at the first place whose wait is due no later. Among equal dues the earlier call is nearer the
        // end, so it completes first.
        private Task<Cycle> Wait(long made, long due)
        {
            int low = 0;
            int high = waits_.Count;
            while (low < high)
            {
                int middle = low + ((high - low) / 2);
                if (waits_[middle].Due <= due)
                {
                    high = middle;
                }
                else
                {
                    low = middle + 1;
                }
            }
            TaskCompletionSource<Cycle> source = new TaskCompletionSource<Cycle>();
            waits_.Insert(low, new CycleWait(due, made, source));
            return source.Task;
        }

        // Moves the waits from that place on to the list of those ending, the next one due first.
        private void TakeWaits(int first)
        {
            for (int i = waits_.Count - 1; i >= first; i--)
            {
                ending_.Add(waits_[i].Source);
            }
            waits_.RemoveRange(first, waits_.Count - first);
        }

        // Ends the waits taken off the list, under the ending context: the code after an await is queued for the drain,
        // and a wait it makes is a later cycle's. At the stop, Stopping is canceled first and every wait with it; each
        // wait ends even if the failure callback throws.
        private void EndWaits(Cycle cycle, bool stop, Action<Exception>? onStopFailure)
        {
            SynchronizationContext? previous = SynchronizationContext.Current;
            SynchronizationContext.SetSynchronizationContext(endingContext_);
            try
            {
                if (stop)
                {
                    CancelStopping(onStopFailure!);  // a stop comes from CancelWaits, with its callback
                }
            }
            finally
            {
                try
                {
                    for (int i = 0; i < ending_.Count; i++)
                    {
                        End(ending_[i], cycle, stop);
                    }
                }
                finally
                {
                    ending_.Clear();
                    SynchronizationContext.SetSynchronizationContext(previous);
                }
            }
        }

        private void CancelStopping(Action<Exception> onFailure)
        {
            try
            {
                stopping_.Cancel();
            }
            catch (AggregateException failures)
            {
                foreach (Exception failure in failures.InnerExceptions)
                {
                    onFailure(failure);
                }
            }
        }

        private void End(TaskCompletionSource<Cycle> wait, Cycle cycle, bool canceled)
        {
            if (canceled)
            {
                wait.TrySetCanceled(stopping_.Token);
            }
            else
            {
                wait.TrySetResult(cycle);
            }
        }

        /// <summary>
        /// One sized read: ask with a buffer, then again with what the library needed. The first ask has a buffer
        /// because these entries refuse a null one.
        /// </summary>
        private byte[] ReadSized(SizedRead read, string what)
        {
            byte[] buffer = new byte[256];
            while (true)
            {
                UIntPtr needed;
                Status status = read(Live(), buffer, (UIntPtr)(ulong)buffer.Length, out needed);
                int length = (int)(ulong)needed;
                if (status == Status.Ok)
                {
                    if (length < buffer.Length)
                    {
                        Array.Resize(ref buffer, length);
                    }
                    return buffer;
                }
                if (status != Status.BufferTooSmall)
                {
                    Errors.Check(NativeApi, status, what);
                }
                if (length <= buffer.Length)
                {
                    // It refused and asked for no more than it already had, which it must never do; growing
                    // on that would loop for ever.
                    throw new SenException(SenErrorKind.Internal,
                                           what + ": the library refused a buffer of " + buffer.Length
                                           + " and asked for " + length);
                }
                buffer = new byte[length];
            }
        }

        /// <summary>A NUL-terminated string the library wrote, without its terminator.</summary>
        private string ReadText(SizedRead read, string what)
        {
            byte[] buffer = ReadSized(read, what);
            int length = buffer.Length > 0 ? buffer.Length - 1 : 0;
            return length <= 0 ? string.Empty : System.Text.Encoding.UTF8.GetString(buffer, 0, length);
        }

        /// <summary>A NUL-separated list with one more NUL ending it, so one NUL byte is an empty list.</summary>
        private string[] ReadNameList(SizedRead read, string what)
        {
            byte[] buffer = ReadSized(read, what);
            List<string> names = new List<string>();
            int at = 0;
            while (at + 1 < buffer.Length)
            {
                int end = at;
                while (end < buffer.Length && buffer[end] != 0)
                {
                    end++;
                }
                names.Add(System.Text.Encoding.UTF8.GetString(buffer, at, end - at));
                at = end + 1;
            }
            return names.ToArray();
        }

        /// <summary>A count then that many ComponentInfo values, in Sen's wire encoding.</summary>
        private ComponentInfo[] ReadRecords(SizedRead read, string what)
        {
            byte[] buffer = ReadSized(read, what);
            if (buffer.Length == 0)
            {
                return new ComponentInfo[0];
            }
            WireCursor reader = new WireCursor(buffer, 0, buffer.Length);
            int count = reader.ReadCount(SmallestComponentInfo);
            ComponentInfo[] records = new ComponentInfo[count];
            for (int at = 0; at < count; at++)
            {
                string name = reader.ReadUtf8().ToString();
                string description = reader.ReadUtf8().ToString();
                BuildInfo build = new BuildInfo(reader.ReadUtf8().ToString(),
                                                reader.ReadUtf8().ToString(),
                                                reader.ReadUtf8().ToString(),
                                                reader.ReadBool(),
                                                reader.ReadUtf8().ToString(),
                                                (WordSize)reader.ReadUInt32(),
                                                reader.ReadUtf8().ToString(),
                                                reader.ReadUtf8().ToString(),
                                                (GitStatus)reader.ReadUInt8());
                records[at] = new ComponentInfo(name, description, build);
            }
            if (reader.Remaining != 0)
            {
                // The walk must land exactly on the end. A remainder means this runtime and the library
                // disagree about the encoding, which would otherwise decode into wrong values without a throw.
                throw new SenException(SenErrorKind.Internal,
                                       what + ": " + reader.Remaining + " byte(s) left after " + count
                                       + " record(s), so the encoding read here is not the one written");
            }
            return records;
        }

        // The fewest bytes a ComponentInfo takes: eight empty strings at four bytes each, a bool, a uint32 and a byte.
        private const int SmallestComponentInfo = (8 * 4) + 1 + 4 + 1;

        // A wait for a later cycle: when it is due, the time it was made at, and the task it completes.
        private readonly struct CycleWait
        {
            internal CycleWait(long due, long made, TaskCompletionSource<Cycle> source)
            {
                Due = due;
                Made = made;
                Source = source;
            }

            internal long Due { get; }

            internal long Made { get; }

            internal TaskCompletionSource<Cycle> Source { get; }
        }

        private sealed class SameObject : IEqualityComparer<IDisposable>
        {
            internal static readonly SameObject Instance = new SameObject();

            public bool Equals(IDisposable? x, IDisposable? y)
            {
                return ReferenceEquals(x, y);
            }

            public int GetHashCode(IDisposable obj)
            {
                return RuntimeHelpers.GetHashCode(obj);
            }
        }
    }
}
