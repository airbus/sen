// === NativeApiTests.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using NUnit.Framework;
using Sen.Interop;

namespace Sen.Tests
{
    // The runtime's binding of the C library: the build of the runtime the tests run over, its entries, its ABI
    // version, and the helpers that carry text and memory across.
    [TestFixture]
    public sealed class NativeApiTests
    {
        // The runtime loaded is the build of it, net8.0 or netstandard2.0, that the build of the tests asked for.
        [Test]
        public void TheFaceLoadedIsTheOneTheBuildAskedFor()
        {
            string face = null;
            foreach (AssemblyMetadataAttribute a in typeof(NativeApiTests).Assembly.GetCustomAttributes<AssemblyMetadataAttribute>())
            {
                if (a.Key == "SenFramework")
                {
                    face = a.Value;
                }
            }
            Assert.That(face, Is.EqualTo("net8.0").Or.EqualTo("netstandard2.0"), "SenFramework in the test assembly's metadata");
            string expected = face == "net8.0" ? ".NETCoreApp,Version=v8.0" : ".NETStandard,Version=v2.0";
            TargetFrameworkAttribute built = typeof(NativeApi).Assembly.GetCustomAttribute<TargetFrameworkAttribute>();
            Assert.That(built, Is.Not.Null);
            Assert.That(built.FrameworkName, Is.EqualTo(expected));
        }

        // The runtime's assembly is named Sen.
        [Test]
        public void TheAssemblyIsNamedSen()
        {
            Assert.That(typeof(NativeApi).Assembly.GetName().Name, Is.EqualTo("Sen"));
        }

        // Every entry the runtime declares is bound to the library's export.
        [Test]
        public void EveryEntryIsBound()
        {
            NativeApi api = NativeApi.Get();
            int bound = 0;
            foreach (FieldInfo field in typeof(NativeApi).GetFields(BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public))
            {
                if (!typeof(Delegate).IsAssignableFrom(field.FieldType))
                {
                    continue;
                }
                Assert.That(field.GetValue(api), Is.Not.Null, field.Name + " is not bound");
                bound++;
            }
            Assert.That(bound, Is.GreaterThan(0), "no entry was found to check");
        }

        // The library answers the ABI version this runtime was built for, and accepts it declared.
        [Test]
        public void TheAbiVersionIsTheOneThisRuntimeWasBuiltFor()
        {
            NativeApi api = NativeApi.Get();
            Assert.That(api.AbiVersion(), Is.EqualTo(Abi.Version));
            Assert.That(api.AbiDeclare(Abi.Version), Is.EqualTo(Status.Ok));
        }

        // The last error set through the library reads back as the same text, outside ASCII too.
        [Test]
        public void TheLastErrorRoundTripsUtf8()
        {
            NativeApi api = NativeApi.Get();
            const string message = "ångström, 5 µm, 日本語, outside the code page";
            api.SetLastError(Memory.NulTerminatedUtf8(message));
            Assert.That(api.LastError(), Is.EqualTo(message));
        }

        // The library is loaded once and kept until the process ends, so every use binds the same entries.
        [Test]
        public void TheLibraryIsLoadedOnceForTheProcess()
        {
            Assert.That(NativeApi.Get(), Is.SameAs(NativeApi.Get()));
            Assert.That(NativeApi.Get().Library.Path, Is.EqualTo(Library.Locate()));
        }

        // A span over native memory reads the words written there.
        [Test]
        public void ASpanOverNativeMemoryReadsTheBytes()
        {
            IntPtr block = Marshal.AllocHGlobal(8);
            try
            {
                Marshal.WriteInt32(block, 0, 0x01020304);
                Marshal.WriteInt32(block, 4, unchecked((int)0xfffffffe));
                ReadOnlySpan<uint> words = Memory.Span<uint>(block, 2);
                Assert.That(words.Length, Is.EqualTo(2));
                Assert.That(words[0], Is.EqualTo(0x01020304u));
                Assert.That(words[1], Is.EqualTo(0xfffffffeu));
            }
            finally
            {
                Marshal.FreeHGlobal(block);
            }
        }

        // The UTF-8 helpers read a null pointer as the empty string, write a null string as null, and carry a
        // two-byte character with its terminating zero.
        [Test]
        public void Utf8HelpersHandleTheEdges()
        {
            Assert.That(Memory.Utf8FromNulTerminated(IntPtr.Zero), Is.EqualTo(string.Empty));
            Assert.That(Memory.NulTerminatedUtf8(null), Is.Null);
            byte[] bytes = Memory.NulTerminatedUtf8("µ");
            Assert.That(bytes, Is.EqualTo(new byte[] { 0xc2, 0xb5, 0 }));
            IntPtr block = Marshal.AllocHGlobal(bytes.Length);
            try
            {
                Marshal.Copy(bytes, 0, block, bytes.Length);
                Assert.That(Memory.Utf8FromNulTerminated(block), Is.EqualTo("µ"));
            }
            finally
            {
                Marshal.FreeHGlobal(block);
            }
        }
    }
}
