// === Recording.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.IO;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// A recording Sen's recorder wrote, read from its folder with no kernel running. The types come from the
    /// recording itself, so no generated code is needed: values are read by name. Read the entries with a
    /// <see cref="RecordingCursor"/>, or with <see cref="Entries"/> and <see cref="Annotations"/>.
    /// </summary>
    /// <remarks>
    /// <para>
    /// A value read by name is a <c>bool</c>, <c>byte</c>, <c>short</c>, <c>ushort</c>, <c>int</c>, <c>uint</c>,
    /// <c>long</c>, <c>ulong</c>, <c>float</c> or <c>double</c> of the recorded width; a <c>string</c>; a
    /// <see cref="TimeStamp"/> or a <see cref="Duration"/>; an <c>IReadOnlyList&lt;object&gt;</c> for a sequence; an
    /// <c>IReadOnlyDictionary&lt;string, object&gt;</c> of the fields for a struct, its parents' included; and null
    /// for an optional with no value. An enum reads as its enumerator's name, or as its number when no enumerator has
    /// it; a quantity reads as its number, and a variant as a dictionary of two entries: "type", the qualified name of
    /// the alternative's type or the name of a basic type such as f64, and "value".
    /// </para>
    /// <para>
    /// A recording may be read from any thread; a cursor from one thread at a time. Dispose the recording when done:
    /// that releases its files and every cursor still open on it. An entry read before then keeps its own copy of
    /// what it holds, but reads its values through the recording, so read them before you dispose it.
    /// </para>
    /// </remarks>
    public sealed class Recording : IDisposable
    {
        private readonly object lock_ = new object();
        private readonly NativeApi api_;
        private readonly HashSet<RecordingCursor> cursors_ = new HashSet<RecordingCursor>();
        private readonly Dictionary<uint, RecordedTypeInfo> typeInfos_ = new Dictionary<uint, RecordedTypeInfo>();
        private IntPtr handle_;
        private RecordedTypes? types_;
        private IReadOnlyList<IndexedObject>? indexedObjects_;
        private IReadOnlyList<IndexedKeyframe>? indexedKeyframes_;

        private Recording(NativeApi api, IntPtr handle, string path, RecordingSummary summary)
        {
            api_ = api;
            handle_ = handle;
            Path = path;
            Summary = summary;
        }

        /// <summary>The folder the recording was opened from, as given.</summary>
        public string Path { get; }

        /// <summary>What the recording's summary file says.</summary>
        public RecordingSummary Summary { get; }

        /// <summary>Every type the recording holds, by qualified name.</summary>
        /// <exception cref="ObjectDisposedException">The recording is disposed.</exception>
        public RecordedTypes Types
        {
            get
            {
                lock (lock_)
                {
                    LiveLocked();
                    if (types_ == null)
                    {
                        object? names = ReadLocked(api_.RecordingTypeNames, "listing the recording's types");
                        List<string> list = new List<string>();
                        foreach (object? name in RecordedValues.Elements(names))
                        {
                            list.Add((string)name!);  // the library lists the names as strings
                        }
                        types_ = new RecordedTypes(this, list);
                    }
                    return types_;
                }
            }
        }

        /// <summary>
        /// The objects the recording indexed, which <see cref="OpenCursor(IndexedObject)"/> reads one at a time. The
        /// first read takes the index file.
        /// </summary>
        /// <exception cref="ObjectDisposedException">The recording is disposed.</exception>
        /// <exception cref="SenException">Refused when the index file does not read, at every read.</exception>
        public IReadOnlyList<IndexedObject> IndexedObjects
        {
            get
            {
                lock (lock_)
                {
                    LiveLocked();
                    if (indexedObjects_ == null)
                    {
                        object? listed = ReadLocked(api_.RecordingObjects, "reading the recording's object index");
                        List<IndexedObject> list = new List<IndexedObject>();
                        foreach (object? map in RecordedValues.Elements(listed))
                        {
                            list.Add(new IndexedObject(this,
                                                       new ObjectId(RecordedValues.Field<uint>(map, "objectId")),
                                                       RecordedValues.Field<uint>(map, "indexId"),
                                                       RecordedValues.Field<string>(map, "name"),
                                                       RecordedValues.Field<string>(map, "session"),
                                                       RecordedValues.Field<string>(map, "bus"),
                                                       RecordedValues.Field<string>(map, "type")));
                        }
                        indexedObjects_ = new ReadOnlyCollection<IndexedObject>(list);
                    }
                    return indexedObjects_;
                }
            }
        }

        /// <summary>
        /// The keyframes the recording indexed, in time order, which <see cref="OpenCursor(IndexedKeyframe)"/> starts a
        /// cursor from. Read as <see cref="IndexedObjects"/> is.
        /// </summary>
        /// <exception cref="ObjectDisposedException">The recording is disposed.</exception>
        /// <exception cref="SenException">Refused when the index file does not read, at every read.</exception>
        public IReadOnlyList<IndexedKeyframe> IndexedKeyframes
        {
            get
            {
                lock (lock_)
                {
                    LiveLocked();
                    if (indexedKeyframes_ == null)
                    {
                        object? listed = ReadLocked(api_.RecordingKeyframes, "reading the recording's keyframe index");
                        List<IndexedKeyframe> list = new List<IndexedKeyframe>();
                        foreach (object? map in RecordedValues.Elements(listed))
                        {
                            list.Add(new IndexedKeyframe(this,
                                                         RecordedValues.Field<ulong>(map, "offset"),
                                                         RecordedValues.Field<TimeStamp>(map, "time")));
                        }
                        indexedKeyframes_ = new ReadOnlyCollection<IndexedKeyframe>(list);
                    }
                    return indexedKeyframes_;
                }
            }
        }

        /// <summary>Opens the recording in that folder.</summary>
        /// <param name="path">The recording's folder; not null.</param>
        /// <returns>The open recording; dispose it when done.</returns>
        /// <exception cref="ArgumentNullException"><paramref name="path"/> is null.</exception>
        /// <exception cref="DirectoryNotFoundException">There is no folder at <paramref name="path"/>.</exception>
        /// <exception cref="SenException">Refused when the folder is not a recording Sen reads.</exception>
        public static Recording Open(string path)
        {
            if (path == null)
            {
                throw new ArgumentNullException(nameof(path));
            }
            NativeApi api = NativeApi.Get();
            IntPtr handle;
            Status status = api.RecordingOpen(Memory.NulTerminatedUtf8(path), out handle);
            // NotFound here is the folder, which .NET has its own exception for; a refusal is the db library's text.
            if (status == Status.NotFound)
            {
                throw new DirectoryNotFoundException(api.LastError());
            }
            Errors.Check(api, status, status == Status.Refused ? null : "opening the recording at " + path);
            try
            {
                RecordingSummaryInfo info = default;
                info.Size = (uint)System.Runtime.InteropServices.Marshal.SizeOf<RecordingSummaryInfo>();
                Errors.Check(api, api.RecordingSummaryGet(handle, ref info), "reading the recording's summary");
                RecordingSummary summary = new RecordingSummary(new TimeStamp(info.FirstTimeNs),
                                                                new TimeStamp(info.LastTimeNs),
                                                                info.KeyframeCount,
                                                                info.ObjectCount,
                                                                info.TypeCount,
                                                                info.AnnotationCount,
                                                                info.IndexedObjectCount);
                return new Recording(api, handle, path, summary);
            }
            catch
            {
                api.RecordingRelease(handle);
                throw;
            }
        }

        /// <summary>A cursor over every runtime entry, from the start: creations, keyframes, property changes,
        /// events and deletions, in the order they were recorded.</summary>
        /// <returns>The cursor, before its first entry; dispose it when done.</returns>
        /// <exception cref="ObjectDisposedException">The recording is disposed.</exception>
        public RecordingCursor OpenCursor()
        {
            return MakeCursor((IntPtr rec, out IntPtr cursor) => api_.RecordingCursorBegin(rec, out cursor),
                              "starting a cursor");
        }

        /// <summary>A cursor from an indexed keyframe: its first entry is that keyframe.</summary>
        /// <param name="keyframe">
        /// One of this recording's keyframes, from <see cref="IndexedKeyframes"/> or <see cref="FindNearestKeyframe"/>.
        /// </param>
        /// <returns>The cursor, before its first entry; dispose it when done.</returns>
        /// <exception cref="ArgumentException">The keyframe is not one of this recording's.</exception>
        /// <exception cref="ObjectDisposedException">The recording is disposed.</exception>
        /// <exception cref="SenException">Refused when the index file does not read.</exception>
        public RecordingCursor OpenCursor(IndexedKeyframe keyframe)
        {
            if (!ReferenceEquals(keyframe.Owner, this))
            {
                throw new ArgumentException("that keyframe is not one of this recording's", nameof(keyframe));
            }
            ulong offset = keyframe.Offset;
            return MakeCursor((IntPtr rec, out IntPtr cursor) => api_.RecordingCursorKeyframe(rec, offset, out cursor),
                              "starting a cursor at a keyframe");
        }

        /// <summary>A cursor over one indexed object's entries only.</summary>
        /// <param name="indexed">One of this recording's <see cref="IndexedObjects"/>; not null.</param>
        /// <returns>The cursor, before its first entry; dispose it when done.</returns>
        /// <exception cref="ArgumentNullException"><paramref name="indexed"/> is null.</exception>
        /// <exception cref="ArgumentException">The object is not one of this recording's.</exception>
        /// <exception cref="ObjectDisposedException">The recording is disposed.</exception>
        /// <exception cref="SenException">Refused when the index file does not read.</exception>
        public RecordingCursor OpenCursor(IndexedObject indexed)
        {
            if (indexed == null)
            {
                throw new ArgumentNullException(nameof(indexed));
            }
            if (!ReferenceEquals(indexed.Owner, this))
            {
                throw new ArgumentException("that object is not one of this recording's", nameof(indexed));
            }
            uint indexId = indexed.IndexId;
            return MakeCursor((IntPtr rec, out IntPtr cursor) => api_.RecordingCursorObject(rec, indexId, out cursor),
                              "starting a cursor over " + indexed.Name);
        }

        /// <summary>A cursor over the annotations, whose entries are <see cref="AnnotationEntry"/>s and then an
        /// <see cref="EndEntry"/>.</summary>
        /// <returns>The cursor, before its first entry; dispose it when done.</returns>
        /// <exception cref="ObjectDisposedException">The recording is disposed.</exception>
        public RecordingCursor OpenAnnotationCursor()
        {
            return MakeCursor((IntPtr rec, out IntPtr cursor) => api_.RecordingCursorAnnotations(rec, out cursor),
                              "starting a cursor over the annotations");
        }

        /// <summary>Every runtime entry from the start, as <see cref="OpenCursor()"/> gives them, without the
        /// <see cref="EndEntry"/>. The cursor behind it is disposed when the enumeration ends.</summary>
        /// <returns>The entries, each read as the enumeration reaches it.</returns>
        /// <exception cref="ObjectDisposedException">Thrown by the enumeration: the recording is disposed.</exception>
        /// <exception cref="SenException">
        /// Thrown by the enumeration: Internal when the file does not read on, as <see cref="RecordingCursor.Advance"/>
        /// says.
        /// </exception>
        public IEnumerable<RecordingEntry> Entries()
        {
            using (RecordingCursor cursor = OpenCursor())
            {
                while (cursor.Advance())
                {
                    yield return cursor.Entry!;  // Advance has moved it on to an entry
                }
            }
        }

        /// <summary>Every annotation, as <see cref="OpenAnnotationCursor"/> gives them. The cursor behind it is
        /// disposed when the enumeration ends.</summary>
        /// <returns>The annotations, each read as the enumeration reaches it.</returns>
        /// <exception cref="ObjectDisposedException">Thrown by the enumeration: the recording is disposed.</exception>
        /// <exception cref="SenException">
        /// Thrown by the enumeration: Internal when the file does not read on, as <see cref="RecordingCursor.Advance"/>
        /// says.
        /// </exception>
        public IEnumerable<AnnotationEntry> Annotations()
        {
            using (RecordingCursor cursor = OpenAnnotationCursor())
            {
                while (cursor.Advance())
                {
                    yield return (AnnotationEntry)cursor.Entry!;  // as in Entries
                }
            }
        }

        /// <summary>
        /// The indexed keyframe nearest <paramref name="time"/>, before or after it, the later one on a tie.
        /// </summary>
        /// <param name="time">The time to look near.</param>
        /// <returns>The keyframe, or null when the recording indexed none.</returns>
        /// <exception cref="ObjectDisposedException">The recording is disposed.</exception>
        /// <exception cref="SenException">Refused when the index file does not read.</exception>
        public IndexedKeyframe? FindNearestKeyframe(TimeStamp time)
        {
            lock (lock_)
            {
                LiveLocked();
                byte found;
                ulong offset;
                long atNs;
                Status status = api_.RecordingKeyframeNearest(handle_, time.NanosecondsSinceEpoch, out found, out offset, out atNs);
                CheckLocked(status, "finding the nearest keyframe");
                return found != 0 ? new IndexedKeyframe(this, offset, new TimeStamp(atNs)) : (IndexedKeyframe?)null;
            }
        }

        /// <summary>Releases the recording's files and every cursor still open on it. Calling it again does nothing.</summary>
        public void Dispose()
        {
            lock (lock_)
            {
                if (handle_ == IntPtr.Zero)
                {
                    return;
                }
                foreach (RecordingCursor cursor in cursors_)
                {
                    cursor.ReleaseLocked();
                }
                cursors_.Clear();
                api_.RecordingRelease(handle_);
                handle_ = IntPtr.Zero;
            }
        }

        internal delegate Status MakeFn(IntPtr recording, out IntPtr cursor);

        internal delegate Status SizedFn(byte[] buffer, UIntPtr cap, out UIntPtr needed);

        internal object Lock
        {
            get { return lock_; }
        }

        internal NativeApi NativeApiLocked
        {
            get { return api_; }
        }

        internal void LiveLocked()
        {
            if (handle_ == IntPtr.Zero)
            {
                throw new ObjectDisposedException(nameof(Recording),
                                                  "the recording has been disposed; read an entry's values before disposing it");
            }
        }

        internal void Forget(RecordingCursor cursor)
        {
            cursors_.Remove(cursor);
        }

        /// <summary>A numbered type's name and, for a class, its properties; asked of the library once per number.</summary>
        internal RecordedTypeInfo TypeInfoLocked(uint number)
        {
            RecordedTypeInfo? info;
            if (typeInfos_.TryGetValue(number, out info))
            {
                return info;
            }
            LiveLocked();
            object? read = RecordedValues.Decode(SizedLocked((byte[] buffer, UIntPtr cap, out UIntPtr needed) =>
                                                                 api_.RecordingTypeInfo(handle_, number, buffer, cap, out needed),
                                                             "reading a recorded type"));
            IReadOnlyList<object?> properties = RecordedValues.Elements(RecordedValues.Field<object>(read, "properties"));
            string[] names = new string[properties.Count];
            uint[] types = new uint[properties.Count];
            for (int i = 0; i < properties.Count; i++)
            {
                names[i] = RecordedValues.Field<string>(properties[i], "name");
                types[i] = RecordedValues.Field<uint>(properties[i], "type");
            }
            info = new RecordedTypeInfo(RecordedValues.Field<string>(read, "name"), names, types);
            typeInfos_.Add(number, info);
            return info;
        }

        /// <summary>Recorded bytes read by name as a numbered type, or as a numbered event's arguments.</summary>
        internal object? DecodeLocked(RecordingDecodeFn decode, uint number, byte[] bytes, int offset, int length, string what)
        {
            LiveLocked();
            byte[] read = SizedLocked((byte[] buffer, UIntPtr cap, out UIntPtr needed) =>
                                      {
                                          ref byte first = ref length == 0 ? ref NoBytes[0] : ref bytes[offset];
                                          return decode(handle_, number, ref first, (UIntPtr)(ulong)length, buffer, cap, out needed);
                                      },
                                      what);
            return RecordedValues.Decode(read);
        }

        internal object? DescribeLocked(string qualifiedName)
        {
            LiveLocked();
            byte[] name = Memory.NulTerminatedUtf8(qualifiedName);
            byte[]? read = SizedLocked((byte[] buffer, UIntPtr cap, out UIntPtr needed) =>
                                          api_.RecordingTypeDescribe(handle_, name, buffer, cap, out needed),
                                      "describing " + qualifiedName,
                                      Status.NotFound);
            return read == null ? null : RecordedValues.Decode(read);
        }

        /// <summary>A sized read of an entry that always finds something.</summary>
        internal byte[] SizedLocked(SizedFn read, string what)
        {
            return SizedLocked(read, what, Status.Ok)!;  // with no absent status, a read answers bytes or throws
        }

        /// <summary>
        /// One sized read: ask with a buffer, then again with what the library needed. Null when the library answers
        /// <paramref name="absent"/>, for an entry that may find nothing.
        /// </summary>
        internal byte[]? SizedLocked(SizedFn read, string what, Status absent)
        {
            byte[] buffer = new byte[256];
            while (true)
            {
                UIntPtr needed;
                Status status = read(buffer, (UIntPtr)(ulong)buffer.Length, out needed);
                ulong length = (ulong)needed;
                if (status == Status.Ok)
                {
                    if (length < (ulong)buffer.Length)
                    {
                        Array.Resize(ref buffer, (int)length);
                    }
                    return buffer;
                }
                if (absent != Status.Ok && status == absent)
                {
                    return null;
                }
                if (status != Status.BufferTooSmall)
                {
                    CheckLocked(status, what);
                }
                if (length <= (ulong)buffer.Length || length > int.MaxValue)
                {
                    // It refused and asked for no more than it already had, or for more than an array holds; growing
                    // on either would loop for ever or fail later.
                    throw new SenException(SenErrorKind.Internal,
                                           what + ": the library asked for " + length + " bytes with " + buffer.Length + " given");
                }
                buffer = new byte[(int)length];
            }
        }

        internal void CheckLocked(Status status, string what)
        {
            Errors.Check(api_, status, what);
        }

        private static readonly byte[] NoBytes = new byte[1];

        private object? ReadLocked(RecordingReadFn read, string what)
        {
            return RecordedValues.Decode(SizedLocked((byte[] buffer, UIntPtr cap, out UIntPtr needed) =>
                                                         read(handle_, buffer, cap, out needed),
                                                     what));
        }

        private RecordingCursor MakeCursor(MakeFn make, string what)
        {
            lock (lock_)
            {
                LiveLocked();
                IntPtr native;
                CheckLocked(make(handle_, out native), what);
                RecordingCursor cursor = new RecordingCursor(this, native);
                cursors_.Add(cursor);
                return cursor;
            }
        }
    }
}
