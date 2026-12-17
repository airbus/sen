// === RecordingSummary.cs =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>What a recording's summary file says, as <see cref="Recording.Summary"/> reads it.</summary>
    public readonly struct RecordingSummary
    {
        internal RecordingSummary(TimeStamp firstTime,
                                  TimeStamp lastTime,
                                  uint keyframeCount,
                                  uint objectCount,
                                  uint typeCount,
                                  uint annotationCount,
                                  uint indexedObjectCount)
        {
            FirstTime = firstTime;
            LastTime = lastTime;
            KeyframeCount = keyframeCount;
            ObjectCount = objectCount;
            TypeCount = typeCount;
            AnnotationCount = annotationCount;
            IndexedObjectCount = indexedObjectCount;
        }

        /// <summary>The time of the first entry.</summary>
        public TimeStamp FirstTime { get; }

        /// <summary>The time of the last entry.</summary>
        public TimeStamp LastTime { get; }

        /// <summary>How many keyframes were written.</summary>
        public uint KeyframeCount { get; }

        /// <summary>How many objects were recorded.</summary>
        public uint ObjectCount { get; }

        /// <summary>How many types were written.</summary>
        public uint TypeCount { get; }

        /// <summary>How many annotations were written.</summary>
        public uint AnnotationCount { get; }

        /// <summary>
        /// How many objects were indexed, so that <see cref="Recording.OpenCursor(IndexedObject)"/> can read each
        /// alone.
        /// </summary>
        public uint IndexedObjectCount { get; }
    }
}
