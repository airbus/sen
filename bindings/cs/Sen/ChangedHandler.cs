// === ChangedHandler.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>
    /// A change watch's handler. It runs on the component's thread, inside its drain. Both arguments come by value, so
    /// a lambda needs no parameter types.
    /// </summary>
    /// <typeparam name="T">The property's type.</typeparam>
    /// <param name="value">The property's value, as the owner's generated getter reads it at the delivery.</param>
    /// <param name="info">What comes with the change: the commit time it carries.</param>
    public delegate void ChangedHandler<T>(T value, EventInfo info);
}
