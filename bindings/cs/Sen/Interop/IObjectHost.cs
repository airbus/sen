// === IObjectHost.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;

namespace Sen.Interop
{
    /// <summary>
    /// What an object built in C# reaches its owner through: the thread its hooks run on, how they are entered, where
    /// a hook's failure goes. A component is one.
    /// </summary>
    internal interface IObjectHost
    {
        /// <summary>The owner's name, for its log lines.</summary>
        string Name { get; }

        NativeApi NativeApi { get; }

        /// <summary>The managed thread the owner's hooks run on; 0 before its run.</summary>
        int RunnerThread { get; }

        /// <summary>The context handed to the object's registered, update and unregistered hooks.</summary>
        RunContext ContextForObjects { get; }

        /// <summary>Enters a callback into the object's code on the owner's thread; Component.Leave ends it.</summary>
        Component.Entered Enter();

        /// <summary>Reports a hook's failure, which has no caller to be answered, for the object whose hook it was.</summary>
        void ReportFailure(IntPtr native, string what);

        /// <summary>Queues work for the owner's thread.</summary>
        void HandToRunner(SendOrPostCallback work, object? state);

        /// <summary>
        /// What the host keeps for its objects: its queue, handles, reads, failure and library handle.
        /// </summary>
        HostCore Core { get; }

        /// <summary>Enters a delivery or a completion, inside the drain, under the drain's own context.</summary>
        Component.Entered EnterDrain();

        /// <summary>Whether a hook or a handler of the host has thrown: none of its handlers runs after that.</summary>
        bool HasFailed { get; }

        /// <summary>Asks the kernel to stop, from any thread; nothing happens once the run has ended.</summary>
        void RequestStop(int exitCode);

        /// <summary>Takes a disposable to release if the author does not.</summary>
        void Track(IDisposable handle);

        void Untrack(IDisposable handle);
    }
}
