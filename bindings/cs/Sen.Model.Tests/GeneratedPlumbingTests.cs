// === GeneratedPlumbingTests.cs =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.ComponentModel;
using System.Reflection;
using NUnit.Framework;
using Airfield;
using Hosting;

namespace Sen.Model.Tests
{
    // The generated code's own members carry the mark that keeps them out of an editor's completion: a value type's
    // decoder and encoder, a Base's construction and bodies, a package's names. The members an author uses do not.
    [TestFixture]
    public sealed class GeneratedPlumbingTests
    {
        private const BindingFlags Declared = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance
                                              | BindingFlags.Static | BindingFlags.DeclaredOnly;

        // A value type's ReadFrom and WriteTo are hidden from completion; its count, elements and value are not.
        [Test]
        public void AValueTypesDecoderAndEncoderAreHidden()
        {
            AssertHidden(typeof(ModelNames), new[] { "ReadFrom", "WriteTo" }, true);
            AssertHidden(typeof(Speed), new[] { "ReadFrom" }, true);
            AssertHidden(typeof(ModelNames), new[] { "Count", "ToArray" }, false);
            AssertHidden(typeof(Speed), new[] { "Value" }, false);
        }

        // A Base's body dispatch and the constructor a derived Base calls are hidden; its checked-set hook, method
        // body, property and the constructor an author calls are not.
        [Test]
        public void ABasesConstructionAndBodiesAreHiddenAndItsHooksAreNot()
        {
            Type ship = typeof(Ship.Base);
            AssertHidden(ship, new[] { "InvokeBody", "InvokeDeferred", "AcceptsSet" }, true);
            AssertHidden(ship, new[] { "SpeedAcceptsSet", "PlotImpl", "Speed" }, false);

            ConstructorInfo[] constructors = ship.GetConstructors(Declared);
            ConstructorInfo construction = Array.Find(constructors, c => FirstParameter(c) == "Construction");
            ConstructorInfo byName = Array.Find(constructors, c => FirstParameter(c) == "String");
            Assert.That(construction, Is.Not.Null);
            Assert.That(Hidden(construction), Is.True, "the constructor a derived class's Base calls");
            Assert.That(byName, Is.Not.Null);
            Assert.That(Hidden(byName), Is.False, "the constructor an author calls");
        }

        // A package's name and contract token, which only the glue reads, are hidden from completion.
        [Test]
        public void APackagesNamesAreHidden()
        {
            AssertHidden(typeof(global::Hosting.Package), new[] { "PackageName", "ContractToken" }, true);
        }

        private static string FirstParameter(ConstructorInfo constructor)
        {
            ParameterInfo[] parameters = constructor.GetParameters();
            return parameters.Length == 0 ? null : parameters[0].ParameterType.Name;
        }

        private static void AssertHidden(Type type, string[] names, bool hidden)
        {
            foreach (string name in names)
            {
                MemberInfo[] members = type.GetMember(name, MemberTypes.All, Declared);
                Assert.That(members, Is.Not.Empty, type.Name + "." + name + " is not declared");
                foreach (MemberInfo member in members)
                {
                    Assert.That(Hidden(member), Is.EqualTo(hidden), type.Name + "." + name);
                }
            }
        }

        private static bool Hidden(MemberInfo member)
        {
            EditorBrowsableAttribute mark = member.GetCustomAttribute<EditorBrowsableAttribute>(false);
            return mark != null && mark.State == EditorBrowsableState.Never;
        }
    }
}
