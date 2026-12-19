// === RecordingIndexes.cs =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>
    /// An object the recording indexed, as <see cref="Recording.IndexedObjects"/> lists it, which
    /// <see cref="Recording.OpenCursor(IndexedObject)"/> reads alone.
    /// </summary>
    public sealed class IndexedObject
    {
        internal IndexedObject(Recording owner, ObjectId objectId, uint indexId, string name, string session,
                               string bus, string className)
        {
            Owner = owner;
            ObjectId = objectId;
            IndexId = indexId;
            Name = name;
            Session = session;
            Bus = bus;
            ClassName = className;
        }

        /// <summary>The object's id.</summary>
        public ObjectId ObjectId { get; }

        /// <summary>The object's number in the recording's index.</summary>
        public uint IndexId { get; }

        /// <summary>The object's name.</summary>
        public string Name { get; }

        /// <summary>The name of the session the object was on.</summary>
        public string Session { get; }

        /// <summary>The name of the bus the object was on.</summary>
        public string Bus { get; }

        /// <summary>The qualified name of the object's class.</summary>
        public string ClassName { get; }

        internal Recording Owner { get; }
    }

    /// <summary>
    /// A keyframe the recording indexed, as <see cref="Recording.IndexedKeyframes"/> lists it, which
    /// <see cref="Recording.OpenCursor(IndexedKeyframe)"/> starts a cursor from.
    /// </summary>
    public readonly struct IndexedKeyframe
    {
        internal IndexedKeyframe(Recording owner, ulong offset, TimeStamp time)
        {
            Owner = owner;
            Offset = offset;
            Time = time;
        }

        /// <summary>Where the keyframe starts in the recording's runtime file.</summary>
        public ulong Offset { get; }

        /// <summary>When the keyframe was recorded.</summary>
        public TimeStamp Time { get; }

        internal Recording Owner { get; }
    }
}
