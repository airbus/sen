// === Library.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;

namespace Sen.Interop
{
    /// <summary>
    /// A native library, loaded by path and kept until the process ends: Sen's C library and each model's glue.
    /// NativeLibrary on net8.0; the netstandard2.0 build carries its own loader.
    /// </summary>
    internal sealed class Library
    {
        internal const string EnvironmentVariable = "SEN_C_LIBRARY";

        private readonly IntPtr handle_;

        private Library(IntPtr handle, string path)
        {
            handle_ = handle;
            Path = path;
        }

        internal string Path { get; }

        /// <summary>The file name the platform gives the C library.</summary>
        internal static string PlatformFileName
        {
            get
            {
                if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
                {
                    return "sen_c.dll";
                }
                if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
                {
                    return "libsen_c.dylib";
                }
                return "libsen_c.so";
            }
        }

        /// <summary>
        /// Where the library is looked for: the path in SEN_C_LIBRARY, the file beside this assembly, then the
        /// bare name for the platform's own search. Nothing an author writes names it.
        /// </summary>
        internal static string Locate()
        {
            string? fromEnvironment = Environment.GetEnvironmentVariable(EnvironmentVariable);
            if (fromEnvironment != null && fromEnvironment.Length != 0)
            {
                return fromEnvironment;
            }
            string? assemblyDirectory = null;
            try
            {
                string location = typeof(Library).Assembly.Location;
                if (!string.IsNullOrEmpty(location))
                {
                    assemblyDirectory = System.IO.Path.GetDirectoryName(location);
                }
            }
            catch (NotSupportedException)
            {
                assemblyDirectory = null;
            }
            if (assemblyDirectory != null)
            {
                string beside = System.IO.Path.Combine(assemblyDirectory, PlatformFileName);
                if (File.Exists(beside))
                {
                    return beside;
                }
            }
            return PlatformFileName;
        }

        internal static Library Load(string path)
        {
            if (string.IsNullOrEmpty(path))
            {
                throw new ArgumentException("the library path is empty", nameof(path));
            }
            PutItsDirectoryOnThePath(path);
#if NETSTANDARD2_0
            IntPtr handle = Loader.Open(path);
#else
            IntPtr handle = NativeLibrary.Load(path);
#endif
            return new Library(handle, path);
        }

        // Two loads at once, from two threads, would each read PATH before the other writes it.
        private static readonly object pathLock_ = new object();

