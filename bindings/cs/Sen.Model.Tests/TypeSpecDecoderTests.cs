// === TypeSpecDecoderTests.cs =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Threading;
using NUnit.Framework;
using Sen.Impl;
using Sen.Interop;
using Spec = Sen.KernelTypes;

namespace Sen.Model.Tests
{
    // The decoder of Sen's type descriptions is generated from type_specs.stl. Sen describes the types a by-name reader
    // meets, from the drone and the NETN aircraft down every type they reference; each description must decode to its
    // last byte and agree with the C# types the generator wrote from the same meta types.
    [TestFixture]
    public sealed class TypeSpecDecoderTests
    {
        // Every type the fleet's classes reach decodes to its last byte, and its data agrees with the generated C#: a
        // struct's fields, an enum's enumerators and storage, a variant's alternatives, a sequence's element and bound,
        // an optional's value, a quantity's unit and bounds, and a class's properties against its row. A class's
        // methods and events are walked for the types they name, but not compared with the generated calls.
        [Test]
        [Timeout(120000)]
        public void EveryTypeTheFleetsClassesReachDecodesAndItsDataMatchesTheGeneratedTypes()
        {
            Describer describer = new Describer("describer", new[] { "airfield.Drone", "netn.NETNAircraft" });
            CppFleet.RunBeside(false, describer, describer.WaitUntilDone, describer.Describe);

            Assert.That(describer.Problems, Is.Empty, string.Join("\n", describer.Problems));
            foreach (Spec.CustomTypeData.Kinds kind in new[] {
                         Spec.CustomTypeData.Kinds.ClassTypeSpec, Spec.CustomTypeData.Kinds.StructTypeSpec,
                         Spec.CustomTypeData.Kinds.VariantTypeSpec, Spec.CustomTypeData.Kinds.SequenceTypeSpec,
                         Spec.CustomTypeData.Kinds.OptionalTypeSpec, Spec.CustomTypeData.Kinds.EnumTypeSpec,
                         Spec.CustomTypeData.Kinds.QuantityTypeSpec })
            {
                Assert.That(describer.CountOf(kind), Is.GreaterThan(0),
                            "no " + kind + " was reached: " + describer.Describe());
            }
        }
    }

    // Asks the C library to describe each root type and every custom type a description names, decodes each, and
    // compares it with the generated C# type; what disagrees is kept as a problem.
    internal sealed class Describer : TestComponent
    {
        private readonly string[] roots_;
        private readonly Dictionary<string, Spec.CustomTypeSpec> decoded_ =
            new Dictionary<string, Spec.CustomTypeSpec>();
        private readonly List<string> problems_ = new List<string>();
        private readonly Assembly[] generated_ =
        {
            typeof(Rpr.MeterFloat64).Assembly, typeof(Airfield.Speed).Assembly, typeof(Sen.Hla.MaybeString).Assembly
        };

        internal Describer(string name, string[] roots)
            : base(name, 4U)
        {
            roots_ = roots;
        }

        internal List<string> Problems { get { lock (problems_) { return new List<string>(problems_); } } }

        internal int CountOf(Spec.CustomTypeData.Kinds kind)
        {
            lock (problems_)
            {
                return decoded_.Values.Count(spec => spec.Data.Kind == kind);
            }
        }

