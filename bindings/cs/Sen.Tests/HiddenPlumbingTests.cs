// === HiddenPlumbingTests.cs ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.ComponentModel;
using System.Linq;
using System.Reflection;
using NUnit.Framework;
using Sen;

namespace Sen.Tests
{
    // What only generated code uses is in Sen.Impl, as C++ keeps it in sen::impl, and carries the mark that keeps
    // it out of an editor's completion; what an author writes against does not carry it.
    [TestFixture]
    public sealed class HiddenPlumbingTests
    {
        private const BindingFlags Declared = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance
                                              | BindingFlags.Static | BindingFlags.DeclaredOnly;

        private static readonly string[] Plumbing =
        {
            "Cell", "ModelPackage", "ObjectCore", "SubscriptionHandle", "WireCursor", "WireWriter",
        };

        // Sen.Impl holds the plumbing types and no other, and each is hidden from completion.
        [Test]
        public void EveryPublicTypeOfSenImplIsHiddenFromCompletion()
        {
            Type[] impl = TopLevel("Sen.Impl");
            Assert.That(impl.Select(t => t.Name), Is.EquivalentTo(Plumbing));
            foreach (Type type in impl)
            {
                Assert.That(Hidden(type), Is.True, type.Name);
            }
        }

        // No public type of the Sen namespace is hidden from completion, and none of the plumbing types is there.
        [Test]
        public void NoTypeAnAuthorWritesAgainstIsHidden()
        {
            Type[] sen = TopLevel("Sen");
            Assert.That(sen.Select(t => t.Name), Does.Contain("Component").And.Contain("NativeObject"));
            foreach (Type type in sen)
            {
                Assert.That(Hidden(type), Is.False, type.Name);
                Assert.That(Plumbing, Does.Not.Contain(type.Name), type.Name + " is still in Sen");
            }
        }

        // On NativeObject and Subscription, the members only generated code uses are hidden from completion, and the
        // members and hooks an author uses are not.
        [Test]
        public void ThePlumbingOfTheClassesAnAuthorDerivesFromIsHiddenAndTheirHooksAreNot()
        {
            AssertHidden(typeof(NativeObject),
                         new[]
                         {
                             ".ctor", "Body", "AnswerWriter`1", "Build", "Stage", "Raise", "Staged", "InvokeBody",
                             "InvokeDeferred", "Answer", "AcceptsSet", "DeferredAnswer", "Construction",
                         },
                         true);
            AssertHidden(typeof(NativeObject),
                         new[]
                         {
                             "Name", "Id", "LastCommitTime", "Dispose", "Registered", "Update", "Unregistered",
                             "PreDrain", "PreCommit",
                         },
                         false);
            AssertHidden(typeof(Subscription<,>),
                         new[] { ".ctor", "RowOf", "ReadCell", "SetCommitTime", "MakeObject", "KeepsBytes" },
                         true);
            AssertHidden(typeof(Subscription<,>),
                         new[]
                         {
                             "Count", "Rows", "Added", "Removed", "Objects", "Spread", "TryGet", "Snapshot", "Dispose",
                         },
                         false);
        }

        private static Type[] TopLevel(string ns)
        {
            Type[] exported = typeof(NativeObject).Assembly.GetExportedTypes();
            return exported.Where(t => t.Namespace == ns && !t.IsNested).ToArray();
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
