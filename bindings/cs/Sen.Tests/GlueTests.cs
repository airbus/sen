// === GlueTests.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using NUnit.Framework;
using Sen.Interop;

namespace Sen.Tests
{
    // The name the runtime looks a package's link entry up by, against the name its glue exports the entry under.
    [TestFixture]
    public sealed class GlueTests
    {
        // Each byte of the package name's UTF-8 that is not an ASCII letter or digit is written as '_', as the glue
        // generator writes it: a dot, a dash, a plus, and both bytes of an e-acute.
        [TestCase("airfield", "sen_airfield_link")]
        [TestCase("a.b_c", "sen_a_b_c_link")]
        [TestCase("my-pkg+2", "sen_my_pkg_2_link")]
        [TestCase("caf\u00e9", "sen_caf___link")]
        public void TheLinkEntryIsNamedAsTheGlueExportsIt(string package, string entry)
        {
            Assert.That(Glue.LinkEntryOf(package), Is.EqualTo(entry));
        }
    }
}
