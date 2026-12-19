// === Snapshot.cs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Buffers;

namespace Sen
{
    /// <summary>
    /// A copy of a subscription's rows, readable from any thread until it is disposed. The bytes a row's strings
    /// and sequences point at are never rewritten, so the copy needs none of them moved and none of them copied.
    /// </summary>
    /// <typeparam name="TRow">The subscription's generated row.</typeparam>
    public sealed class Snapshot<TRow> : IDisposable
        where TRow : struct
    {
        private TRow[]? rows_;
        private int count_;

        internal Snapshot(TRow[] rows, int count)
        {
            rows_ = ArrayPool<TRow>.Shared.Rent(count);
            count_ = count;
            new ReadOnlySpan<TRow>(rows, 0, count).CopyTo(new Span<TRow>(rows_, 0, count));
        }

        /// <summary>The copied rows.</summary>
        /// <exception cref="ObjectDisposedException">The snapshot is disposed.</exception>
        public ReadOnlySpan<TRow> Rows
        {
            get
            {
                if (rows_ == null)
                {
                    throw new ObjectDisposedException(nameof(Snapshot<TRow>));
                }
                return new ReadOnlySpan<TRow>(rows_, 0, count_);
            }
        }

        /// <summary>Gives the rows' array back to the shared pool, cleared; a second call does nothing.</summary>
        public void Dispose()
        {
            if (rows_ == null)
            {
                return;
            }
            // The rows hold references into the runtime's byte store; clearing lets those arrays go.
            ArrayPool<TRow>.Shared.Return(rows_, clearArray: true);
            rows_ = null;
            count_ = 0;
        }
    }
}
