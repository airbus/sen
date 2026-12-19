// === RecordingEntries.cs =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System.Collections.Generic;
using System.Collections.ObjectModel;
using Sen.Impl;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// One entry of a recording, of one of the kinds that derive from it, such as <see cref="PropertyChangeEntry"/>.
    /// It keeps what it holds after its cursor moves on.
    /// </summary>
    public abstract class RecordingEntry
    {
        // sen.h's sen_recording_entry_kind.
        private const int KindNone = 0;
        private const int KindPropertyChange = 1;
        private const int KindEvent = 2;
        private const int KindKeyframe = 3;
        private const int KindCreation = 4;
        private const int KindDeletion = 5;
        private const int KindAnnotation = 6;
        private const int KindEnd = 7;

        internal RecordingEntry(TimeStamp time)
        {
            Time = time;
        }

        /// <summary>When the entry was recorded.</summary>
        public TimeStamp Time { get; }

        /// <summary>The entry a cursor reported, from its kind and its detail in sen.h's encoding.</summary>
        internal static RecordingEntry From(Recording owner, in RecordingEntryInfo info, byte[] detail)
        {
            TimeStamp time = new TimeStamp(info.TimeNs);
            ObjectId objectId = new ObjectId(info.ObjectId);
            WireCursor wire = new WireCursor(detail, 0, detail.Length);
            RecordingEntry entry;
            switch (info.Kind)
            {
                case KindPropertyChange:
                {
                    uint type = wire.ReadUInt32();
                    string name = wire.ReadUtf8().ToString();
                    int length = wire.ReadCount(1);
                    int at = wire.Take(length);
                    entry = new PropertyChangeEntry(owner, time, objectId, name, type, detail, at, length);
                    break;
                }
                case KindEvent:
                {
                    uint number = wire.ReadUInt32();
                    string name = wire.ReadUtf8().ToString();
                    int length = wire.ReadCount(1);
                    int at = wire.Take(length);
                    entry = new EventEntry(owner, time, objectId, name, number, detail, at, length);
                    break;
                }
                case KindKeyframe:
                {
                    // A snapshot takes at least its id, three string counts, its class and its property count.
                    int count = wire.ReadCount(24);
                    ObjectSnapshot[] snapshots = new ObjectSnapshot[count];
                    for (int i = 0; i < count; i++)
                    {
                        snapshots[i] = ObjectSnapshot.From(owner, ref wire, detail);
                    }
                    entry = new KeyframeEntry(time, new ReadOnlyCollection<ObjectSnapshot>(snapshots));
                    break;
                }
                case KindCreation:
                    entry = new CreationEntry(time, ObjectSnapshot.From(owner, ref wire, detail));
                    break;
                case KindDeletion:
                    entry = new DeletionEntry(time, objectId);
                    break;
                case KindAnnotation:
                {
                    uint type = wire.ReadUInt32();
                    int length = wire.ReadCount(1);
                    int at = wire.Take(length);
                    entry = new AnnotationEntry(owner, time, type, detail, at, length);
                    break;
                }
                case KindEnd:
                    entry = new EndEntry(time);
                    break;
                case KindNone:
                default:
                    throw new SenException(SenErrorKind.Internal, "a cursor moved on to an entry of kind " + info.Kind);
            }
            if (wire.Remaining != 0)
            {
                throw new SenException(SenErrorKind.Internal,
                                       wire.Remaining + " byte(s) are left over after an entry of kind " + info.Kind);
            }
            return entry;
        }
    }

    /// <summary>A property of an object took a new value.</summary>
    public sealed class PropertyChangeEntry : RecordingEntry
    {
        private readonly LazyRecordedValue value_;

        internal PropertyChangeEntry(Recording owner, TimeStamp time, ObjectId objectId, string name, uint type,
                                     byte[] detail, int at, int length)
            : base(time)
        {
            ObjectId = objectId;
            Name = name;
            value_ = new LazyRecordedValue(owner, LazyRecordedValue.Kind.PropertyValue, name, type, detail, at, length);
        }

        /// <summary>The object whose property changed.</summary>
        public ObjectId ObjectId { get; }

        /// <summary>The property's name.</summary>
        public string Name { get; }

        /// <summary>
        /// The new value, read by name the first time it is asked for; see <see cref="Recording"/> for what each type
        /// reads as.
        /// </summary>
        /// <exception cref="System.ObjectDisposedException">
        /// The recording was disposed before the value was first read.
        /// </exception>
        /// <exception cref="SenException">Internal when the bytes do not read as the property's type.</exception>
        public object? Value
        {
            get { return value_.Get(); }
        }
    }

    /// <summary>An object emitted an event.</summary>
    public sealed class EventEntry : RecordingEntry
    {
        private readonly LazyRecordedValue args_;

        internal EventEntry(Recording owner, TimeStamp time, ObjectId objectId, string name, uint number, byte[] detail,
                            int at, int length)
            : base(time)
        {
            ObjectId = objectId;
            Name = name;
            args_ = new LazyRecordedValue(owner, LazyRecordedValue.Kind.EventArguments, name, number, detail, at,
                                          length);
        }

        /// <summary>The object that emitted the event.</summary>
        public ObjectId ObjectId { get; }

        /// <summary>The event's name.</summary>
        public string Name { get; }

        /// <summary>
        /// The arguments, read by name the first time they are asked for, one per argument in declaration order.
        /// </summary>
        /// <exception cref="System.ObjectDisposedException">
        /// The recording was disposed before they were first read.
        /// </exception>
        /// <exception cref="SenException">Internal when the bytes do not read as the event's arguments.</exception>
        public IReadOnlyList<object?> Args
        {
            get { return RecordedValues.Elements(args_.Get()); }
        }
    }

    /// <summary>The state of every recorded object at one time: one snapshot per object.</summary>
    public sealed class KeyframeEntry : RecordingEntry
    {
        internal KeyframeEntry(TimeStamp time, IReadOnlyList<ObjectSnapshot> snapshots)
            : base(time)
        {
            Snapshots = snapshots;
        }

        /// <summary>One snapshot per object present at the time.</summary>
        public IReadOnlyList<ObjectSnapshot> Snapshots { get; }
    }

    /// <summary>An object appeared, and its state when it did.</summary>
    public sealed class CreationEntry : RecordingEntry
    {
        internal CreationEntry(TimeStamp time, ObjectSnapshot snapshot)
            : base(time)
        {
            Snapshot = snapshot;
        }

        /// <summary>The object as it was created.</summary>
        public ObjectSnapshot Snapshot { get; }
    }

    /// <summary>An object went away.</summary>
    public sealed class DeletionEntry : RecordingEntry
    {
        internal DeletionEntry(TimeStamp time, ObjectId objectId)
            : base(time)
        {
            ObjectId = objectId;
        }

        /// <summary>The object that went away.</summary>
        public ObjectId ObjectId { get; }
    }

    /// <summary>A value someone attached to the recording at a time.</summary>
    public sealed class AnnotationEntry : RecordingEntry
    {
        private readonly Recording owner_;
        private readonly uint type_;
        private readonly LazyRecordedValue value_;

        internal AnnotationEntry(Recording owner, TimeStamp time, uint type, byte[] detail, int at, int length)
            : base(time)
        {
            owner_ = owner;
            type_ = type;
            value_ = new LazyRecordedValue(owner, LazyRecordedValue.Kind.AnnotationValue, null, type, detail, at,
                                           length);
        }

        /// <summary>The value's type: a qualified name for a type of a package, a basic type's name such as f64.</summary>
        /// <exception cref="System.ObjectDisposedException">
        /// The recording was disposed before this type was first read.
        /// </exception>
        public string Type
        {
            get
            {
                lock (owner_.Lock)
                {
                    return owner_.TypeInfoLocked(type_).Name;
                }
            }
        }

        /// <summary>
        /// The value, read by name the first time it is asked for; see <see cref="Recording"/> for what each type reads
        /// as.
        /// </summary>
        /// <exception cref="System.ObjectDisposedException">
        /// The recording was disposed before the value was first read.
        /// </exception>
        /// <exception cref="SenException">Internal when the bytes do not read as the value's type.</exception>
        public object? Value
        {
            get { return value_.Get(); }
        }
    }

    /// <summary>The end of what a cursor reads.</summary>
    public sealed class EndEntry : RecordingEntry
    {
        internal EndEntry(TimeStamp time)
            : base(time)
        {
        }
    }

    /// <summary>
    /// A recorded value's bytes, read by name the first time they are asked for. The text that names the value, should
    /// the read fail, is built at that read and not before.
    /// </summary>
    internal sealed class LazyRecordedValue
    {
        private readonly Recording owner_;
        private readonly Kind kind_;
        private readonly string? name_;
        private readonly uint number_;
        private readonly byte[] detail_;
        private readonly int at_;
        private readonly int length_;
        private bool read_;
        private object? value_;

        internal LazyRecordedValue(Recording owner, Kind kind, string? name, uint number, byte[] detail, int at,
                                   int length)
        {
            owner_ = owner;
            kind_ = kind;
            name_ = name;
            number_ = number;
            detail_ = detail;
            at_ = at;
            length_ = length;
        }

        /// <summary>What the bytes are, which says how they are read and what a failed read names.</summary>
        internal enum Kind
        {
            PropertyValue,
            EventArguments,
            AnnotationValue
        }

        /// <summary>Whether there are bytes at all: a snapshot has none for a property it did not record.</summary>
        internal bool Present
        {
            get { return length_ != 0; }
        }

        internal object? Get()
        {
            lock (owner_.Lock)
            {
                if (!read_)
                {
                    NativeApi api = owner_.NativeApiLocked;
                    RecordingDecodeFn decode = kind_ == Kind.EventArguments ? api.RecordingEventArgs : api.RecordingValue;
                    value_ = owner_.DecodeLocked(decode, number_, detail_, at_, length_, Describe());
                    read_ = true;
                }
                return value_;
            }
        }

        private string Describe()
        {
            switch (kind_)
            {
                case Kind.EventArguments:
                    return "reading the arguments of " + name_;
                case Kind.AnnotationValue:
                    return "reading an annotation's value";
                default:
                    return "reading the value of " + name_;
            }
        }
    }
}
