// === ObjectCore.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.ComponentModel;
using System.Threading.Tasks;
using Sen.Interop;

namespace Sen.Impl
{
    /// <summary>
    /// What every object of a subscription carries: the subscription, its set, its stable index and the generation
    /// the index held when it was taken. It is not a position, so objects arriving and leaving cannot move it onto
    /// another object.
    /// </summary>
    [EditorBrowsable(EditorBrowsableState.Never)]
    public readonly struct ObjectCore : IEquatable<ObjectCore>
    {
        private readonly IObjectOwner? owner_;
        private readonly uint set_;
        private readonly uint index_;
        private readonly uint generation_;
        private readonly ObjectId id_;

        internal ObjectCore(IObjectOwner owner, uint set, uint index, uint generation, ObjectId id)
        {
            owner_ = owner;
            set_ = set;
            index_ = index;
            generation_ = generation;
            id_ = id;
        }

        /// <summary>The object's id, whether or not it is still present: it names which object this was.</summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        public ObjectId Id
        {
            get
            {
                owner_?.CheckThread();
                return id_;
            }
        }

        /// <summary>The object's name, as C++'s getName(), kept from its arrival.</summary>
        /// <exception cref="SenException">
        /// Detached when the object has left its subscription, its subscription is disposed, or this names no object.
        /// </exception>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        public string Name
        {
            get
            {
                if (owner_ == null)
                {
                    throw new SenException(SenErrorKind.Detached, "this names no object");
                }
                owner_.CheckThread();
                return owner_.NameOf(set_, index_, generation_);
            }
        }

        // The subscription and the slot, for the subscription's own typed read; no thread rule here, it has its own.
        internal IObjectOwner? Owner
        {
            get { return owner_; }
        }

        internal uint SlotIndex
        {
            get { return index_; }
        }

        internal uint SlotGeneration
        {
            get { return generation_; }
        }

        /// <summary>Whether both name the same object of the same subscription. Asked from any thread.</summary>
        /// <param name="other">The core to compare with.</param>
        /// <returns>True when both name the same object of the same subscription.</returns>
        public bool Equals(ObjectCore other)
        {
            return ReferenceEquals(owner_, other.owner_) && set_ == other.set_ && index_ == other.index_
                   && generation_ == other.generation_;
        }

        /// <summary>
        /// Whether <paramref name="obj"/> is an ObjectCore that names the same object of the same subscription.
        /// </summary>
        /// <param name="obj">The value to compare with.</param>
        /// <returns>True for an ObjectCore that names the same object of the same subscription.</returns>
        public override bool Equals(object? obj)
        {
            return obj is ObjectCore other && Equals(other);
        }

        /// <summary>A hash of the set, the index and the generation.</summary>
        /// <returns>The hash.</returns>
        public override int GetHashCode()
        {
            return unchecked((int)((index_ * 397U) ^ generation_ ^ (set_ << 24)));
        }

        // These two name the slot the object was taken at, so like Id they answer whether or not the object is
        // still there; the thread rule binds them as it binds every member.
        /// <summary>For tests only: the stable index the object was taken at.</summary>
        internal uint Index
        {
            get
            {
                owner_?.CheckThread();
                return index_;
            }
        }

        /// <summary>For tests only: the generation the index held when the object was taken.</summary>
        internal uint Generation
        {
            get
            {
                owner_?.CheckThread();
                return generation_;
            }
        }

        /// <summary>
        /// Whether the stable index still carries the generation this object was taken at; false for a default value.
        /// </summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        public bool IsAlive
        {
            get
            {
                if (owner_ == null)
                {
                    return false;
                }
                owner_.CheckThread();
                return owner_.StillAt(set_, index_, generation_);
            }
        }

        /// <summary>
        /// Asks the owner to set a writable property to a value already in Sen's wire encoding, which is what the
        /// generated request methods hand it.
        /// </summary>
        /// <param name="propertyId">The property's id.</param>
        /// <param name="value">The value's wire encoding.</param>
        /// <param name="deadline">How long to wait for the owner's answer.</param>
        /// <returns>
        /// The owner's answer. The task faults with <see cref="CallFailedException"/> when no answer comes, with
        /// <see cref="CallFailureReason.ObjectGone"/> for an object that has gone.
        /// </returns>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// Refused for a property that is not writable or not the class's; Internal for a value not of its type.
        /// </exception>
        public Task<RequestOutcome> Request(uint propertyId, byte[] value, Deadline deadline)
        {
            if (owner_ == null)
            {
                return ObjectCalls.Gone("this names no object");
            }
            owner_.CheckThread();
            return owner_.Request(set_, index_, generation_, propertyId, value, deadline);
        }

        /// <summary>
        /// Calls a method with its arguments already in Sen's wire encoding, which is what the generated call methods
        /// hand it.
        /// </summary>
        /// <typeparam name="TResult">What the method answers, as <paramref name="decode"/> gives it.</typeparam>
        /// <param name="methodId">The method's id.</param>
        /// <param name="args">The arguments' wire encoding, in declaration order; null for none.</param>
        /// <param name="deadline">How long to wait for the answer.</param>
        /// <param name="decode">Decodes the answer's bytes; null answers the default value.</param>
        /// <returns>
        /// The decoded answer. The task faults with <see cref="CallFailedException"/> when the call does not answer,
        /// with <see cref="CallFailureReason.ObjectGone"/> for an object that has gone.
        /// </returns>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// Refused for a method the class lacks, a local method, or a value its type refuses; Internal for bytes that
        /// are not the arguments.
        /// </exception>
        public Task<TResult> Call<TResult>(uint methodId, byte[]? args, Deadline deadline, Func<byte[], TResult>? decode)
        {
            if (owner_ == null)
            {
                return ObjectCalls.Gone<TResult>("this names no object");
            }
            owner_.CheckThread();
            return owner_.Call(set_, index_, generation_, methodId, args, deadline, decode);
        }

        /// <summary>
        /// Calls a method that answers nothing, as <see cref="Call{TResult}"/> does; the task still ends with the call.
        /// </summary>
        /// <param name="methodId">The method's id.</param>
        /// <param name="args">The arguments' wire encoding, in declaration order; null for none.</param>
        /// <param name="deadline">How long to wait for the answer.</param>
        /// <returns>
        /// A task that ends with the call. It faults as <see cref="Call{TResult}"/>'s does.
        /// </returns>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">As for <see cref="Call{TResult}"/>.</exception>
        public Task Call(uint methodId, byte[]? args, Deadline deadline)
        {
            return Call<bool>(methodId, args, deadline, null);
        }

        /// <summary>
        /// Registers for an event, each delivery's arguments in Sen's wire encoding, which the generated On methods
        /// decode.
        /// </summary>
        /// <param name="eventId">The event's id.</param>
        /// <param name="deliver">Receives each delivery's arguments and its <see cref="EventInfo"/>.</param>
        /// <returns>The registration; disposing it ends it.</returns>
        /// <exception cref="SenException">
        /// Detached when the object has left its subscription, its subscription is disposed, or this names no object.
        /// </exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        public IDisposable OnEvent(uint eventId, Action<byte[], EventInfo> deliver)
        {
            if (owner_ == null)
            {
                throw new SenException(SenErrorKind.Detached, "this names no object");
            }
            owner_.CheckThread();
            return owner_.OnEvent(set_, index_, generation_, eventId, new RawDelivery(deliver));
        }

        /// <summary>
        /// Registers for a property's changes, each delivery carrying the property's id, the value's size and the
        /// value in Sen's wire encoding; the generated On..Changed methods decode it.
        /// </summary>
        /// <param name="propertyId">The property's id.</param>
        /// <param name="deliver">Receives each delivery's bytes and its <see cref="EventInfo"/>.</param>
        /// <returns>The registration; disposing it ends it.</returns>
        /// <exception cref="SenException">
        /// Detached when the object has left its subscription, its subscription is disposed, or this names no object.
        /// </exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        public IDisposable OnChanged(uint propertyId, Action<byte[], EventInfo> deliver)
        {
            if (owner_ == null)
            {
                throw new SenException(SenErrorKind.Detached, "this names no object");
            }
            owner_.CheckThread();
            return owner_.OnChanged(set_, index_, generation_, propertyId, new RawDelivery(deliver));
        }
    }
}
