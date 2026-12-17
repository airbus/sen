// === LoggerFinder.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using Sen.Interop;

namespace Sen.Tests
{
    // Reaches logmaster's Loggers from a component's cycle through the C library's entries: a source on local.log and a
    // subscription to the Logger class. The class reaches the kernel's registry when logmaster publishes its first
    // Logger, which can come after the component's first cycle, so a class not yet known is asked for again each cycle.
    internal sealed class LoggerFinder
    {
        internal const string Bus = "local.log";
        internal const string LoggerClass = "sen.components.logmaster.Logger";
        internal const string Query = "SELECT " + LoggerClass + " FROM " + Bus;

        /// <summary>How many cycles a component looks for a Logger before it gives up and says why.</summary>
        internal const int CycleBudget = 400;

        private readonly Component owner_;
        private IntPtr source_ = IntPtr.Zero;
        private IntPtr subscription_ = IntPtr.Zero;

        internal LoggerFinder(Component owner)
        {
            owner_ = owner;
        }

        /// <summary>What taking the source answered; null until it was asked.</summary>
        internal Status? SourceStatus { get; private set; }

        /// <summary>What opening the subscription last answered; null until it was asked.</summary>
        internal Status? SubscriptionStatus { get; private set; }

        /// <summary>The C library's message for the last refusal; empty when nothing was refused.</summary>
        internal string LastRefusal { get; private set; } = string.Empty;

        /// <summary>Whether the source or the subscription was refused for good: asking again would not help.</summary>
        internal bool Refused
        {
            get
            {
                return (SourceStatus != null && SourceStatus != Status.Ok)
                       || (SubscriptionStatus != null && SubscriptionStatus != Status.Ok
                           && SubscriptionStatus != Status.NotFound);
            }
        }

        /// <summary>One attempt from the owner's cycle: takes the source once, then opens the subscription.</summary>
        /// <returns>True once the subscription is open.</returns>
        internal bool TrySubscribe()
        {
            if (subscription_ != IntPtr.Zero)
            {
                return true;
            }
            if (Refused)
            {
                return false;
            }
            NativeApi api = owner_.NativeApi;
            if (source_ == IntPtr.Zero)
            {
                SourceStatus = api.HostSourceTake(owner_.NativeHost, Memory.NulTerminatedUtf8(Bus), out source_);
                if (SourceStatus != Status.Ok)
                {
                    source_ = IntPtr.Zero;
                    LastRefusal = api.LastError();
                    return false;
                }
            }
            SubscriptionStatus = api.SubscriptionTakeNew(owner_.NativeHost, source_, Memory.NulTerminatedUtf8(Query),
                                                         Memory.NulTerminatedUtf8(LoggerClass), null, UIntPtr.Zero,
                                                         out subscription_);
            if (SubscriptionStatus == Status.Ok)
            {
                return true;
            }
            subscription_ = IntPtr.Zero;
            LastRefusal = api.LastError();
            return false;
        }

        /// <summary>How many Loggers the open subscription holds; -1 when the C library refused to count.</summary>
        internal int Count()
        {
            UIntPtr held;
            if (TestEntries.SubscriptionCount(owner_.NativeApi, subscription_, out held) != Status.Ok)
            {
                LastRefusal = owner_.NativeApi.LastError();
                return -1;
            }
            return (int)(ulong)held;
        }

        /// <summary>The Logger at a place in the subscription; zero when the C library hands out none.</summary>
        internal IntPtr ObjectAt(uint index)
        {
            IntPtr obj;
            if (owner_.NativeApi.SubscriptionObjectAt(subscription_, 0U, index, 0U, out obj) != Status.Ok)
            {
                LastRefusal = owner_.NativeApi.LastError();
                return IntPtr.Zero;
            }
            return obj;
        }

        /// <summary>Releases the subscription and the source, as the owner's OnRunEnded does.</summary>
        internal void Release()
        {
            NativeApi api = owner_.NativeApi;
            if (subscription_ != IntPtr.Zero)
            {
                api.SubscriptionRelease(subscription_);
                subscription_ = IntPtr.Zero;
            }
            if (source_ != IntPtr.Zero)
            {
                api.SourceRelease(source_);
                source_ = IntPtr.Zero;
            }
        }
    }
}