        internal override string Describe()
        {
            lock (problems_)
            {
                return decoded_.Count + " types decoded: "
                       + string.Join(", ", decoded_.Values.GroupBy(spec => spec.Data.Kind)
                                                .Select(group => group.Count() + " " + group.Key));
            }
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (IsDone)
            {
                return;
            }
            lock (problems_)
            {
                Queue<string> pending = new Queue<string>(roots_);
                while (pending.Count > 0)
                {
                    string name = pending.Dequeue();
                    if (decoded_.ContainsKey(name))
                    {
                        continue;
                    }
                    try
                    {
                        Spec.CustomTypeSpec spec = DescribeAndDecode(name);
                        decoded_[name] = spec;
                        foreach (string referenced in References(spec))
                        {
                            if (IsCustom(referenced) && !decoded_.ContainsKey(referenced))
                            {
                                pending.Enqueue(referenced);
                            }
                        }
                    }
                    catch (Exception e)
                    {
                        problems_.Add(name + ": threw " + e.GetType().Name + ": " + e.Message);
                    }
                }
                foreach (KeyValuePair<string, Spec.CustomTypeSpec> each in decoded_)
                {
                    try
                    {
                        Compare(each.Key, each.Value);
                    }
                    catch (Exception e)
                    {
                        problems_.Add(each.Key + ": the comparison threw " + e.GetType().Name + ": " + e.Message);
                    }
                }
            }
            Done();
        }

        private Spec.CustomTypeSpec DescribeAndDecode(string qualified)
        {
            byte[] bytes = DescribeType(qualified);
            WireCursor wire = new WireCursor(bytes, 0, bytes.Length);
            Spec.CustomTypeSpec spec = Spec.CustomTypeSpec.ReadFrom(ref wire);
            if (wire.Remaining != 0)
            {
                problems_.Add(qualified + ": " + wire.Remaining + " of " + bytes.Length + " bytes left undecoded");
            }
            if (spec.QualifiedName != qualified || spec.Name != qualified.Substring(qualified.LastIndexOf('.') + 1))
            {
                problems_.Add(qualified + ": decoded as " + spec.QualifiedName + " named " + spec.Name);
            }
            return spec;
        }

        // Every type name a description refers to, each of which a by-name reader would describe in turn.
        private static IEnumerable<string> References(Spec.CustomTypeSpec spec)
        {
            Spec.CustomTypeData data = spec.Data;
            switch (data.Kind)
            {
                case Spec.CustomTypeData.Kinds.StructTypeSpec:
                    foreach (Spec.StructTypeFieldSpec field in data.StructTypeSpec.Fields)
                    {
                        yield return field.Type.ToString();
                    }
                    yield return data.StructTypeSpec.Parent.ToString();
                    break;
                case Spec.CustomTypeData.Kinds.VariantTypeSpec:
                    foreach (Spec.VariantTypeFieldSpec field in data.VariantTypeSpec.Fields)
                    {
                        yield return field.Type.ToString();
                    }
                    break;
                case Spec.CustomTypeData.Kinds.SequenceTypeSpec:
                    yield return data.SequenceTypeSpec.ElementType.ToString();
                    break;
                case Spec.CustomTypeData.Kinds.OptionalTypeSpec:
                    yield return data.OptionalTypeSpec.Type.ToString();
                    break;
                case Spec.CustomTypeData.Kinds.AliasTypeSpec:
                    yield return data.AliasTypeSpec.AliasedType.ToString();
                    break;
                case Spec.CustomTypeData.Kinds.ClassTypeSpec:
                    Spec.ClassTypeSpec klass = data.ClassTypeSpec;
                    foreach (Utf8Ref parent in klass.Parents)
                    {
                        yield return parent.ToString();
                    }
                    foreach (Spec.PropertySpec property in klass.Properties)
                    {
                        yield return property.Type.ToString();
                    }
                    foreach (Spec.MethodSpec method in klass.Methods)
                    {
                        yield return method.ReturnType.ToString();
                        foreach (Spec.ArgSpec arg in method.Args)
                        {
                            yield return arg.Type.ToString();
                        }
                    }
                    foreach (Spec.EventSpec ev in klass.Events)
                    {
                        foreach (Spec.ArgSpec arg in ev.Args)
                        {
                            yield return arg.Type.ToString();
                        }
                    }
                    break;
            }
        }

        // A native is spelled bare and the time types under sen.; neither is a custom type Sen describes.
        private static bool IsCustom(string name)
        {
            return name.Length > 0 && name.IndexOf('.') > 0 && !name.StartsWith("sen.", StringComparison.Ordinal);
        }

