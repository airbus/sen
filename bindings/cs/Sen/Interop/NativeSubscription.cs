// === NativeSubscription.cs ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading.Tasks;

namespace Sen.Interop
{
    // What a subscription needs of the C library. The runtime reads the store itself; only these are calls.
    internal interface INativeSubscription
    {
        IntPtr View { get; }

        bool TryFindByName(string name, out ObjectId id);

        /// <summary>The name of the object at a slot, or null when the slot no longer holds that object.</summary>
        string? NameAt(uint set, uint index, uint generation);

        Task<RequestOutcome> Request(uint set, uint index, uint generation, uint propertyId, byte[]? value,
                                     Sen.Deadline deadline);

        Task<TResult> Call<TResult>(uint set, uint index, uint generation, uint methodId, byte[]? args,
                                    Sen.Deadline deadline, Func<byte[], TResult>? decode);

        // The owner is the subscription's component; null for a subscription with no component.
        IDisposable OnEvent(IObjectHost? owner, uint set, uint index, uint generation, uint eventId, RawDelivery deliver);

        IDisposable OnChanged(IObjectHost? owner, uint set, uint index, uint generation, uint propertyId,
                              RawDelivery deliver);

        void Release();
    }

    /// <summary>A subscription the C library opened: its store's control block, by-name walk and release.</summary>
    internal sealed class NativeSubscription : INativeSubscription
    {
        private readonly NativeApi api_;
        private IntPtr subscription_;

        internal NativeSubscription(NativeApi api, IntPtr subscription)
        {
            api_ = api;
            subscription_ = subscription;
            IntPtr view;
            Status status = api_.SubscriptionStore(subscription_, out view);
            if (status != Status.Ok)
            {
                throw Errors.For(api_, status, "the subscription has no store");
            }
            View = view;
        }

        public IntPtr View { get; }

        public bool TryFindByName(string name, out ObjectId id)
        {
            IntPtr obj;
            Status status = api_.SubscriptionObjectBorrowByName(subscription_, Memory.NulTerminatedUtf8(name), out obj);
            if (status == Status.NotFound)
            {
                id = default;
                return false;
            }
            if (status != Status.Ok)
            {
                throw Errors.For(api_, status, "looking up " + name);
            }
            // A borrowed handle is the C library's: it is released only when a reference was taken, and none is here.
            uint value;
            status = api_.ObjectIdOf(obj, out value);
            if (status != Status.Ok)
            {
                throw Errors.For(api_, status, "reading the object's id");
            }
            id = new ObjectId(value);
            return true;
        }

        public string? NameAt(uint set, uint index, uint generation)
        {
            IntPtr obj;
            Status status = api_.SubscriptionObjectAt(subscription_, set, index, generation, out obj);
            if (status == Status.NotFound)
            {
                return null;
            }
            if (status != Status.Ok)
            {
                throw Errors.For(api_, status, "finding the object");
            }
            // Borrowed, as for a request. The size counts the terminator; a longer name is asked for again.
            byte[] buffer = new byte[128];
            UIntPtr needed;
            status = api_.ObjectName(obj, buffer, (UIntPtr)(ulong)buffer.Length, out needed);
            if (status == Status.BufferTooSmall)
            {
                buffer = new byte[(int)(ulong)needed];
                status = api_.ObjectName(obj, buffer, (UIntPtr)(ulong)buffer.Length, out needed);
            }
            if (status != Status.Ok)
            {
                throw Errors.For(api_, status, "reading the object's name");
            }
            int length = (int)(ulong)needed;
            return length <= 1 ? string.Empty : System.Text.Encoding.UTF8.GetString(buffer, 0, length - 1);
        }

        public Task<RequestOutcome> Request(uint set, uint index, uint generation, uint propertyId, byte[]? value,
                                            Sen.Deadline deadline)
        {
            IntPtr obj;
            Status status = api_.SubscriptionObjectAt(subscription_, set, index, generation, out obj);
            if (status == Status.NotFound)
            {
                return ObjectCalls.Gone("the object has left the subscription");
            }
            if (status != Status.Ok)
            {
                throw Errors.For(api_, status, "finding the object");
            }
            // Borrowed, as the by-name walk's is: the request entry is done with it before this returns.
            return ObjectCalls.Request(api_, obj, propertyId, value, deadline);
        }

        public Task<TResult> Call<TResult>(uint set, uint index, uint generation, uint methodId, byte[]? args,
                                           Sen.Deadline deadline, Func<byte[], TResult>? decode)
        {
            IntPtr obj;
            Status status = api_.SubscriptionObjectAt(subscription_, set, index, generation, out obj);
            if (status == Status.NotFound)
            {
                return ObjectCalls.Gone<TResult>("the object has left the subscription");
            }
            if (status != Status.Ok)
            {
                throw Errors.For(api_, status, "finding the object");
            }
            // Borrowed, as for a request: the call entry is done with it before this returns.
            return ObjectCalls.Call(api_, obj, methodId, args, deadline, decode);
        }

        // HostCore opens every subscription the C library holds for a component, so the owner is never null here.
        public IDisposable OnEvent(IObjectHost? owner, uint set, uint index, uint generation, uint eventId,
                                   RawDelivery deliver)
        {
            // Borrowed: the registration takes its own reference on the object before this returns.
            return ObjectCalls.OnEvent(owner!, ObjectAt(set, index, generation), eventId, deliver);
        }

        public IDisposable OnChanged(IObjectHost? owner, uint set, uint index, uint generation, uint propertyId,
                                     RawDelivery deliver)
        {
            return ObjectCalls.OnChanged(owner!, ObjectAt(set, index, generation), propertyId, deliver);
        }

        private IntPtr ObjectAt(uint set, uint index, uint generation)
        {
            IntPtr obj;
            Status status = api_.SubscriptionObjectAt(subscription_, set, index, generation, out obj);
            // NotFound here means the slot no longer holds the object: it has left, and nothing more happens on it.
            if (status == Status.NotFound)
            {
                throw new SenException(SenErrorKind.Detached, "the object has left the subscription");
            }
            if (status != Status.Ok)
            {
                throw Errors.For(api_, status, "finding the object");
            }
            return obj;
        }

        public void Release()
        {
            if (subscription_ == IntPtr.Zero)
            {
                return;
            }
            Status status = api_.SubscriptionRelease(subscription_);
            subscription_ = IntPtr.Zero;
            // After the component's release at the stop the C library answers DETACHED, having freed it already;
            // that is the ordered teardown.
            if (status != Status.Ok && status != Status.Detached)
            {
                throw Errors.For(api_, status, "releasing the subscription");
            }
        }
    }
}
