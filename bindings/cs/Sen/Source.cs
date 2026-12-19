// === Source.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// A bus this component has joined, taken with <see cref="RunContext.Source(string)"/> by "session.bus". Use it on
    /// the component's thread. Dispose it once nothing of the component is published on it; one still held when the
    /// run ends is released.
    /// </summary>
    public sealed class Source : IDisposable, IReleasedAtStop
    {
        private readonly IObjectHost owner_;
        private IntPtr native_;

        internal Source(IObjectHost owner, string address, IntPtr native)
        {
            owner_ = owner;
            Address = address;
            native_ = native;
        }

        // Sen's source carries no address of its own, so the runtime keeps the one it was taken at to itself.
        internal string Address { get; }

        internal IntPtr NativeHandle
        {
            get { return native_; }
        }

        /// <summary>
        /// Publishes an object of this component: its Registered runs inside the call, and consumers see it at the next
        /// commit. Sen's own refusal comes later, to the log, and the object it refuses runs no Registered.
        /// </summary>
        /// <param name="obj">The object to publish, built by this component.</param>
        /// <exception cref="ArgumentNullException"><paramref name="obj"/> is null.</exception>
        /// <exception cref="ObjectDisposedException">This source or the object is disposed.</exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// As for <see cref="Add(IEnumerable{NativeObject}, Action{PublicationRefusal})"/>.
        /// </exception>
        public void Add(NativeObject obj)
        {
            Add(obj, null);
        }

        /// <summary>
        /// As <see cref="Add(NativeObject)"/>, with Sen's refusal given to <paramref name="onRefused"/> after the call
        /// and before the next cycle.
        /// </summary>
        /// <param name="obj">The object to publish, built by this component.</param>
        /// <param name="onRefused">Receives Sen's refusal; null logs it instead.</param>
        /// <exception cref="ArgumentNullException"><paramref name="obj"/> is null.</exception>
        /// <exception cref="ObjectDisposedException">This source or the object is disposed.</exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// As for <see cref="Add(IEnumerable{NativeObject}, Action{PublicationRefusal})"/>.
        /// </exception>
        public void Add(NativeObject obj, Action<PublicationRefusal>? onRefused)
        {
            if (obj == null)
            {
                throw new ArgumentNullException(nameof(obj));
            }
            Add(new[] { obj }, onRefused);
        }

        /// <summary>
        /// Publishes a batch, as C++'s add(instances): a refusal publishes none of it, and Sen's own refusal goes to
        /// the log.
        /// </summary>
        /// <param name="objects">The objects to publish, built by this component; no element is null.</param>
        /// <exception cref="ArgumentNullException"><paramref name="objects"/> is null.</exception>
        /// <exception cref="ArgumentException">An element of <paramref name="objects"/> is null.</exception>
        /// <exception cref="ObjectDisposedException">This source or an object of the batch is disposed.</exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// As for <see cref="Add(IEnumerable{NativeObject}, Action{PublicationRefusal})"/>.
        /// </exception>
        public void Add(IEnumerable<NativeObject> objects)
        {
            Add(objects, null);
        }

        /// <summary>
        /// Publishes a batch: each object's Registered runs inside the call, and consumers see them at the next commit.
        /// A refusal the runtime sees throws here and publishes none of it. Sen's own refusal goes once to
        /// <paramref name="onRefused"/> before the next cycle, or to the log without one.
        /// </summary>
        /// <param name="objects">The objects to publish, built by this component; no element is null.</param>
        /// <param name="onRefused">Receives Sen's refusal of the batch; null logs it instead.</param>
        /// <exception cref="ArgumentNullException"><paramref name="objects"/> is null.</exception>
        /// <exception cref="ArgumentException">An element of <paramref name="objects"/> is null.</exception>
        /// <exception cref="ObjectDisposedException">This source or an object of the batch is disposed.</exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// State for an object a pipeline built from YAML, one already published or that Sen's refusal of its last add
        /// has not reached yet, or once the component's stop has begun; Refused for an object or a name repeated in the
        /// batch or on this source; Detached for an object already removed; Internal for a Registered that throws, as
        /// the remarks say.
        /// </exception>
        /// <remarks>
        /// onRefused may not add or remove, nor throw. When Sen refuses the batch, each object it had taken runs
        /// Registered and then Unregistered inside the call, and one it refused runs neither. A Registered that throws,
        /// of an object built by one that the YAML file builds, makes the call throw and publishes none of the batch:
        /// each object whose Registered ran runs Unregistered inside the call.
        /// </remarks>
        public void Add(IEnumerable<NativeObject> objects, Action<PublicationRefusal>? onRefused)
        {
            NativeObject[] batch = Batch(objects);
            IntPtr source = Live();
            IntPtr[] handles = HandlesOf(batch, true);
            RefusalBatch refusal = new RefusalBatch(onRefused, batch);
            RefusalBatch?[] previous = new RefusalBatch?[batch.Length];
            bool[] wasOnBus = new bool[batch.Length];
            for (int i = 0; i < batch.Length; i++)
            {
                previous[i] = batch[i].Batch;
                wasOnBus[i] = batch[i].OnBus;
            }
            // On the bus from before the call, so a Dispose inside Registered waits for the object to leave.
            for (int i = 0; i < batch.Length; i++)
            {
                batch[i].Batch = refusal;
                batch[i].OnBus = true;
            }
            Status status = owner_.NativeApi.SourceAdd(source, handles, (UIntPtr)(ulong)batch.Length);
            if (status != Status.Ok)
            {
                Exception failure = Errors.For(owner_.NativeApi, status, "publishing on " + Address);
                for (int i = batch.Length - 1; i >= 0; i--)
                {
                    batch[i].Batch = previous[i];
                    batch[i].OnBus = wasOnBus[i];
                }
                // Nothing of the batch stays published, so one let go inside a hook of this add is released here.
                foreach (NativeObject obj in batch)
                {
                    obj.ReleaseIfLetGo();
                }
                throw failure;
            }
        }

        /// <summary>Removes a published object: its Unregistered runs inside the call, and it is gone for good.</summary>
        /// <param name="obj">An object this source publishes.</param>
        /// <exception cref="ArgumentNullException"><paramref name="obj"/> is null.</exception>
        /// <exception cref="ObjectDisposedException">This source is disposed, or the object is released.</exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">As for <see cref="Remove(IEnumerable{NativeObject})"/>.</exception>
        public void Remove(NativeObject obj)
        {
            if (obj == null)
            {
                throw new ArgumentNullException(nameof(obj));
            }
            Remove(new[] { obj });
        }

        /// <summary>
        /// Removes a batch of published objects, as C++'s remove(instances): each one's Unregistered runs inside the
        /// call, and a refusal removes none.
        /// </summary>
        /// <param name="objects">Objects this source publishes; no element is null.</param>
        /// <exception cref="ArgumentNullException"><paramref name="objects"/> is null.</exception>
        /// <exception cref="ArgumentException">An element of <paramref name="objects"/> is null.</exception>
        /// <exception cref="ObjectDisposedException">
        /// This source is disposed, or an object of the batch is released.
        /// </exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// State for an object this source does not publish or a pipeline built from YAML, or once the component's stop
        /// has begun; Refused for an object listed twice; Detached for one already removed. Internal for an
        /// Unregistered that throws, of an object built by one that the YAML file builds, once the whole batch is
        /// removed.
        /// </exception>
        public void Remove(IEnumerable<NativeObject> objects)
        {
            NativeObject[] batch = Batch(objects);
            Status status = owner_.NativeApi.SourceRemove(Live(), HandlesOf(batch, false), (UIntPtr)(ulong)batch.Length);
            Exception? failure = null;
            if (status != Status.Ok)
            {
                failure = Errors.For(owner_.NativeApi, status, "removing from " + Address);
                // A hook's failure inside the remove is answered as Internal, once the whole batch has left.
                if (status != Status.Internal)
                {
                    throw failure;
                }
            }
            foreach (NativeObject obj in batch)
            {
                obj.OnBus = false;
                obj.ReleaseIfLetGo();
            }
            if (failure != null)
            {
                throw failure;
            }
        }

        /// <summary>
        /// Leaves the bus unless something else of this component still holds it. A second call does nothing.
        /// </summary>
        /// <exception cref="WrongThreadException">Called off the component's thread; the source stays held.</exception>
        /// <exception cref="SenException">
        /// State while objects of this component are published on it; the source stays held.
        /// </exception>
        public void Dispose()
        {
            if (native_ == IntPtr.Zero)
            {
                return;
            }
            Status status = owner_.NativeApi.SourceRelease(native_);
            // A refusal leaves it held, so the author can still release it on the right thread.
            if (status != Status.Ok && status != Status.Detached)
            {
                throw Errors.For(owner_.NativeApi, status, "releasing the source at " + Address);
            }
            native_ = IntPtr.Zero;
            owner_.Untrack(this);
        }

        private static NativeObject[] Batch(IEnumerable<NativeObject> objects)
        {
            if (objects == null)
            {
                throw new ArgumentNullException(nameof(objects));
            }
            NativeObject[] batch = new List<NativeObject>(objects).ToArray();
            foreach (NativeObject obj in batch)
            {
                if (obj == null)
                {
                    throw new ArgumentException("a batch holds no null object", nameof(objects));
                }
                if (obj.BuiltByAPipeline)
                {
                    throw new SenException(SenErrorKind.State,
                                           obj.Name + " was built by a pipeline from YAML, which publishes it on the bus "
                                               + "its entry names");
                }
            }
            return batch;
        }

        // An object the author let go takes no new add, and is removed until it is released. One on its bus takes no
        // second add until its remove, or Sen's refusal of its last add, has reached it.
        private IntPtr[] HandlesOf(NativeObject[] batch, bool adding)
        {
            IntPtr[] handles = new IntPtr[batch.Length];
            for (int i = 0; i < batch.Length; i++)
            {
                if (batch[i].NativeHandle == IntPtr.Zero || (adding && batch[i].LetGo))
                {
                    throw new ObjectDisposedException(batch[i].Name);
                }
                if (adding && batch[i].OnBus)
                {
                    throw new SenException(SenErrorKind.State,
                                           "publishing on " + Address + ": " + batch[i].Name
                                           + " is published, or Sen's refusal of its last add has not reached it yet");
                }
                handles[i] = batch[i].NativeHandle;
            }
            return handles;
        }

        private IntPtr Live()
        {
            if (native_ == IntPtr.Zero)
            {
                throw new ObjectDisposedException("the source at " + Address);
            }
            return native_;
        }

        // The C library released it before the release at the stop runs, so nothing is called. Zeroing the handle
        // keeps a later Dispose from reaching its record once that dies with the component's.
        void IReleasedAtStop.ReleaseAtStop()
        {
            native_ = IntPtr.Zero;
        }
    }
}