        // What decides a decode is compared, not only the names: each member's type, an enum's storage width, a
        // sequence's bound and a variant's alternative at each key.
        private void Compare(string qualified, Spec.CustomTypeSpec spec)
        {
            Spec.CustomTypeData data = spec.Data;
            Type generated = data.Kind == Spec.CustomTypeData.Kinds.AliasTypeSpec ? null : Generated(qualified);
            switch (data.Kind)
            {
                case Spec.CustomTypeData.Kinds.StructTypeSpec:
                {
                    List<KeyValuePair<string, string>> fields = new List<KeyValuePair<string, string>>();
                    AppendStructFields(qualified, fields);
                    List<KeyValuePair<string, Type>> cs = Members(generated);
                    CompareNames(qualified, fields.Select(field => field.Key).ToList(),
                                 cs.Select(member => member.Key));
                    for (int i = 0; i < Math.Min(fields.Count, cs.Count); i++)
                    {
                        CompareType(qualified + "." + fields[i].Key, fields[i].Value, cs[i].Value);
                    }
                    break;
                }
                case Spec.CustomTypeData.Kinds.EnumTypeSpec:
                {
                    List<string> names = new List<string>();
                    List<uint> keys = new List<uint>();
                    foreach (Spec.EnumeratorSpec enumerator in data.EnumTypeSpec.Enums)
                    {
                        names.Add(enumerator.Name.ToString());
                        keys.Add(enumerator.Key);
                    }
                    FieldInfo[] members = generated.GetFields(BindingFlags.Public | BindingFlags.Static)
                                                   .OrderBy(field => field.MetadataToken).ToArray();
                    CompareNames(qualified, names, members.Select(field => field.Name));
                    uint[] generatedKeys =
                        members.Select(field => unchecked((uint)Convert.ToInt64(field.GetRawConstantValue())))
                               .ToArray();
                    if (!keys.SequenceEqual(generatedKeys))
                    {
                        problems_.Add(qualified + ": keys [" + string.Join(",", keys) + "] where C# has ["
                                      + string.Join(",", generatedKeys) + "]");
                    }
                    Type storage = StorageOf(data.EnumTypeSpec.StorageType);
                    if (Enum.GetUnderlyingType(generated) != storage)
                    {
                        problems_.Add(qualified + ": stored as " + storage.Name + " where C# has "
                                      + Enum.GetUnderlyingType(generated).Name);
                    }
                    break;
                }
                case Spec.CustomTypeData.Kinds.VariantTypeSpec:
                {
                    Type kinds = generated.GetNestedType("Kinds");
                    FieldInfo[] kindMembers = kinds.GetFields(BindingFlags.Public | BindingFlags.Static);
                    Dictionary<string, Type> alternatives = Members(generated).ToDictionary(member => member.Key,
                                                                                             member => member.Value);
                    List<uint> keys = new List<uint>();
                    foreach (Spec.VariantTypeFieldSpec field in data.VariantTypeSpec.Fields)
                    {
                        keys.Add(field.Key);
                        FieldInfo kind = kindMembers.FirstOrDefault(
                            member => (uint)member.GetRawConstantValue() == field.Key);
                        Type alternative;
                        if (kind == null || !alternatives.TryGetValue(kind.Name, out alternative))
                        {
                            problems_.Add(qualified + ": no C# alternative for key " + field.Key);
                            continue;
                        }
                        CompareType(qualified + "[" + field.Key + "]", field.Type.ToString(), alternative);
                    }
                    uint[] generatedKeys = kindMembers.OrderBy(member => member.MetadataToken)
                                                      .Select(member => (uint)member.GetRawConstantValue()).ToArray();
                    if (!keys.SequenceEqual(generatedKeys))
                    {
                        problems_.Add(qualified + ": keys [" + string.Join(",", keys) + "] where C# has ["
                                      + string.Join(",", generatedKeys) + "]");
                    }
                    break;
                }
                case Spec.CustomTypeData.Kinds.SequenceTypeSpec:
                {
                    Spec.SequenceTypeSpec sequence = data.SequenceTypeSpec;
                    CompareType(qualified + "[]", sequence.ElementType.ToString(),
                                generated.GetProperty("Item").PropertyType);
                    FieldInfo maxCount = generated.GetField("MaxCount");
                    bool bounded = sequence.MaxSize.HasValue && sequence.MaxSize.Value != 0UL;
                    if (bounded != (maxCount != null)
                        || (bounded && sequence.MaxSize.Value != (ulong)(int)maxCount.GetRawConstantValue()))
                    {
                        problems_.Add(qualified + ": bound " + (bounded ? sequence.MaxSize.Value.ToString() : "none")
                                      + " where C# has "
                                      + (maxCount == null ? "none" : maxCount.GetRawConstantValue()));
                    }
                    break;
                }
                case Spec.CustomTypeData.Kinds.OptionalTypeSpec:
                    CompareType(qualified + ".Value", data.OptionalTypeSpec.Type.ToString(),
                                generated.GetProperty("Value").PropertyType);
                    break;
                case Spec.CustomTypeData.Kinds.QuantityTypeSpec:
                {
                    Spec.QuantityTypeSpec quantity = data.QuantityTypeSpec;
                    string unit = (string)generated.GetField("Unit").GetRawConstantValue();
                    if (quantity.Unit.Abbreviation != unit)
                    {
                        problems_.Add(qualified + ": unit " + quantity.Unit.Abbreviation + " where C# has " + unit);
                    }
                    // A quantity the model leaves unbounded gets its element type's full range in Sen's compiled
                    // meta type, and the description carries that range.
                    Type element = generated.GetField("Value").FieldType;
                    double min = Bound(generated, "Min", element, "MinValue");
                    double max = Bound(generated, "Max", element, "MaxValue");
                    if (!quantity.MinValue.HasValue || quantity.MinValue.Value != min || !quantity.MaxValue.HasValue
                        || quantity.MaxValue.Value != max)
                    {
                        problems_.Add(qualified + ": bounds " + Text(quantity.MinValue.HasValue, quantity.MinValue)
                                      + " to " + Text(quantity.MaxValue.HasValue, quantity.MaxValue)
                                      + " where C# has " + min + " to " + max);
                    }
                    break;
                }
                case Spec.CustomTypeData.Kinds.ClassTypeSpec:
                {
                    // Sen describes a class's own members and names its parents; the row carries every ancestor's.
                    // Compared as sets, because the row's order is Sen's parents-first walk, which the spec lacks.
                    List<KeyValuePair<string, string>> properties = new List<KeyValuePair<string, string>>();
                    AppendClassProperties(qualified, properties, new HashSet<string>());
                    Dictionary<string, Type> row = RowMembers(generated.GetNestedType("Row"))
                                                       .Where(member => member.Key != "CommitTime")
                                                       .ToDictionary(member => member.Key, member => member.Value);
                    if (properties.Count != row.Count)
                    {
                        problems_.Add(qualified + ": " + properties.Count + " properties where the row has "
                                      + row.Count);
                    }
                    foreach (KeyValuePair<string, string> property in properties)
                    {
                        string upper = Upper(property.Key);
                        Type field;
                        if (!row.TryGetValue(upper, out field) && !row.TryGetValue(upper + "Member", out field)
                            && !row.TryGetValue(upper + "Field", out field))
                        {
                            problems_.Add(qualified + ": no row field for " + property.Key);
                            continue;
                        }
                        CompareType(qualified + "." + property.Key, property.Value, field);
                    }
                    break;
                }
            }
        }

