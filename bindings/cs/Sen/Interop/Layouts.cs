// === Layouts.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;

namespace Sen.Interop
{
    // The ABI structs, mirrored field for field. Each carries its field names in declaration order, which the
    // check at declare compares with the size and offsets the C library was compiled with (sen_abi_layout).

    [StructLayout(LayoutKind.Sequential)]
    internal struct ComponentDesc
    {
        public uint Size;
        public uint Group;
        public IntPtr Name;
        public IntPtr ParamsYaml;
        public long CycleNs;
        public byte RealTimeOnly;
        public byte ReservedA;
        public byte ReservedB;
        public byte ReservedC;
        public uint Reserved1;

        // reserved[3] is one C field, so the three bytes are one name here.
        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Group), nameof(Name), nameof(ParamsYaml), nameof(CycleNs), nameof(RealTimeOnly),
            nameof(ReservedA), nameof(Reserved1)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct ComponentHooks
    {
        public uint Size;
        public uint Reserved0;
        public IntPtr User;
        public IntPtr UserFree;
        public IntPtr Preload;
        public IntPtr Load;
        public IntPtr Init;
        public IntPtr RunStarting;
        public IntPtr Cycle;
        public IntPtr RunEnded;
        public IntPtr Unload;
        public IntPtr PostUnloadCleanup;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Reserved0), nameof(User), nameof(UserFree), nameof(Preload), nameof(Load),
            nameof(Init), nameof(RunStarting), nameof(Cycle), nameof(RunEnded), nameof(Unload),
            nameof(PostUnloadCleanup)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct StoreView
    {
        public uint Size;
        public uint Reserved0;
        public ulong Generation;
        public ulong Cycle;
        public uint SetCount;
        public uint SetSize;
        public IntPtr Sets;
        public uint AddedCount;
        public uint RemovedCount;
        public uint SlotSize;
        public uint Reserved1;
        public IntPtr Added;
        public IntPtr Removed;
        public ulong MappedBytes;
        public uint ChangedCount;
        public uint ChangeSize;
        public IntPtr Changed;
        public IntPtr Masks;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Reserved0), nameof(Generation), nameof(Cycle), nameof(SetCount), nameof(SetSize),
            nameof(Sets), nameof(AddedCount), nameof(RemovedCount), nameof(SlotSize), nameof(Reserved1),
            nameof(Added), nameof(Removed), nameof(MappedBytes), nameof(ChangedCount), nameof(ChangeSize),
            nameof(Changed), nameof(Masks)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct StoreSet
    {
        public uint Size;
        public uint ClassId;
        public uint ColumnCount;
        public uint ColumnSize;
        public IntPtr Columns;
        public uint Count;
        public uint Capacity;
        public IntPtr Ids;
        public IntPtr CommitTimes;
        public IntPtr Indices;
        public IntPtr Positions;
        public IntPtr Generations;
        public IntPtr Area;
        public ulong AreaBytes;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(ClassId), nameof(ColumnCount), nameof(ColumnSize), nameof(Columns), nameof(Count),
            nameof(Capacity), nameof(Ids), nameof(CommitTimes), nameof(Indices), nameof(Positions),
            nameof(Generations), nameof(Area), nameof(AreaBytes)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct StoreColumn
    {
        public uint Size;
        public uint PropertyId;
        public uint Layout;
        public uint Stride;
        public IntPtr Cells;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(PropertyId), nameof(Layout), nameof(Stride), nameof(Cells)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct StoreSlot
    {
        public uint Size;
        public uint Set;
        public uint Index;
        public uint Generation;
        public uint Id;
        public uint Reserved0;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Set), nameof(Index), nameof(Generation), nameof(Id), nameof(Reserved0)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct StoreChange
    {
        public uint Size;
        public uint Set;
        public uint Position;
        public uint MasksAt;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Set), nameof(Position), nameof(MasksAt)
        };
    }

