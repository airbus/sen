// === RunnerContext.cs ================================================================================================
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
    // The context a component's hooks run under, so an await inside one resumes on the component's own
    // thread. Posted work waits in this queue and is drained before the cycle hook; the queue closes as its host ends.
    internal sealed class RunnerContext : SynchronizationContext
    {
        private readonly object lock_;
        private readonly Queue<KeyValuePair<SendOrPostCallback, object?>> queue_;
        private readonly Shared shared_;

        internal RunnerContext()
        {
            lock_ = new object();
            queue_ = new Queue<KeyValuePair<SendOrPostCallback, object?>>();
            shared_ = new Shared();
        }

        // Another context over the same queue: the drain's, which a delivery or a completion runs under, the one the
        // waits end under, and every copy. Being another object, none is taken for the original, so an await made in
        // a hook never resumes inline under one, ahead of the cycle's read.
        internal RunnerContext(RunnerContext sharing)
        {
            lock_ = sharing.lock_;
            queue_ = sharing.queue_;
            shared_ = sharing.shared_;
        }

        /// <summary>The owner's check on posts, shared with the other contexts over the queue: a post it refuses is
        /// dropped, and the check says why. A component never sets one; a pipeline's object refuses posts outside its
        /// registered life.</summary>
        internal Func<bool>? Accepts
        {
            get { return shared_.Accepts; }
            set { shared_.Accepts = value; }
        }

        /// <summary>Called for the first post that arrives after Close, from the thread that posted it, so the owner
        /// can say once that work was dropped.</summary>
        internal Action? Dropped
        {
            get { return shared_.Dropped; }
            set { shared_.Dropped = value; }
        }

        public override void Post(SendOrPostCallback callback, object? state)
        {
            if (callback == null)
            {
                throw new ArgumentNullException(nameof(callback));
            }
            Func<bool>? accepts = shared_.Accepts;
            if (accepts != null && !accepts())
            {
                return;
            }
            // Read under the lock Close takes, so no post lands in a queue that has been closed and emptied.
            lock (lock_)
            {
                if (!shared_.Closed)
                {
                    queue_.Enqueue(new KeyValuePair<SendOrPostCallback, object?>(callback, state));
                    return;
                }
            }
            if (Interlocked.Exchange(ref shared_.DropTold, 1) == 0)
            {
                shared_.Dropped?.Invoke();
            }
        }

        /// <summary>Runs the work now, on the runner. Send must run its work before it returns, so it is refused
        /// elsewhere.</summary>
        public override void Send(SendOrPostCallback callback, object? state)
        {
            // The other contexts over this queue are current only where the host's code is entered too: on its
            // thread, or at the join once that thread has ended.
            RunnerContext? current = Current as RunnerContext;
            if (current == null || current.shared_ != shared_)
            {
                throw new WrongThreadException(
                    "Send runs its work before it returns, which only the component's own thread can do here; "
                    + "from another thread, use Post");
            }
            if (callback == null)
            {
                throw new ArgumentNullException(nameof(callback));
            }
            callback(state);
        }

        /// <summary>
        /// Another context over the same queue. .NET Framework and Mono copy the current context when they capture an
        /// execution context, a callback on a token's cancellation among them, and the base copy would post to the
        /// thread pool. Being another object, the copy is never taken for the original by the check that lets an await
        /// resume inline.
        /// </summary>
        public override SynchronizationContext CreateCopy()
        {
            return new RunnerContext(this);
        }

        /// <summary>How much work is waiting to be drained.</summary>
        internal int Pending
        {
            get
            {
                lock (lock_)
                {
                    return queue_.Count;
                }
            }
        }

        /// <summary>
        /// Closes the queue for good: what waits in it is dropped without running, and counted; a later post is
        /// dropped too. A second close finds nothing.
        /// </summary>
        internal int Close()
        {
            lock (lock_)
            {
                shared_.Closed = true;
                int count = queue_.Count;
                queue_.Clear();
                return count;
            }
        }

        /// <summary>Runs what was posted, on the caller's thread. Work posted while draining waits for the next one.</summary>
        internal void Drain()
        {
            KeyValuePair<SendOrPostCallback, object?>[] items;
            lock (lock_)
            {
                if (queue_.Count == 0)
                {
                    return;
                }
                items = queue_.ToArray();
                queue_.Clear();
            }
            List<Exception>? failures = null;
            foreach (KeyValuePair<SendOrPostCallback, object?> item in items)
            {
                try
                {
                    item.Key(item.Value);
                }
                catch (Exception failure)
                {
                    // The rest of the batch still runs: one continuation's failure is not the others'.
                    failures = failures ?? new List<Exception>();
                    failures.Add(failure);
                }
            }
            if (failures != null)
            {
                throw new AggregateException("a queued continuation failed", failures);
            }
        }

        private sealed class Shared
        {
            internal Func<bool>? Accepts;
            internal Action? Dropped;
            internal bool Closed;  // read and set under the queue's lock
            internal int DropTold;
        }
    }
}
