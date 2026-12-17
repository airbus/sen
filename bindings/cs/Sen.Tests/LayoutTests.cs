// === LayoutTests.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Linq;
using NUnit.Framework;
using Sen.Interop;

namespace Sen.Tests
{
    // The runtime's mirrors of the C library's structs, against the layouts the library publishes, and the message a
    // mismatch is named by.
    [TestFixture]
    public sealed class LayoutTests
    {
        // One case per mirror, named by its kind; the index because a public test cannot take an internal type.
        private static IEnumerable<TestCaseData> Mirrors()
        {
            for (int i = 0; i < Layouts.All.Length; i++)
            {
                yield return new TestCaseData(i).SetName("MirrorAgreesWithTheLibrary(" + Layouts.All[i].Kind + ")");
            }
        }

        // Each mirror has the size, the field count and the field offsets the library publishes for its kind.
        [TestCaseSource(nameof(Mirrors))]
        public void MirrorAgreesWithTheLibrary(int index)
        {
            Layouts.Mirror mirror = Layouts.All[index];
            NativeApi api = NativeApi.Get();
            uint[] theirs = api.ReadLayout(mirror.Kind);
            Assert.That(theirs.Length, Is.EqualTo(mirror.Fields.Length + 1), "the field count of " + mirror.Kind);
            Assert.That(Layouts.Compare(mirror, theirs), Is.Null);
        }

        // Every kind of struct the runtime names is mirrored, but the kernel hooks, which the runtime does not pass. A
        // kind past the last the library publishes is a mismatch between the two, so Internal.
        [Test]
        public void EveryKindTheRuntimePassesIsMirroredAndAnUnknownKindIsRefused()
        {
            AbiStruct[] passed = Enum.GetValues(typeof(AbiStruct))
                                     .Cast<AbiStruct>()
                                     .Where(kind => kind != AbiStruct.Unknown && kind != AbiStruct.KernelHooks)
                                     .ToArray();
            Assert.That(Layouts.All.Select(mirror => mirror.Kind), Is.EquivalentTo(passed));

            AbiStruct past = (AbiStruct)(passed.Max(kind => (int)kind) + 1);
            SenException thrown = Assert.Throws<SenException>(() => NativeApi.Get().ReadLayout(past));
            Assert.That(thrown.Kind, Is.EqualTo(SenErrorKind.Internal));
            Assert.That(thrown.Message, Does.Contain("no ABI struct of that kind"));
        }

        // A layout with a field fewer is named by its kind and the word fields.
        [Test]
        public void AWrongFieldCountIsNamedByKind()
        {
            Layouts.Mirror mirror = Layouts.All[0];
            uint[] mine = Layouts.Describe(mirror);
            uint[] shorter = new uint[mine.Length - 1];
            Array.Copy(mine, shorter, shorter.Length);
            string why = Layouts.Compare(mirror, shorter);
            Assert.That(why, Does.StartWith(mirror.Kind + ":").And.Contain("fields"));
        }

        // A layout of another size is named by its kind and the word size.
        [Test]
        public void AWrongSizeIsNamedByKind()
        {
            Layouts.Mirror mirror = Layouts.All[0];
            uint[] theirs = Layouts.Describe(mirror);
            theirs[0] += 8;
            string why = Layouts.Compare(mirror, theirs);
            Assert.That(why, Does.StartWith(mirror.Kind + ": size"));
        }

        // A field at another offset is named by its kind and the field.
        [Test]
        public void AWrongOffsetNamesTheField()
        {
            Layouts.Mirror mirror = Layouts.All[0];
            uint[] theirs = Layouts.Describe(mirror);
            theirs[3] += 4;
            string why = Layouts.Compare(mirror, theirs);
            Assert.That(why, Does.StartWith(mirror.Kind + "." + mirror.Fields[2] + ": offset"));
        }

        // A layout that agrees with the mirror reports nothing.
        [Test]
        public void AnAgreeingLayoutReportsNothing()
        {
            Layouts.Mirror mirror = Layouts.All[0];
            Assert.That(Layouts.Compare(mirror, Layouts.Describe(mirror)), Is.Null);
        }
    }
}
