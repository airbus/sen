// === LogmasterProbe.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Threading;
using Sen.Interop;

namespace Sen.Tests
{
    // Whether a shipped Sen component can be a C# test's producer: logmaster loads into a kernel a C# test configures,
    // the C library describes its Logger class without its glue, and the subscription fills. Each answer is kept and
    // not thrown, so one refusal does not hide the rest.
    internal sealed class LogmasterProbe : Component
    {
        private readonly object lock_ = new object();
        private readonly ManualResetEventSlim looked_ = new ManualResetEventSlim(false);
        private readonly List<string> classNames_ = new List<string>();
        private readonly LoggerFinder finder_;
        private string[] loadedComponents_ = new string[0];
        private string gaveUp_;
        private int count_ = -1;
        private int cycles_;
        private RunContext context_;

        internal LogmasterProbe(string name, ComponentOptions options)
            : base(name, options)
        {
            finder_ = new LoggerFinder(this);
        }

        /// <summary>The names of the components the kernel had loaded at the probe's first cycle.</summary>
        internal string[] LoadedComponents { get { lock (lock_) { return loadedComponents_; } } }

        /// <summary>The class of each object the subscription held, as the C library names it.</summary>
        internal string[] ClassNames { get { lock (lock_) { return classNames_.ToArray(); } } }

        /// <summary>How many objects the subscription held, or -1 if they were never counted.</summary>
        internal int Count { get { lock (lock_) { return count_; } } }

        /// <summary>Why the probe stopped looking before it found an object; null when it found one.</summary>
        internal string GaveUp { get { lock (lock_) { return gaveUp_; } } }

        /// <summary>What taking the source answered. Read once the kernel has stopped.</summary>
        internal Status? SourceStatus
        {
            get { return finder_.SourceStatus; }
        }

        /// <summary>What opening the subscription last answered. Read once the kernel has stopped.</summary>
        internal Status? SubscriptionStatus
        {
            get { return finder_.SubscriptionStatus; }
        }

        internal bool WaitForLook(TimeSpan patience)
        {
            return looked_.Wait(patience);
        }

        protected override void OnRunStarting(RunContext context)
        {
            context_ = context;
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (looked_.IsSet)
            {
                return;
            }
            cycles_++;
            try
            {
                if (cycles_ == 1)
                {
                    string[] loaded = context_.LoadedComponents.Select(info => info.Name).ToArray();
                    lock (lock_)
                    {
                        loadedComponents_ = loaded;
                    }
                }
                if (finder_.TrySubscribe() && Look())
                {
                    looked_.Set();
                }
                else if (looked_.IsSet)
                {
                    return;  // Look stopped on a refusal and said why
                }
                else if (finder_.Refused)
                {
                    Stop("refused: " + finder_.LastRefusal);
                }
                else if (cycles_ >= LoggerFinder.CycleBudget)
                {
                    Stop("no object within " + cycles_ + " cycles");
                }
            }
            catch (Exception e)
            {
                Stop("threw: " + e.GetType().Name + ": " + e.Message);
            }
        }

        protected override void OnRunEnded()
        {
            finder_.Release();
        }

        private void Stop(string why)
        {
            lock (lock_)
            {
                gaveUp_ = why;
            }
            looked_.Set();
        }

        // One look at the subscription: true once it holds an object, with the class of every object read.
        private bool Look()
        {
            int held = finder_.Count();
            lock (lock_)
            {
                count_ = held;
            }
            if (held < 0)
            {
                Stop("the count was refused: " + finder_.LastRefusal);
                return false;
            }
            if (held == 0)
            {
                return false;
            }
            for (uint index = 0U; index < (uint)held; index++)
            {
                IntPtr obj = finder_.ObjectAt(index);
                string name = obj == IntPtr.Zero ? "<no object at " + index + ": " + finder_.LastRefusal + ">"
                                                 : ClassNameOf(NativeApi, obj);
                lock (lock_)
                {
                    classNames_.Add(name);
                }
            }
            return true;
        }

        private static string ClassNameOf(NativeApi api, IntPtr obj)
        {
            byte[] buffer = new byte[256];
            UIntPtr needed;
            Status status = TestEntries.ObjectClassName(api, obj, buffer, (UIntPtr)(ulong)buffer.Length, out needed);
            if (status != Status.Ok)
            {
                return "<class name: " + status + ">";
            }
            int length = (int)(ulong)needed;
            if (length > 0 && length <= buffer.Length)
            {
                return Encoding.UTF8.GetString(buffer, 0, length - 1);
            }
            return "<class name: " + length + " bytes>";
        }
    }
}
