// === RecordingCursor.cs ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// Walks a recording's entries one at a time, as one of <see cref="Recording"/>'s OpenCursor methods starts it.
    /// Use it from one thread at a time, and dispose it when done; disposing the recording disposes it too.
    /// </summary>
    public sealed class RecordingCursor : IDisposable
    {
        private static readonly byte[] NoDetail = new byte[0];

        private readonly Recording owner_;
        private IntPtr handle_;
        private RecordingEntry? entry_;
        private bool failed_;

        internal RecordingCursor(Recording owner, IntPtr handle)
        {
            owner_ = owner;
            handle_ = handle;
        }

        /// <summary>True before the first <see cref="Advance"/>.</summary>
        public bool AtStart
        {
            get { return entry_ == null; }
        }

        /// <summary>True once the cursor has reached the end of what it reads.</summary>
        public bool AtEnd
        {
            get { return entry_ is EndEntry; }
        }

        /// <summary>The entry the cursor is on; null before the first <see cref="Advance"/>.</summary>
        public RecordingEntry? Entry
        {
            get { return entry_; }
        }

        /// <summary>Moves to the next entry. At the <see cref="EndEntry"/> the cursor stays.</summary>
        /// <returns>True when the cursor is on an entry; false once it is on the <see cref="EndEntry"/>.</returns>
        /// <exception cref="ObjectDisposedException">The cursor or its recording is disposed.</exception>
        /// <exception cref="SenException">
        /// Internal when the file does not read on; the cursor is then at its end, and later calls return false.
        /// </exception>
        public bool Advance()
        {
            lock (owner_.Lock)
            {
                owner_.LiveLocked();
                if (handle_ == IntPtr.Zero)
                {
                    throw new ObjectDisposedException(nameof(RecordingCursor));
                }
                if (failed_)
                {
                    return false;
                }
                NativeApi api = owner_.NativeApiLocked;
                RecordingEntryInfo info = default;
                info.Size = (uint)Marshal.SizeOf<RecordingEntryInfo>();
                Status status = api.RecordingCursorAdvance(handle_, ref info);
                try
                {
                    owner_.CheckLocked(status, "reading the recording on");
                    entry_ = ReadLocked(api, info);
                }
                catch
                {
                    // The native cursor has moved past what could not be read; stopping here keeps the walk from
                    // skipping it in silence.
                    failed_ = true;
                    entry_ = new EndEntry(new TimeStamp(0));
                    throw;
                }
                return !(entry_ is EndEntry);
            }
        }

        /// <summary>Releases the cursor. Calling it again does nothing.</summary>
        public void Dispose()
        {
            lock (owner_.Lock)
            {
                if (handle_ != IntPtr.Zero)
                {
                    ReleaseLocked();
                    owner_.Forget(this);
                }
            }
        }

        internal void ReleaseLocked()
        {
            owner_.NativeApiLocked.RecordingCursorRelease(handle_);
            handle_ = IntPtr.Zero;
        }

        private RecordingEntry ReadLocked(NativeApi api, in RecordingEntryInfo info)
        {
            byte[] detail = NoDetail;
            if (info.DetailSize != 0)
            {
                if (info.DetailSize > int.MaxValue)
                {
                    throw new SenException(SenErrorKind.Internal,
                                           "an entry of " + info.DetailSize + " bytes is more than an array holds");
                }
                detail = new byte[(int)info.DetailSize];
                UIntPtr needed;
                owner_.CheckLocked(api.RecordingCursorDetail(handle_, detail, (UIntPtr)(ulong)detail.Length, out needed),
                                   "reading an entry");
                if ((ulong)needed != info.DetailSize)
                {
                    throw new SenException(SenErrorKind.Internal,
                                           "an entry said it holds " + info.DetailSize + " bytes and gave " + (ulong)needed);
                }
            }
            return RecordingEntry.From(owner_, info, detail);
        }
    }
}
