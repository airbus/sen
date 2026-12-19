// === IObject.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading.Tasks;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// What every object of a subscription has, whatever its class, as C++'s sen::Object. Every generated class
    /// implements it; reaching an object through this interface boxes it, so the generated forms are typed exactly.
    /// </summary>
    public interface IObject
    {
        /// <summary>The object's id, as C++'s getId().</summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        ObjectId Id { get; }

        /// <summary>The object's name, as C++'s getName().</summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        /// <exception cref="SenException">
        /// Detached: the object has left its subscription, the subscription is disposed, or this is a default value.
        /// </exception>
        string Name { get; }

        /// <summary>
        /// Whether the object is still in its subscription, where a call can reach it; false for a default value.
        /// </summary>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        bool IsAlive { get; }
    }

    // What an object asks of the subscription it came from: the thread rule, whether it is still there, and the
    // way to reach it for a request, a call or a registration.
    internal interface IObjectOwner
    {
        void CheckThread();

        bool StillAt(uint set, uint index, uint generation);

        string NameOf(uint set, uint index, uint generation);

        Task<RequestOutcome> Request(uint set, uint index, uint generation, uint propertyId, byte[]? value,
                                     Deadline deadline);

        Task<TResult> Call<TResult>(uint set, uint index, uint generation, uint methodId, byte[]? args,
                                    Deadline deadline, Func<byte[], TResult>? decode);

        IDisposable OnEvent(uint set, uint index, uint generation, uint eventId, RawDelivery deliver);

        IDisposable OnChanged(uint set, uint index, uint generation, uint propertyId, RawDelivery deliver);
    }
}
