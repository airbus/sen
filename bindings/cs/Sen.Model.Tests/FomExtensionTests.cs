// === FomExtensionTests.cs ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using NUnit.Framework;

namespace Sen.Model.Tests
{
    // A FOM class with an attribute added by an extension file: the C# class has it, and the glue, generated with the
    // same file, takes the assembly's token.
    [TestFixture]
    public sealed class FomExtensionTests
    {
        // The generated class has the attribute the extension adds, which this file's compiling checks, and its glue
        // links, which Link checks against the token the assembly was generated with.
        [Test]
        public void AnExtendedClassHasTheAddedAttributeAndLinksThroughItsGlue()
        {
            string added = nameof(Site.Sensor.Bearing);
            using (KernelConfig config = KernelConfig.FromYamlString("kernel:\n  appName: sen_cs_extension\n"))
            {
                Assert.DoesNotThrow(() => config.Link<SiteExtension.Package>(),
                                    "the glue refused a class with " + added);
            }
        }
    }
}
