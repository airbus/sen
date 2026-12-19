// === PipelineHost.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;

namespace Sen.Interop
{
    /// <summary>
    /// The host of one object a pipeline built from a YAML objects entry, and of that object's own objects. Its hooks,
    /// handlers, method bodies and what an await in them resumes all run on the pipeline's thread, as a component's run
    /// on its own; it subscribes, publishes, calls and registers as a component does, while registered.
    /// </summary>
    internal sealed class PipelineHost : IObjectHost
    {
        // Rounds of queued work run at the removal, before Unregistered and after the release: enough for an await
        // that follows an await, as at a component's stop.
        private const int LastDrains = 8;

        // The hosts this process's exports built and the binding has not released, so a kernel's join can release
        // what neither a removal nor a released hook reached: an object with no bus, or one Sen refused.
        private static readonly object live_ = new object();
        private static readonly List<PipelineHost> hosts_ = new List<PipelineHost>();

        private readonly HostCore core_ = new HostCore();
        private readonly RunContext runContext_;
        private readonly object phaseLock_ = new object();
        private Phase phase_ = Phase.NotRegistered;
        private int runnerThread_;
        private int awaitRefusalTold_;
        private bool hostReleased_;

        private enum Phase
        {
            NotRegistered,
            Registered,
            Released,
        }

        internal PipelineHost(NativeApi api, string name)
        {
            NativeApi = api;
            Name = name;
            core_.NativeApi = api;
            core_.Context.Accepts = AcceptsPost;
            // At Error, the level of every line this host writes about work that could not run.
            core_.Context.Dropped = TellAwaitRefused;
            runContext_ = new RunContext(this);
            lock (live_)
            {
                hosts_.Add(this);
            }
        }

        /// <summary>The object the pipeline built, whose hooks run this host's cycle and removal.</summary>
        internal NativeObject? Root { get; set; }

        public string Name { get; }

        public NativeApi NativeApi { get; }

        public int RunnerThread
        {
            get { return Volatile.Read(ref runnerThread_); }
        }

        public RunContext ContextForObjects
        {
            get { return runContext_; }
        }

        public HostCore Core
        {
            get { return core_; }
        }

        public bool HasFailed
        {
            get { return core_.HasKeptFailure; }
        }

        /// <summary>Whether the object is registered with its pipeline, which is when anything of it runs.</summary>
        internal bool IsRegistered
        {
            get { lock (phaseLock_) { return phase_ == Phase.Registered; } }
        }

        public Component.Entered Enter()
        {
            return Component.EnterHost(this, core_.Context);
        }

        public Component.Entered EnterDrain()
        {
            return Component.EnterHost(this, core_.DrainContext);
        }

        /// <summary>The root's registered hook, on the pipeline's thread, which the host keeps.</summary>
        internal void Registered()
        {
            lock (phaseLock_)
            {
                if (phase_ != Phase.NotRegistered)
                {
                    return;
                }
                Volatile.Write(ref runnerThread_, Environment.CurrentManagedThreadId);
                phase_ = Phase.Registered;
            }
        }

        /// <summary>
        /// The cycle before the root's Update, in a component's order: a handler's kept failure is thrown into Sen, as
        /// the update's own; then the reads advance, the waits for this cycle end and the queue drains.
        /// </summary>
        internal void BeforeUpdate()
        {
            if (!IsRegistered)
            {
                return;
            }
            Exception? kept = core_.TakeKeptFailure();
            if (kept != null)
            {
                throw new InvalidOperationException("a handler threw: " + Errors.TextOf(kept), kept);
            }
            core_.AdvanceReads();
            core_.ReleaseCycleWaits();
            core_.Context.Drain();
        }

        /// <summary>The removal's first step, before the root's Unregistered: the waits canceled, then the queued work,
        /// a few rounds.</summary>
        internal void BeforeUnregistered()
        {
            List<Exception>? failures = null;
            Action<Exception> collect = failure => (failures = failures ?? new List<Exception>()).Add(failure);
            // A callback on Stopping that throws fails Unregistered here, as queued work that throws does.
            core_.CancelWaits(collect);
            core_.DrainRounds(LastDrains, collect);
            if (failures != null)
            {
                throw new AggregateException("work queued for " + Name + " failed before its Unregistered", failures);
            }
        }

