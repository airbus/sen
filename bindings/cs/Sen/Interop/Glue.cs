// === Glue.cs =========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using Sen.Impl;

namespace Sen.Interop
{
    // A model's glue library, loaded once and kept for the process's life: the C library keeps what a package links
    // until the process ends, and the functions it registered live in this library.
    internal static class Glue
    {
        private static readonly object lock_ = new object();
        private static readonly Dictionary<string, Library> loaded_ = new Dictionary<string, Library>();
        private static readonly Dictionary<string, GlueLinkFn> links_ = new Dictionary<string, GlueLinkFn>();

        /// <summary>
        /// Links the model's glue with the token its assembly carries, refusing one from other inputs. Before the start
        /// it gives the kernel the model's types; while a kernel runs, as a generated subscription or owner does on first
        /// use, it records the glue of a model whose types that kernel holds and is refused otherwise. A second link does
        /// nothing.
        /// </summary>
        internal static void Link(NativeApi api, ModelPackage model)
        {
            string name = model.PackageName;
            if (string.IsNullOrEmpty(name))
            {
                throw new ArgumentException("a model package names its glue", nameof(model));
            }
            lock (lock_)
            {
                GlueLinkFn? link;
                if (!links_.TryGetValue(name, out link))
                {
                    Library? library;
                    if (!loaded_.TryGetValue(name, out library))
                    {
                        library = Library.Load(Locate(api, model));
                        loaded_.Add(name, library);
                    }
                    link = Marshal.GetDelegateForFunctionPointer<GlueLinkFn>(library.Export(LinkEntryOf(name)));
                    links_.Add(name, link);
                }
                Status status = link(model.ContractToken);
                if (status == Status.Ok)
                {
                    return;
                }
                string what = "linking the " + name + " package";
                if (status == Status.State)
                {
                    // The remedy in the author's own terms: the model's package, linked before the kernel exists.
                    throw Errors.For(status, what + ": " + api.LastError() + ": call config.Link<" + model.GetType().FullName
                                                 + ">() before Kernel.Create");
                }
                throw Errors.For(api, status, what);
            }
        }

        /// <summary>
        /// The entry a package's glue exports to link it, named as the glue generator's cIdentifier names it: from the
        /// package name's UTF-8, each byte that is not an ASCII letter or digit written as '_'.
        /// </summary>
        internal static string LinkEntryOf(string package)
        {
            byte[] bytes = Encoding.UTF8.GetBytes(package);
            StringBuilder entry = new StringBuilder("sen_");
            foreach (byte unit in bytes)
            {
                bool letterOrDigit = (unit >= 'a' && unit <= 'z') || (unit >= 'A' && unit <= 'Z')
                                     || (unit >= '0' && unit <= '9');
                entry.Append(letterOrDigit ? (char)unit : '_');
            }
            return entry.Append("_link").ToString();
        }

        /// <summary>
        /// Beside the model's assembly, beside the C library, then the bare name for the platform's search.
        /// </summary>
        private static string Locate(NativeApi api, ModelPackage model)
        {
            string file = FileName(model.PackageName);
            foreach (string? directory in new[] { DirectoryOf(model.GetType().Assembly.Location), DirectoryOf(api.Library.Path) })
            {
                if (directory != null && directory.Length != 0 && File.Exists(Path.Combine(directory, file)))
                {
                    return Path.Combine(directory, file);
                }
            }
            return file;
        }

        private static string FileName(string package)
        {
            if (RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
            {
                return package + "_c.dll";
            }
            return "lib" + package + "_c" + (RuntimeInformation.IsOSPlatform(OSPlatform.OSX) ? ".dylib" : ".so");
        }

        private static string? DirectoryOf(string path)
        {
            try
            {
                return string.IsNullOrEmpty(path) ? null : Path.GetDirectoryName(path);
            }
            catch (ArgumentException)
            {
                return null;
            }
        }
    }
}
