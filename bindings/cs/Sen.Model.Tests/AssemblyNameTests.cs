// === AssemblyNameTests.cs ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using NUnit.Framework;

namespace Sen.Model.Tests
{
    // A model's assembly file ends in .CSharp, so on Windows, which matches module names without case, it is never
    // taken for the package's native library; the code it holds keeps the model's own namespace.
    [TestFixture]
    public class AssemblyNameTests
    {
        // A model's assembly is named after its namespace with .CSharp appended, and its types keep the namespace.
        [Test]
        public void AModelsAssemblyFileEndsInCSharpAndItsNamespaceIsTheModels()
        {
            Assert.That(typeof(Airfield.Package).Assembly.GetName().Name, Is.EqualTo("Airfield.CSharp"));
            Assert.That(typeof(Airfield.Package).Namespace, Is.EqualTo("Airfield"));
            Assert.That(typeof(Hosting.Package).Assembly.GetName().Name, Is.EqualTo("Hosting.CSharp"));
        }
    }
}