        private void CompareType(string where, string sen, Type cs)
        {
            Type expected = CsTypeOf(sen);
            if (expected != cs)
            {
                problems_.Add(where + ": " + sen + " is " + expected + " where C# has " + cs);
            }
        }

        // The C# type a row holds for a Sen type name: a native by its spelling, an alias as what it aliases.
        private Type CsTypeOf(string sen)
        {
            switch (sen)
            {
                case "u8": return typeof(byte);
                case "i16": return typeof(short);
                case "u16": return typeof(ushort);
                case "i32": return typeof(int);
                case "u32": return typeof(uint);
                case "i64": return typeof(long);
                case "u64": return typeof(ulong);
                case "f32": return typeof(float);
                case "f64": return typeof(double);
                case "bool": return typeof(bool);
                case "string": return typeof(Utf8Ref);
                case "sen.Duration": return typeof(Duration);
                case "sen.TimeStamp": return typeof(TimeStamp);
            }
            Spec.CustomTypeSpec spec;
            if (decoded_.TryGetValue(sen, out spec) && spec.Data.Kind == Spec.CustomTypeData.Kinds.AliasTypeSpec)
            {
                return CsTypeOf(spec.Data.AliasTypeSpec.AliasedType.ToString());
            }
            return Generated(sen);
        }

