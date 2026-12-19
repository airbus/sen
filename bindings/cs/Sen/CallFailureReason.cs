// === CallFailureReason.cs ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>Why a call did not answer, as a <see cref="CallFailedException"/> reports it.</summary>
    public enum CallFailureReason
    {
        /// <summary>
        /// The body threw, and the message is its text. Across processes, Sen also reports a lost object this way, with
        /// its own text.
        /// </summary>
        BodyThrew,

        /// <summary>
        /// The object no longer exists, was removed, or its process had gone when the call was made, in this process or
        /// another. A call fails this way too on an object that has left its subscription, on any object once its
        /// subscription is disposed or the run has ended, on a default value of the object type, and on a C# object
        /// whose deferred method had not answered when its owner stopped.
        /// </summary>
        ObjectGone,

        /// <summary>The connection to the owner's process went before the answer arrived.</summary>
        ConnectionLost,

        /// <summary>
        /// The caller's deadline passed, whatever process the owner is in. The call still runs to its answer.
        /// </summary>
        Deadline,

        /// <summary>
        /// The calling component stopped before the answer came or, for a call made by an object that the YAML file
        /// builds, that object was removed from its pipeline.
        /// </summary>
        CallerStopped
    }
}
