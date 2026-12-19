// === LibraryTests.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.IO;
using System.Runtime.InteropServices;
using NUnit.Framework;
using Sen.Interop;

namespace Sen.Tests
{
    // Loading the C library and finding its exports, and where the runtime looks for it.
    [TestFixture]
    public sealed class LibraryTests
    {
        // The library at SEN_C_LIBRARY loads, keeps its path, and hands out the address of an export.
        [Test]
        public void TheLibraryLoadsAndHandsOutAnExport()
        {
            Library library = Library.Load(TestLibrary.Path);
            Assert.That(library.Path, Is.EqualTo(TestLibrary.Path));
            Assert.That(library.Export("sen_abi_version"), Is.Not.EqualTo(IntPtr.Zero));
        }

        // A library that is not there is refused with DllNotFoundException naming its path.
        [Test]
        public void AMissingLibraryIsDllNotFound()
        {
            string nowhere = Path.Combine(Path.GetTempPath(), "sen-no-such-library-" + Guid.NewGuid().ToString("N") + ".so");
            DllNotFoundException thrown = Assert.Throws<DllNotFoundException>(() => Library.Load(nowhere));
            Assert.That(thrown.Message, Does.Contain(nowhere));
        }

        // An export the library does not have is refused with EntryPointNotFoundException naming it.
        [Test]
        public void AMissingEntryIsEntryPointNotFoundNamingIt()
        {
            Library library = Library.Load(TestLibrary.Path);
            EntryPointNotFoundException thrown =
                Assert.Throws<EntryPointNotFoundException>(() => library.Export("sen_no_such_entry"));
            Assert.That(thrown.Message, Does.Contain("sen_no_such_entry"));
        }

        // The library is looked for first at the path SEN_C_LIBRARY names.
        [Test]
        public void LocateReadsTheEnvironmentFirst()
        {
            Assert.That(Library.Locate(), Is.EqualTo(TestLibrary.Path));
        }

        // The library's file name is the platform's form of sen_c.
        [Test]
        public void ThePlatformFileNameIsTheCLibraryFile()
        {
            string expected = RuntimeInformation.IsOSPlatform(OSPlatform.Windows) ? "sen_c.dll"
                : RuntimeInformation.IsOSPlatform(OSPlatform.OSX) ? "libsen_c.dylib" : "libsen_c.so";
            Assert.That(Library.PlatformFileName, Is.EqualTo(expected));
        }

        // With SEN_C_LIBRARY unset, the library is looked for beside the runtime's assembly, then by its bare file name
        // on the platform's search path. The copy beside the assembly is the test's own, removed after.
        [Test]
        public void LocateFallsBackBesideTheAssemblyThenToTheBareName()
        {
            string saved = TestLibrary.Path;
            string beside = Path.Combine(Path.GetDirectoryName(typeof(Library).Assembly.Location), Library.PlatformFileName);
            Assert.That(File.Exists(beside), Is.False, "a library already beside the runtime, which the test would delete");
            try
            {
                Environment.SetEnvironmentVariable(Library.EnvironmentVariable, null);
                File.Copy(saved, beside);
                Assert.That(Library.Locate(), Is.EqualTo(beside));
                File.Delete(beside);
                Assert.That(Library.Locate(), Is.EqualTo(Library.PlatformFileName));
            }
            finally
            {
                if (File.Exists(beside))
                {
                    File.Delete(beside);
                }
                Environment.SetEnvironmentVariable(Library.EnvironmentVariable, saved);
            }
        }
    }
}