        // A storage this does not know throws, which the caller records as a problem, so a new one cannot compare as
        // another.
        private static Type StorageOf(Spec.IntegralType storage)
        {
            switch (storage)
            {
                case Spec.IntegralType.Uint8Type: return typeof(byte);
                case Spec.IntegralType.Int16Type: return typeof(short);
                case Spec.IntegralType.Uint16Type: return typeof(ushort);
                case Spec.IntegralType.Int32Type: return typeof(int);
                case Spec.IntegralType.Uint32Type: return typeof(uint);
                case Spec.IntegralType.Int64Type: return typeof(long);
                case Spec.IntegralType.Uint64Type: return typeof(ulong);
                default: throw new InvalidOperationException("no C# storage for " + storage);
            }
        }

        private void AppendStructFields(string qualified, List<KeyValuePair<string, string>> fields)
        {
            Spec.StructTypeSpec spec = decoded_[qualified].Data.StructTypeSpec;
            string parent = spec.Parent.ToString();
            if (parent.Length > 0)
            {
                AppendStructFields(parent, fields);
            }
            foreach (Spec.StructTypeFieldSpec field in spec.Fields)
            {
                fields.Add(new KeyValuePair<string, string>(field.Name.ToString(), field.Type.ToString()));
            }
        }

        private void AppendClassProperties(string qualified, List<KeyValuePair<string, string>> properties,
                                           HashSet<string> visited)
        {
            Spec.CustomTypeSpec spec;
            if (!visited.Add(qualified) || !decoded_.TryGetValue(qualified, out spec))
            {
                return;
            }
            foreach (Utf8Ref parent in spec.Data.ClassTypeSpec.Parents)
            {
                AppendClassProperties(parent.ToString(), properties, visited);
            }
            foreach (Spec.PropertySpec property in spec.Data.ClassTypeSpec.Properties)
            {
                properties.Add(new KeyValuePair<string, string>(property.Name.ToString(), property.Type.ToString()));
            }
        }

        // A generated member is Sen's name with the first letter upper, suffixed where C# or the generated type
        // reserves the name.
        private void CompareNames(string qualified, List<string> sen, IEnumerable<string> generated)
        {
            string[] cs = generated.ToArray();
            bool same = sen.Count == cs.Length;
            for (int i = 0; same && i < cs.Length; i++)
            {
                string upper = Upper(sen[i]);
                same = cs[i] == upper || cs[i] == upper + "Field" || cs[i] == upper + "Member";
            }
            if (!same)
            {
                problems_.Add(qualified + ": members [" + string.Join(",", sen) + "] where C# has ["
                              + string.Join(",", cs) + "]");
            }
        }

        private static double Bound(Type quantity, string declared, Type element, string limit)
        {
            FieldInfo field = quantity.GetField(declared) ?? element.GetField(limit);
            return Convert.ToDouble(field.GetRawConstantValue());
        }

        private static string Text(bool hasValue, Spec.MaybeF64 value)
        {
            return hasValue ? value.Value.ToString("R") : "none";
        }