        /// <summary>The removal's last steps, in the library's released hook: the reads end, the queued work runs again
        /// with each throw logged, what the author did not dispose is released, the object and the host are marked dead
        /// and the host is released. Each step runs if the one before throws; the first failure is answered.</summary>
        internal Exception? Released()
        {
            Exception? first = null;
            try
            {
                core_.EndReads();
            }
            catch (Exception failure)
            {
                first = failure;
            }
            core_.DrainRounds(LastDrains,
                              failure => Log(LogLevel.Error, "work queued for " + Name + " threw after its release: "
                                                                 + Errors.TextOf(failure)));
            try
            {
                core_.ReleaseHandles();
            }
            catch (Exception failure)
            {
                first = first ?? failure;
            }
            EndHere();
            // A handler's failure kept at the removal is thrown after the release, as the removal's own.
            if (core_.HasKeptFailure)
            {
                first = first ?? core_.TakeKeptFailure();
            }
            return first;
        }

        /// <summary>
        /// At the kernel's join, for every host the binding still holds: the release of what the author did not
        /// dispose and the host's release, which a removal reaches only for an object Sen registered and whose
        /// released hook ran.
        /// </summary>
        internal static void ReleaseEveryHost()
        {
            PipelineHost[] hosts;
            lock (live_)
            {
                hosts = hosts_.ToArray();
            }
            List<Exception>? failures = null;
            foreach (PipelineHost host in hosts)
            {
                try
                {
                    host.core_.ReleaseHandles();
                }
                catch (Exception failure)
                {
                    failures = failures ?? new List<Exception>();
                    failures.Add(failure);
                }
                host.EndHere();
            }
            if (failures != null)
            {
                throw new AggregateException("releasing what objects pipelines built held", failures);
            }
        }

        public void ReportFailure(IntPtr native, string what)
        {
            // Thrown into Sen once the hook returns, through the object it reports for: a child's own handle, since
            // the host's is inside no hook then.
            NativeApi.OwnedFailHook(native, Memory.NulTerminatedUtf8(what));
        }

        public void HandToRunner(SendOrPostCallback work, object? state)
        {
            if (!AcceptsPost())
            {
                Log(LogLevel.Error, Name + (HasLeft ? " has left its pipeline" : " is not registered with its pipeline")
                                        + ", so work handed to its thread is dropped");
                return;
            }
            core_.Context.Post(work, state);
        }

        public void Track(IDisposable handle)
        {
            core_.Track(handle);
        }

        public void RequestStop(int exitCode)
        {
            core_.RequestStop(exitCode);
        }

        public void Untrack(IDisposable handle)
        {
            core_.Untrack(handle);
        }

        internal TimeStamp Time
        {
            get { return core_.Time; }
        }

        internal TimeStamp StartTime
        {
            get { return core_.StartTime; }
        }

        private bool HasLeft
        {
            get { lock (phaseLock_) { return phase_ == Phase.Released; } }
        }

        // The queue's check: it accepts work while registered. An await refused is told once per object, as it may
        // come from many continuations at once; what is handed over by name is told each time, by HandToRunner.
        private bool AcceptsPost()
        {
            if (IsRegistered)
            {
                return true;
            }
            TellAwaitRefused();
            return false;
        }

        // Told for the check's refusal and for a post that reached the queue after it closed, once for both.
        private void TellAwaitRefused()
        {
            if (Interlocked.Exchange(ref awaitRefusalTold_, 1) == 0)
            {
                Log(LogLevel.Error, "an await inside " + Name + (HasLeft ? ", which has left its pipeline," : ", which "
                                        + "a pipeline built and did not register,") + " has no thread to resume on; what "
                                        + "followed it did not run");
            }
        }

        // The object's end, from its released hook or the kernel's join: the waits canceled if no removal did, the
        // queue closed and emptied, the object and the host marked dead, the host released once.
        private void EndHere()
        {
            // Entered as a hook is: at the join, code after an await that resumes inline runs here.
            Component.Entered entered = EnterDrain();
            try
            {
                core_.CancelWaits(failure => Log(LogLevel.Error, "a callback on Stopping of " + Name + " threw: "
                                                                     + Errors.TextOf(failure)));
            }
            finally
            {
                Component.Leave(in entered);
            }
            lock (phaseLock_)
            {
                phase_ = Phase.Released;
            }
            int dropped = core_.Context.Close();
            if (dropped > 0)
            {
                Log(LogLevel.Error, dropped + " piece(s) of work queued for " + Name + " did not run: it has left its "
                                        + "pipeline");
            }
            Root?.MarkDead();
            bool release;
            lock (phaseLock_)
            {
                release = !hostReleased_;
                hostReleased_ = true;
            }
            lock (live_)
            {
                hosts_.Remove(this);
            }
            // A late read answers that the object has left, and a stop asked from another thread reaches nothing freed.
            IntPtr native = release ? core_.Detach() : IntPtr.Zero;
            if (native != IntPtr.Zero)
            {
                NativeApi.HostRelease(native);
            }
        }

        private void Log(LogLevel level, string text)
        {
            OwnedHooks.LogLine(this, level, text);
        }
    }
}
