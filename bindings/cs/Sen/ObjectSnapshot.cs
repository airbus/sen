// === ObjectSnapshot.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using Sen.Impl;

namespace Sen
{
    /// <summary>
    /// A recorded object's identity and the values of its properties at one time, its parents' included, as a
    /// <see cref="KeyframeEntry"/> or a <see cref="CreationEntry"/> holds it. A value is read by name the first time it
    /// is asked for.
    /// </summary>
    public sealed class ObjectSnapshot
    {
        private readonly Recording owner_;
        private readonly uint class_;
        private readonly LazyRecordedValue[] values_;

        private ObjectSnapshot(Recording owner, ObjectId objectId, string name, string session, string bus,
                               uint classType, LazyRecordedValue[] values)
        {
            owner_ = owner;
            ObjectId = objectId;
            Name = name;
            Session = session;
            Bus = bus;
            class_ = classType;
            values_ = values;
        }

        /// <summary>The object's id.</summary>
        public ObjectId ObjectId { get; }

        /// <summary>The object's name.</summary>
        public string Name { get; }

        /// <summary>The name of the session the object was on.</summary>
        public string Session { get; }

        /// <summary>The name of the bus the object was on.</summary>
        public string Bus { get; }

        /// <summary>The qualified name of the object's class.</summary>
        public string ClassName
        {
            get { return Info.Name; }
        }

        /// <summary>Every property of the object's class, its parents' first.</summary>
        public IReadOnlyList<string> PropertyNames
        {
            get { return Info.Names; }
        }

        /// <summary>
        /// A property's value, read by name; see <see cref="Recording"/> for what each type reads as.
        /// </summary>
        /// <param name="propertyName">The property's name; not null.</param>
        /// <exception cref="ArgumentNullException"><paramref name="propertyName"/> is null.</exception>
        /// <exception cref="KeyNotFoundException">
        /// The class has no property of that name, or the snapshot did not record it.
        /// </exception>
        /// <exception cref="ObjectDisposedException">
        /// The recording was disposed before the value was first read.
        /// </exception>
        /// <exception cref="SenException">Internal when the bytes do not read as the property's type.</exception>
        public object? this[string propertyName]
        {
            get
            {
                int index = IndexOf(propertyName);
                if (index < 0)
                {
                    throw new KeyNotFoundException("invalid member '" + propertyName + "' for object " + Name + " of class "
                                                   + ClassName);
                }
                if (!values_[index].Present)
                {
                    throw new KeyNotFoundException("property '" + propertyName + "' was not recorded for object " + Name);
                }
                return values_[index].Get();
            }
        }

        /// <summary>A property's value, read by name, as the indexer reads it.</summary>
        /// <param name="propertyName">The property's name; not null.</param>
        /// <param name="value">The value, or null when this returns false.</param>
        /// <returns>False when the class has no such property or the snapshot did not record it.</returns>
        /// <exception cref="ArgumentNullException"><paramref name="propertyName"/> is null.</exception>
        /// <exception cref="ObjectDisposedException">
        /// The recording was disposed before the value was first read.
        /// </exception>
        /// <exception cref="SenException">Internal when the bytes do not read as the property's type.</exception>
        public bool TryGetValue(string propertyName, out object? value)
        {
            int index = IndexOf(propertyName);
            if (index < 0 || !values_[index].Present)
            {
                value = null;
                return false;
            }
            value = values_[index].Get();
            return true;
        }

        private RecordedTypeInfo Info
        {
            get
            {
                lock (owner_.Lock)
                {
                    return owner_.TypeInfoLocked(class_);
                }
            }
        }

        private int IndexOf(string propertyName)
        {
            if (propertyName == null)
            {
                throw new ArgumentNullException(nameof(propertyName));
            }
            return Info.IndexOf(propertyName);
        }

        /// <summary>A snapshot from its encoding in an entry's detail, whose bytes its values keep.</summary>
        internal static ObjectSnapshot From(Recording owner, ref WireCursor wire, byte[] detail)
        {
            ObjectId objectId = new ObjectId(wire.ReadUInt32());
            string name = wire.ReadUtf8().ToString();
            string session = wire.ReadUtf8().ToString();
            string bus = wire.ReadUtf8().ToString();
            uint classType = wire.ReadUInt32();
            int count = wire.ReadCount(4);

            RecordedTypeInfo info;
            lock (owner.Lock)
            {
                info = owner.TypeInfoLocked(classType);
            }
            if (info.Types.Length != count)
            {
                throw new SenException(SenErrorKind.Internal,
                                       "a snapshot of " + name + " holds " + count + " properties and its class lists "
                                       + info.Types.Length);
            }

            LazyRecordedValue[] values = new LazyRecordedValue[count];
            for (int i = 0; i < count; i++)
            {
                int length = wire.ReadCount(1);
                int at = wire.Take(length);
                values[i] = new LazyRecordedValue(owner, LazyRecordedValue.Kind.PropertyValue, info.Names[i],
                                                  info.Types[i], detail, at, length);
            }
            return new ObjectSnapshot(owner, objectId, name, session, bus, classType, values);
        }
    }
}