        private static string Upper(string name)
        {
            return name.Length == 0 ? name : char.ToUpperInvariant(name[0]) + name.Substring(1);
        }

        private Type Generated(string qualified)
        {
            int dot = qualified.LastIndexOf('.');
            string package = qualified.Substring(0, dot);
            // The HLA set is Sen.Hla's, as sen_generate_cs places it for every FOM model.
            string ns = package == "hla" ? "Sen.Hla" : string.Join(".", package.Split('.').Select(Segment));
            string name = ns + "." + qualified.Substring(dot + 1);
            foreach (Assembly assembly in generated_)
            {
                Type found = assembly.GetType(name);
                if (found != null)
                {
                    return found;
                }
            }
            throw new InvalidOperationException("no generated C# type " + name);
        }

        private static string Segment(string segment)
        {
            return string.Concat(segment.Split('_').Select(part => part.Length == 0
                                                                        ? part
                                                                        : char.ToUpperInvariant(part[0])
                                                                              + part.Substring(1)));
        }

        // A generated row's members: its public properties, a bool among them as a bool.
        private static List<KeyValuePair<string, Type>> RowMembers(Type row)
        {
            return row.GetProperties(BindingFlags.Public | BindingFlags.Instance)
                      .Select(property => new KeyValuePair<string, Type>(property.Name, property.PropertyType))
                      .ToList();
        }

        // A generated struct's or variant's members in declaration order: its public fields, and each bool, which is a
        // byte field named with a trailing underscore behind a bool property.
        private static List<KeyValuePair<string, Type>> Members(Type type)
        {
            List<KeyValuePair<string, Type>> members = new List<KeyValuePair<string, Type>>();
            FieldInfo[] fields = type.GetFields(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance);
            foreach (FieldInfo field in fields.OrderBy(field => field.MetadataToken))
            {
                string name = field.Name.EndsWith("_", StringComparison.Ordinal)
                                  ? field.Name.Substring(0, field.Name.Length - 1)
                                  : null;
                PropertyInfo property = name == null ? null : type.GetProperty(name);
                if (field.IsPublic)
                {
                    members.Add(new KeyValuePair<string, Type>(field.Name, field.FieldType));
                }
                else if (field.FieldType == typeof(byte) && property != null && property.PropertyType == typeof(bool))
                {
                    members.Add(new KeyValuePair<string, Type>(name, typeof(bool)));
                }
            }
            return members;
        }

        private byte[] DescribeType(string qualified)
        {
            NativeApi api = NativeApi;
            byte[] name = Memory.NulTerminatedUtf8(qualified);
            byte[] buffer = new byte[4096];
            UIntPtr needed;
            Status status = HostTypeDescribe(api, NativeHost, name, buffer, (UIntPtr)(ulong)buffer.Length,
                                                       out needed);
            if (status == Status.BufferTooSmall)
            {
                buffer = new byte[(int)(ulong)needed];
                status = HostTypeDescribe(api, NativeHost, name, buffer, (UIntPtr)(ulong)buffer.Length,
                                                    out needed);
            }
            if (status != Status.Ok)
            {
                throw new InvalidOperationException("describe answered " + status + ": " + api.LastError());
            }
            byte[] bytes = new byte[(int)(ulong)needed];
            Array.Copy(buffer, bytes, bytes.Length);
            return bytes;
        }

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate Status HostTypeDescribeFn(IntPtr host, byte[] qualifiedName, byte[] buffer, UIntPtr cap,
                                                   out UIntPtr needed);

        // The C library's entry only this test calls, which the runtime does not bind.
        private static Status HostTypeDescribe(NativeApi api, IntPtr host, byte[] qualifiedName, byte[] buffer,
                                               UIntPtr cap, out UIntPtr needed)
        {
            IntPtr entry = api.Library.Export("sen_host_type_describe");
            return Marshal.GetDelegateForFunctionPointer<HostTypeDescribeFn>(entry)(host, qualifiedName, buffer, cap,
                                                                                     out needed);
        }
    }
}
