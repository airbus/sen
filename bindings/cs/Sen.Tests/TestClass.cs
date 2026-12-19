// === TestClass.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading.Tasks;
using Sen;
using Sen.Impl;
using Sen.Interop;

namespace Sen.Tests
{
    // A stand-in for one generated class, hand-written for these tests alone and never shipped: the generator
    // emits this shape from its templates, and a subscription supplies ReadCell, SetCommitTime and MakeObject.
    internal static class TestClass
    {
        internal const uint AltitudeId = 101U;
        internal const uint SpeedId = 102U;
        internal const uint CodeId = 103U;
        internal const uint FlagId = 104U;
        internal const uint NameId = 105U;
        internal const uint MarksId = 106U;

        internal static ColumnSpec[] Columns()
        {
            return new[]
            {
                new ColumnSpec(AltitudeId, CellLayout.Inline, 8U),
                new ColumnSpec(SpeedId, CellLayout.Inline, 4U),
                new ColumnSpec(CodeId, CellLayout.Inline, 4U),
                new ColumnSpec(FlagId, CellLayout.Inline, 1U),
                new ColumnSpec(NameId, CellLayout.Offset, 8U),
                new ColumnSpec(MarksId, CellLayout.Offset, 8U)
            };
        }
    }

    // A row as the generator emits one: properties its reader cannot set, blittable values inline, a string and a
    // sequence pointing into the runtime's byte store.
    internal struct TestRow
    {
        public TimeStamp CommitTime { get; internal set; }

        public double Altitude { get; internal set; }

        public float Speed { get; internal set; }

        public int Code { get; internal set; }

        // A bool lives in a byte, as the store holds it.
        internal byte Flag_;

        public readonly bool Flag
        {
            get { return Flag_ != 0; }
        }

        public Utf8Ref Name { get; internal set; }

        public Slice<int> Marks { get; internal set; }
    }

    // An object of a class whose tests read only its rows: IObject's members and nothing of its own.
    internal readonly struct PlainObject : IObject
    {
        private readonly ObjectCore core_;

        internal PlainObject(in ObjectCore core)
        {
            core_ = core;
        }

        public ObjectId Id
        {
            get { return core_.Id; }
        }

        public string Name
        {
            get { return core_.Name; }
        }

        public bool IsAlive
        {
            get { return core_.IsAlive; }
        }
    }

    internal readonly struct TestObject : IObject
    {
        private readonly ObjectCore core_;

        internal TestObject(in ObjectCore core)
        {
            core_ = core;
        }

        public ObjectId Id
        {
            get { return core_.Id; }
        }

        public string Name
        {
            get { return core_.Name; }
        }

        public bool IsAlive
        {
            get { return core_.IsAlive; }
        }

        internal uint Index
        {
            get { return core_.Index; }
        }

        internal uint Generation
        {
            get { return core_.Generation; }
        }

        // A property as the generator emits one on the class's own type: read from the object's row.
        internal double Altitude
        {
            get { return Subscription<TestRow, TestObject>.RowOf(in core_).Altitude; }
        }

        internal bool Flag
        {
            get { return Subscription<TestRow, TestObject>.RowOf(in core_).Flag; }
        }

        internal TimeStamp LastCommitTime
        {
            get { return Subscription<TestRow, TestObject>.RowOf(in core_).CommitTime; }
        }

        internal bool SameAs(TestObject other)
        {
            return core_.Equals(other.core_);
        }

        internal int Hash
        {
            get { return core_.GetHashCode(); }
        }

        internal Task<RequestOutcome> Request(uint propertyId, byte[] value)
        {
            return core_.Request(propertyId, value, Sen.Deadline.Default);
        }

        internal Task<int> Call(uint methodId, byte[] args)
        {
            return core_.Call(methodId, args, Sen.Deadline.Default, answer => answer.Length);
        }
    }

    // What every subscription over the test class supplies alike: the commit time and the object.
    internal abstract class TestRowSubscription : Subscription<TestRow, TestObject>
    {
        protected TestRowSubscription(SubscriptionHandle handle)
            : base(handle)
        {
        }

        protected override void SetCommitTime(ref TestRow row, TimeStamp at)
        {
            row.CommitTime = at;
        }

        protected override TestObject MakeObject(in ObjectCore core)
        {
            return new TestObject(in core);
        }
    }

    internal sealed class TestSubscription : TestRowSubscription
    {
        internal TestSubscription(SubscriptionHandle handle)
            : base(handle)
        {
        }

        protected override void ReadCell(ref TestRow row, uint propertyId, in Cell cell)
        {
            switch (propertyId)
            {
                case TestClass.AltitudeId:
                    row.Altitude = cell.Read<double>();
                    break;
                case TestClass.SpeedId:
                    row.Speed = cell.Read<float>();
                    break;
                case TestClass.CodeId:
                    row.Code = cell.Read<int>();
                    break;
                case TestClass.FlagId:
                    row.Flag_ = cell.Read<byte>();
                    break;
                case TestClass.NameId:
                    row.Name = cell.AsUtf8();
                    break;
                case TestClass.MarksId:
                    row.Marks = cell.AsSlice<int>();
                    break;
                default:
                    throw new InvalidOperationException("no field for property " + propertyId);
            }
        }
    }

    // The same class read the way generated code reads a value holding a string: the cell kept whole, the string
    // pointing into the copy.
    internal sealed class KeepingSubscription : TestRowSubscription
    {
        internal KeepingSubscription(SubscriptionHandle handle)
            : base(handle)
        {
        }

        protected override void ReadCell(ref TestRow row, uint propertyId, in Cell cell)
        {
            if (propertyId == TestClass.NameId)
            {
                WireCursor wire = cell.Keep();
                row.Name = wire.ReadUtf8();
            }
        }
    }
}
