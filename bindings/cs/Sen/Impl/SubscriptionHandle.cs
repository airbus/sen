// === SubscriptionHandle.cs ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.ComponentModel;
using Sen.Interop;

namespace Sen.Impl
{
    /// <summary>
    /// What a generated Name.Subscribe hands its subscription's constructor. It names an open subscription and
    /// carries nothing an author can reach.
    /// </summary>
    [EditorBrowsable(EditorBrowsableState.Never)]
    public sealed class SubscriptionHandle
    {
        private bool consumed_;

        /// <summary>For tests only: a subscription over a store of the test's, with no component.</summary>
        internal SubscriptionHandle(INativeSubscription native)
            : this(native, null)
        {
        }

        // The component that opened it. The owner rides here because the subscription's own constructor is the
        // shape generated subscriptions derive from, and it stays as it is. A null owner is a subscription with no
        // component.
        internal SubscriptionHandle(INativeSubscription native, IObjectHost? owner)
        {
            Native = native;
            Owner = owner;
        }

        internal INativeSubscription Native { get; }

        internal IObjectHost? Owner { get; }

        /// <summary>
        /// Opens a subscription to one class on the bus the query's FROM names, on the component's thread.
        /// </summary>
        /// <param name="context">The run context of the component that subscribes; not null.</param>
        /// <param name="query">Sen's query, which names its bus in FROM; not null.</param>
        /// <param name="classQualifiedName">
        /// The qualified name of the class the query selects; not null or empty.
        /// </param>
        /// <param name="propertyIds">The properties the rows carry; null or empty selects every property.</param>
        /// <returns>The handle the generated subscription's constructor takes.</returns>
        /// <exception cref="ArgumentNullException">
        /// <paramref name="context"/> or <paramref name="query"/> is null.
        /// </exception>
        /// <exception cref="ArgumentException"><paramref name="classQualifiedName"/> is null or empty.</exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// State before the run starts or once the component's stop has begun; Refused for an unknown class, a WHERE
        /// member the class lacks, or a query that names no bus or does not select the class; Internal for a query Sen
        /// cannot compile.
        /// </exception>
        public static SubscriptionHandle Open(RunContext context, string query, string classQualifiedName,
                                              uint[]? propertyIds)
        {
            if (context == null)
            {
                throw new ArgumentNullException(nameof(context));
            }
            if (query == null)
            {
                throw new ArgumentNullException(nameof(query));
            }
            if (string.IsNullOrEmpty(classQualifiedName))
            {
                throw new ArgumentException("a typed subscription names its class", nameof(classQualifiedName));
            }
            return context.Owner.Core.OpenSubscription(context.Owner, query, classQualifiedName, propertyIds);
        }

        /// <summary>
        /// As <see cref="Open(RunContext, string, string, uint[])"/>, linking the class's package first if this process
        /// has not. What a generated subscription calls.
        /// </summary>
        /// <param name="context">The run context of the component that subscribes; not null.</param>
        /// <param name="query">Sen's query, which names its bus in FROM; not null.</param>
        /// <param name="classQualifiedName">
        /// The qualified name of the class the query selects; not null or empty.
        /// </param>
        /// <param name="propertyIds">The properties the rows carry; null or empty selects every property.</param>
        /// <param name="package">The class's generated package; null links nothing.</param>
        /// <returns>The handle the generated subscription's constructor takes.</returns>
        /// <exception cref="ArgumentNullException">
        /// <paramref name="context"/> or <paramref name="query"/> is null.
        /// </exception>
        /// <exception cref="ArgumentException"><paramref name="classQualifiedName"/> is null or empty.</exception>
        /// <exception cref="DllNotFoundException">The package's glue library is not found.</exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// As for <see cref="Open(RunContext, string, string, uint[])"/>; also State when the running kernel lacks the
        /// package, with the remedy in the message, and Refused for a glue library generated from other inputs.
        /// </exception>
        public static SubscriptionHandle Open(RunContext context, string query, string classQualifiedName,
                                              uint[]? propertyIds, ModelPackage? package)
        {
            if (context == null)
            {
                throw new ArgumentNullException(nameof(context));
            }
            if (package != null)
            {
                Glue.Link(context.Owner.NativeApi, package);
            }
            return Open(context, query, classQualifiedName, propertyIds);
        }

        /// <summary>Taken by the one subscription built over it; two would patch the same rows.</summary>
        internal void Consume()
        {
            if (consumed_)
            {
                throw new InvalidOperationException("a subscription handle carries one subscription, and this "
                                                    + "one has been used");
            }
            consumed_ = true;
        }
    }
}
