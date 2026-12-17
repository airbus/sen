// === SurfaceRecorder.cs ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Threading;

namespace Sen.Tests
{
    // A component that reads, through its context, everything a C++ component can read of its kernel and writes it
    // down. Each field is written under the lock, because the hooks run on the kernel's thread and the assertions on
    // the test's.
    internal sealed class SurfaceRecorder : Component
    {
        private readonly object lock_ = new object();
        private readonly ManualResetEventSlim cycled_ = new ManualResetEventSlim(false);
        private IReadOnlyList<string> sessions_ = new string[0];
        private IReadOnlyList<string> buses_ = new string[0];
        private string appName_;
        private string configPath_;
        private IReadOnlyList<ComponentInfo> packages_ = new ComponentInfo[0];
        private IReadOnlyList<ComponentInfo> components_ = new ComponentInfo[0];
        private Duration? targetCycleTime_;
        private uint? transportVersion_;
        private bool virtualTime_;
        private bool stopRequestedInCycle_;
        private bool infoLogged_;
        private bool debugLogged_;
        private bool infoLoggedAtLoad_;
        private Exception badLevelAtLoad_;
        private Exception nullLoggerAtLoad_;
        private int postUnloadCleanups_;
        private int unloads_;
        private int unloadAtPostUnload_ = -1;
        private Exception failure_;
        private RunContext context_;

        internal SurfaceRecorder(string name, ComponentOptions options)
            : base(name, options)
        {
        }

        // The smallest component: a name and nothing else.
        internal SurfaceRecorder(string name)
            : base(name)
        {
        }

        internal IReadOnlyList<string> SessionsSeen { get { lock (lock_) { return sessions_; } } }

        internal IReadOnlyList<string> BusesSeen { get { lock (lock_) { return buses_; } } }

        internal string AppNameSeen { get { lock (lock_) { return appName_; } } }

        internal string ConfigPathSeen { get { lock (lock_) { return configPath_; } } }

        internal IReadOnlyList<ComponentInfo> PackagesSeen { get { lock (lock_) { return packages_; } } }

        internal IReadOnlyList<ComponentInfo> ComponentsSeen { get { lock (lock_) { return components_; } } }

        internal Duration? TargetCycleTimeSeen { get { lock (lock_) { return targetCycleTime_; } } }

        internal uint? TransportVersionSeen { get { lock (lock_) { return transportVersion_; } } }

        internal bool VirtualTimeSeen { get { lock (lock_) { return virtualTime_; } } }

        internal bool StopRequestedInCycle { get { lock (lock_) { return stopRequestedInCycle_; } } }

        internal bool InfoLogged { get { lock (lock_) { return infoLogged_; } } }

        internal bool DebugLogged { get { lock (lock_) { return debugLogged_; } } }

        /// <summary>What the component's own logger answered in OnLoad, before the run.</summary>
        internal bool InfoLoggedAtLoad { get { lock (lock_) { return infoLoggedAtLoad_; } } }

        internal Exception BadLevelAtLoad { get { lock (lock_) { return badLevelAtLoad_; } } }

        internal Exception NullLoggerAtLoad { get { lock (lock_) { return nullLoggerAtLoad_; } } }

        internal int PostUnloadCleanups { get { lock (lock_) { return postUnloadCleanups_; } } }

        /// <summary>How many unloads had run when the post-unload clean-up did; -1 if it never did.</summary>
        internal int UnloadsAtPostUnloadCleanup { get { lock (lock_) { return unloadAtPostUnload_; } } }

        internal Exception Failure { get { lock (lock_) { return failure_; } } }

        internal bool WaitForFirstCycle(TimeSpan patience)
        {
            return cycled_.Wait(patience);
        }

        // The context the run was handed, read from the test's thread, which is not the runner.
        internal IReadOnlyList<string> ReadSessionsFromHere()
        {
            return context_.GetSessions();
        }

        internal IReadOnlyList<string> ReadBusesFromHere()
        {
            return context_.ConfiguredBuses;
        }

        internal string ReadAppNameFromHere()
        {
            return context_.ApplicationName;
        }

        // Before the run there is no context: the component's own logger is the one it writes to.
        protected override void OnLoad()
        {
            bool infoLogged = IsLogged(LogLevel.Info);
            Log(LogLevel.Info, "a line from the component's load");
            Exception badLevel = Thrown(() => IsLogged((LogLevel)42));
            Exception nullLogger = Thrown(() => Log(LogLevel.Info, null, "a line to no logger"));
            lock (lock_)
            {
                infoLoggedAtLoad_ = infoLogged;
                badLevelAtLoad_ = badLevel;
                nullLoggerAtLoad_ = nullLogger;
            }
        }

        protected override void OnRunStarting(RunContext context)
        {
            context_ = context;
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                lock (lock_)
                {
                    sessions_ = context_.GetSessions();
                    buses_ = context_.ConfiguredBuses;
                    appName_ = context_.ApplicationName;
                    configPath_ = context_.ConfigurationFilePath;
                    packages_ = context_.ImportedPackages;
                    components_ = context_.LoadedComponents;
                    targetCycleTime_ = context_.TargetCycleTime;
                    transportVersion_ = context_.TransportProtocolVersion;
                    virtualTime_ = context_.IsVirtualTime;
                    // The first cycle's only: a later cycle can run after the test's own stop request.
                    if (!cycled_.IsSet)
                    {
                        stopRequestedInCycle_ = context_.StopRequested;
                    }
                    infoLogged_ = context_.IsLogged(LogLevel.Info);
                    debugLogged_ = context_.IsLogged(LogLevel.Debug);
                }
                context_.Log(LogLevel.Info, "a line from the component's own cycle");
            }
            catch (Exception failure)
            {
                // Kept and not thrown: a throw here stops the kernel, and the test would then see a failed
                // run where it wants to see which read went wrong.
                lock (lock_)
                {
                    failure_ = failure_ ?? failure;
                }
            }
            finally
            {
                cycled_.Set();
            }
        }

        private static Exception Thrown(Action reach)
        {
            try
            {
                reach();
                return null;
            }
            catch (Exception failure)
            {
                return failure;
            }
        }

        protected override void OnUnload()
        {
            lock (lock_)
            {
                unloads_++;
            }
        }

        protected override void OnPostUnloadCleanup()
        {
            lock (lock_)
            {
                postUnloadCleanups_++;
                unloadAtPostUnload_ = unloads_;
            }
        }
    }
}