        /// <summary>On Windows, the library's directory goes first on this process's PATH, once and for the rest of the
        /// process, so what it imports and what Sen's kernel later loads by name are found. Unity sets and clears the
        /// DLL directory around its own loads, so that setting is left to it.</summary>
        internal static void PutItsDirectoryOnThePath(string path)
        {
            if (!RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
            {
                return;
            }
            if (!System.IO.Path.IsPathRooted(path))
            {
                return;  // a bare name: the loader's own search finds it, or says it could not
            }
            string? directory = System.IO.Path.GetDirectoryName(path);
            if (directory == null || directory.Length == 0)
            {
                return;
            }
            lock (pathLock_)
            {
                string current = Environment.GetEnvironmentVariable("PATH") ?? string.Empty;
                foreach (string entry in current.Split(System.IO.Path.PathSeparator))
                {
                    if (string.Equals(entry.Trim().TrimEnd('\\', '/'), directory.TrimEnd('\\', '/'),
                                      StringComparison.OrdinalIgnoreCase))
                    {
                        return;
                    }
                }
                Environment.SetEnvironmentVariable("PATH", current.Length == 0 ? directory
                                                                                : directory + System.IO.Path.PathSeparator + current);
            }
        }

        /// <summary>The address of an exported entry; a missing one is EntryPointNotFoundException naming it.</summary>
        internal IntPtr Export(string name)
        {
#if NETSTANDARD2_0
            return Loader.Symbol(handle_, name);
#else
            return NativeLibrary.GetExport(handle_, name);
#endif
        }

#if NETSTANDARD2_0
        // The platform loaders, which the netstandard2.0 build loads through, as NativeLibrary does on net8.0.
        private static class Loader
        {
            private const int RtldNow = 2;

            internal static IntPtr Open(string path)
            {
                if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
                {
                    IntPtr module = Win32.LoadLibraryW(path);
                    if (module == IntPtr.Zero)
                    {
                        throw new DllNotFoundException(path + ": " + new Win32Exception(Marshal.GetLastWin32Error()).Message);
                    }
                    return module;
                }
                IntPtr handle = RuntimeInformation.IsOSPlatform(OSPlatform.OSX) ? Darwin.dlopen(path, RtldNow) : Linux.Open(path, RtldNow);
                if (handle == IntPtr.Zero)
                {
                    throw new DllNotFoundException(path + ": " + LastError());
                }
                return handle;
            }

            internal static IntPtr Symbol(IntPtr handle, string name)
            {
                IntPtr address;
                if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
                {
                    address = Win32.GetProcAddress(handle, name);
                }
                else if (RuntimeInformation.IsOSPlatform(OSPlatform.OSX))
                {
                    address = Darwin.dlsym(handle, name);
                }
                else
                {
                    address = Linux.Symbol(handle, name);
                }
                if (address == IntPtr.Zero)
                {
                    throw new EntryPointNotFoundException(name);
                }
                return address;
            }

            private static string LastError()
            {
                IntPtr text = RuntimeInformation.IsOSPlatform(OSPlatform.OSX) ? Darwin.dlerror() : Linux.Error();
                return text == IntPtr.Zero ? "(no error text)" : Memory.Utf8FromNulTerminated(text);
            }
        }

        private static class Win32
        {
            [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
            internal static extern IntPtr LoadLibraryW(string path);

            [DllImport("kernel32", CharSet = CharSet.Ansi, SetLastError = true, BestFitMapping = false)]
            internal static extern IntPtr GetProcAddress(IntPtr module, string name);
        }

        private static class Darwin
        {
            [DllImport("libSystem.B.dylib")]
            internal static extern IntPtr dlopen(string path, int flags);

            [DllImport("libSystem.B.dylib")]
            internal static extern IntPtr dlsym(IntPtr handle, string name);

            [DllImport("libSystem.B.dylib")]
            internal static extern IntPtr dlerror();
        }

        // glibc 2.34 folded libdl into libc and ships libdl.so.2 as a stub; older glibc exports nothing of this
        // from libc. Neither is a version this code can ask about, so it tries libdl and falls back once.
        private static class Linux
        {
            private static bool useLibc_;

            internal static IntPtr Open(string path, int flags)
            {
                if (useLibc_)
                {
                    return LibC.dlopen(path, flags);
                }
                try
                {
                    return LibDl.dlopen(path, flags);
                }
                catch (DllNotFoundException)
                {
                    useLibc_ = true;
                }
                catch (EntryPointNotFoundException)
                {
                    useLibc_ = true;
                }
                return LibC.dlopen(path, flags);
            }

            internal static IntPtr Symbol(IntPtr handle, string name)
            {
                return useLibc_ ? LibC.dlsym(handle, name) : LibDl.dlsym(handle, name);
            }

            internal static IntPtr Error()
            {
                return useLibc_ ? LibC.dlerror() : LibDl.dlerror();
            }

            private static class LibDl
            {
                [DllImport("libdl.so.2")]
                internal static extern IntPtr dlopen(string path, int flags);

                [DllImport("libdl.so.2")]
                internal static extern IntPtr dlsym(IntPtr handle, string name);

                [DllImport("libdl.so.2")]
                internal static extern IntPtr dlerror();
            }

            private static class LibC
            {
                [DllImport("libc")]
                internal static extern IntPtr dlopen(string path, int flags);

                [DllImport("libc")]
                internal static extern IntPtr dlsym(IntPtr handle, string name);

                [DllImport("libc")]
                internal static extern IntPtr dlerror();
            }
        }
#endif
    }
}
