// === RecordedTypes.cs ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;

namespace Sen
{
    /// <summary>
    /// The types a recording holds, by qualified name, and their descriptions, as <see cref="Recording.Types"/> lists
    /// them.
    /// </summary>
    public sealed class RecordedTypes
    {
        private readonly Recording owner_;
        private readonly HashSet<string> known_;

        internal RecordedTypes(Recording owner, List<string> names)
        {
            owner_ = owner;
            Names = new ReadOnlyCollection<string>(names);
            known_ = new HashSet<string>(names, StringComparer.Ordinal);
        }

        /// <summary>How many types the recording holds.</summary>
        public int Count
        {
            get { return Names.Count; }
        }

        /// <summary>Every qualified name, in the order of their bytes.</summary>
        public IReadOnlyList<string> Names { get; }

        /// <summary>Whether the recording holds a type of that qualified name.</summary>
        /// <param name="qualifiedName">The type's qualified name; null gives false.</param>
        /// <returns>True when the recording holds the type.</returns>
        public bool Contains(string? qualifiedName)
        {
            return qualifiedName != null && known_.Contains(qualifiedName);
        }

        /// <summary>
        /// A type's description, Sen's CustomTypeSpec read by name: "data" holds its kind's "type", such as
        /// sen.kernel.ClassTypeSpec, and its "value".
        /// </summary>
        /// <param name="qualifiedName">The type's qualified name; not null.</param>
        /// <returns>The description, or null for a name the recording does not hold.</returns>
        /// <exception cref="ArgumentNullException"><paramref name="qualifiedName"/> is null.</exception>
        /// <exception cref="ObjectDisposedException">The recording is disposed.</exception>
        public IReadOnlyDictionary<string, object?>? Describe(string qualifiedName)
        {
            if (qualifiedName == null)
            {
                throw new ArgumentNullException(nameof(qualifiedName));
            }
            lock (owner_.Lock)
            {
                return (IReadOnlyDictionary<string, object?>?)owner_.DescribeLocked(qualifiedName);
            }
        }

        /// <summary>Every type's description, keyed by qualified name, as <see cref="Describe"/> gives it.</summary>
        /// <returns>A read-only map from each of <see cref="Names"/> to its description.</returns>
        /// <exception cref="ObjectDisposedException">The recording is disposed.</exception>
        public IReadOnlyDictionary<string, IReadOnlyDictionary<string, object?>> DescribeAll()
        {
            Dictionary<string, IReadOnlyDictionary<string, object?>> all =
                new Dictionary<string, IReadOnlyDictionary<string, object?>>(StringComparer.Ordinal);
            foreach (string name in Names)
            {
                all[name] = Describe(name)!;  // every one of Names is a type the recording holds
            }
            return new ReadOnlyDictionary<string, IReadOnlyDictionary<string, object?>>(all);
        }
    }

    /// <summary>A numbered type's name and, for a class, its properties' names and types, parents' first.</summary>
    internal sealed class RecordedTypeInfo
    {
        private readonly Dictionary<string, int> indexes_;

        internal RecordedTypeInfo(string name, string[] names, uint[] types)
        {
            Name = name;
            Names = new ReadOnlyCollection<string>(names);
            Types = types;
            indexes_ = new Dictionary<string, int>(names.Length, StringComparer.Ordinal);
            for (int i = 0; i < names.Length; i++)
            {
                // A name listed twice, through two parents, reads as its first.
                if (!indexes_.ContainsKey(names[i]))
                {
                    indexes_.Add(names[i], i);
                }
            }
        }

        internal string Name { get; }

        internal IReadOnlyList<string> Names { get; }

        internal uint[] Types { get; }

        internal int IndexOf(string propertyName)
        {
            int index;
            return indexes_.TryGetValue(propertyName, out index) ? index : -1;
        }
    }
}