    // An owned object's hooks and bodies; the bodies are a pointer to an array of function pointers.
    [StructLayout(LayoutKind.Sequential)]
    internal struct ImplTable
    {
        public uint Size;
        public uint Reserved0;
        public IntPtr User;
        public IntPtr UserFree;
        public IntPtr Accepts;
        public IntPtr OnPublicationRefused;
        public IntPtr Registered;
        public IntPtr Update;
        public IntPtr Unregistered;
        public IntPtr PreDrain;
        public IntPtr PreCommit;
        public IntPtr Methods;
        public ulong MethodCount;
        public IntPtr Released;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Reserved0), nameof(User), nameof(UserFree), nameof(Accepts),
            nameof(OnPublicationRefused), nameof(Registered), nameof(Update), nameof(Unregistered), nameof(PreDrain),
            nameof(PreCommit), nameof(Methods), nameof(MethodCount), nameof(Released)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Deadline
    {
        public uint Size;
        public uint Reserved0;
        public long TimeoutNs;

        internal static readonly string[] Fields = { nameof(Size), nameof(Reserved0), nameof(TimeoutNs) };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Counts
    {
        public uint Size;
        public uint Reserved0;
        public ulong HeldUsers;
        public ulong OwnedObjects;
        public ulong Subscriptions;
        public ulong Registrations;
        public ulong PendingCalls;
        public ulong MappedBytes;
        public ulong DetachedHandles;
        public ulong HeldAnswers;
        public ulong ByNameUses;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Reserved0), nameof(HeldUsers), nameof(OwnedObjects), nameof(Subscriptions),
            nameof(Registrations), nameof(PendingCalls), nameof(MappedBytes), nameof(DetachedHandles),
            nameof(HeldAnswers), nameof(ByNameUses)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct DrThreshold
    {
        public uint Size;
        public uint Reserved0;
        public double DistanceM;
        public float OrientationRad;
        public int ReferenceSystem;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Reserved0), nameof(DistanceM), nameof(OrientationRad), nameof(ReferenceSystem)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct DrConfig
    {
        public uint Size;
        public uint Reserved0;
        public double MaxDistanceM;
        public long MaxDeltaNs;
        public long SmoothingIntervalNs;
        public long PositionConvergenceNs;
        public double PositionDamping;
        public long OrientationConvergenceNs;
        public double OrientationDamping;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Reserved0), nameof(MaxDistanceM), nameof(MaxDeltaNs), nameof(SmoothingIntervalNs),
            nameof(PositionConvergenceNs), nameof(PositionDamping), nameof(OrientationConvergenceNs),
            nameof(OrientationDamping)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct RecordingSummaryInfo
    {
        public uint Size;
        public uint Reserved0;
        public long FirstTimeNs;
        public long LastTimeNs;
        public uint KeyframeCount;
        public uint ObjectCount;
        public uint TypeCount;
        public uint AnnotationCount;
        public uint IndexedObjectCount;
        public uint Reserved1;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Reserved0), nameof(FirstTimeNs), nameof(LastTimeNs), nameof(KeyframeCount),
            nameof(ObjectCount), nameof(TypeCount), nameof(AnnotationCount), nameof(IndexedObjectCount), nameof(Reserved1)
        };
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct RecordingEntryInfo
    {
        public uint Size;
        public int Kind;
        public long TimeNs;
        public uint ObjectId;
        public uint MemberId;
        public ulong DetailSize;

        internal static readonly string[] Fields =
        {
            nameof(Size), nameof(Kind), nameof(TimeNs), nameof(ObjectId), nameof(MemberId), nameof(DetailSize)
        };
    }

    /// <summary>The mirrors by kind, and the comparison the declare runs over each.</summary>
    internal static class Layouts
    {
        internal readonly struct Mirror
        {
            internal Mirror(AbiStruct kind, Type type, string[] fields)
            {
                Kind = kind;
                Type = type;
                Fields = fields;
            }

            internal AbiStruct Kind { get; }

            internal Type Type { get; }

            internal string[] Fields { get; }
        }

        internal static readonly Mirror[] All =
        {
            new Mirror(AbiStruct.ComponentDesc, typeof(ComponentDesc), ComponentDesc.Fields),
            new Mirror(AbiStruct.ComponentHooks, typeof(ComponentHooks), ComponentHooks.Fields),
            new Mirror(AbiStruct.StoreView, typeof(StoreView), StoreView.Fields),
            new Mirror(AbiStruct.StoreSet, typeof(StoreSet), StoreSet.Fields),
            new Mirror(AbiStruct.StoreColumn, typeof(StoreColumn), StoreColumn.Fields),
            new Mirror(AbiStruct.StoreSlot, typeof(StoreSlot), StoreSlot.Fields),
            new Mirror(AbiStruct.Deadline, typeof(Deadline), Deadline.Fields),
            new Mirror(AbiStruct.Counts, typeof(Counts), Counts.Fields),
            new Mirror(AbiStruct.DrThreshold, typeof(DrThreshold), DrThreshold.Fields),
            new Mirror(AbiStruct.DrConfig, typeof(DrConfig), DrConfig.Fields),
            new Mirror(AbiStruct.StoreChange, typeof(StoreChange), StoreChange.Fields),
            new Mirror(AbiStruct.ImplTable, typeof(ImplTable), ImplTable.Fields),
            new Mirror(AbiStruct.RecordingSummary, typeof(RecordingSummaryInfo), RecordingSummaryInfo.Fields),
            new Mirror(AbiStruct.RecordingEntry, typeof(RecordingEntryInfo), RecordingEntryInfo.Fields)
        };

        /// <summary>
        /// The mirror's layout in the C library's form: the size, then every field's offset in order.
        /// </summary>
        internal static uint[] Describe(Mirror mirror)
        {
            uint[] values = new uint[mirror.Fields.Length + 1];
            values[0] = (uint)Marshal.SizeOf(mirror.Type);
            for (int i = 0; i < mirror.Fields.Length; i++)
            {
                values[i + 1] = (uint)(long)Marshal.OffsetOf(mirror.Type, mirror.Fields[i]);
            }
            return values;
        }

        /// <summary>
        /// Null when the mirror agrees with the C library's layout; otherwise what disagrees, by name.
        /// </summary>
        internal static string? Compare(Mirror mirror, uint[] theirs)
        {
            uint[] mine = Describe(mirror);
            if (theirs.Length != mine.Length)
            {
                return string.Format("{0}: the library lays out {1} fields and this runtime declares {2}",
                                     mirror.Kind, theirs.Length - 1, mine.Length - 1);
            }
            if (theirs[0] != mine[0])
            {
                return string.Format("{0}: size {1} in the library, {2} in this runtime", mirror.Kind, theirs[0], mine[0]);
            }
            for (int i = 1; i < mine.Length; i++)
            {
                if (theirs[i] != mine[i])
                {
                    return string.Format("{0}.{1}: offset {2} in the library, {3} in this runtime",
                                         mirror.Kind, mirror.Fields[i - 1], theirs[i], mine[i]);
                }
            }
            return null;
        }
    }
}
