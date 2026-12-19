// === Exports.cs ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Sen.Impl;

namespace Sen.Interop
{
    /// <summary>
    /// The C# classes this process exports, each built when a pipeline's YAML objects entry names it. The C library
    /// keeps an export for the process's life, and so does this table; a later Export of the class replaces its
    /// factory.
    /// </summary>
    internal static class Exports
    {
        private static readonly ExportMakeFn make_ = EnterMake;
        private static readonly IntPtr Make = Marshal.GetFunctionPointerForDelegate(make_);
        private static readonly object lock_ = new object();
        private static readonly Dictionary<string, Export> byName_ = new Dictionary<string, Export>();

        [ThreadStatic]
        private static Pending? pending_;

        /// <summary>The build a pipeline asked for on this thread, inside an export's factory; null elsewhere.</summary>
        internal static Pending? Current
        {
            get { return pending_; }
        }

        internal static void Add(NativeApi api, ModelPackage package, uint classId, Type implementation,
                                 Func<string, byte[], NativeObject?> make)
        {
            string qualifiedName = package.PackageName + "." + implementation.Name;
            lock (lock_)
            {
                Export? earlier;
                if (byName_.TryGetValue(qualifiedName, out earlier) && earlier.Implementation != implementation)
                {
                    throw new SenException(SenErrorKind.Refused,
                                           "exporting " + qualifiedName + ": it is exported already as "
                                               + earlier.Implementation.FullName);
                }
                Export export = new Export(api, qualifiedName, implementation, make);
                export.User = Handles.Hold(export);
                Status status = api.ExportClass(classId, Memory.NulTerminatedUtf8(package.PackageName),
                                                 Memory.NulTerminatedUtf8(implementation.Name), Make, export.User);
                if (status != Status.Ok)
                {
                    Handles.Release(export.User);
                    throw Refusal(api, qualifiedName, status);
                }
                if (earlier != null)
                {
                    Handles.Release(earlier.User);
                }
                byName_[qualifiedName] = export;
            }
        }

        // State is the one refusal with a remedy to name: the kernel already holds the types.
        private static Exception Refusal(NativeApi api, string qualifiedName, Status status)
        {
            string what = "exporting " + qualifiedName;
            if (status == Status.State)
            {
                return Errors.For(status, what + ": " + api.LastError() + ": export before Kernel.Create");
            }
            return Errors.For(api, status, what);
        }

        // The C library's call, on the kernel's thread in the pipeline's start-up: the factory builds the object here.
        private static Status EnterMake(IntPtr user, IntPtr name, IntPtr ctor, UIntPtr ctorLen)
        {
            Export? export = Handles.Target(user) as Export;
            if (export == null)
            {
                return Status.Internal;
            }
            Pending? outer = pending_;
            try
            {
                string objectName = Memory.Utf8FromNulTerminated(name);
                byte[] bytes = new byte[(int)(ulong)ctorLen];
                if (bytes.Length != 0)
                {
                    Marshal.Copy(ctor, bytes, 0, bytes.Length);
                }
                Pending pending = new Pending(export.NativeApi, objectName);
                pending_ = pending;
                NativeObject? built = export.Make(objectName, bytes);
                if (built == null || !ReferenceEquals(built, pending.Built))
                {
                    export.NativeApi.SetLastError(Memory.NulTerminatedUtf8(
                        built == null ? "the factory exported as " + export.QualifiedName + " returned no object"
                                      : "the factory exported as " + export.QualifiedName
                                            + " returned an object it did not build"));
                    return Status.Internal;
                }
                return Status.Ok;
            }
            catch (Exception failure)
            {
                export.NativeApi.SetLastError(Memory.NulTerminatedUtf8(Errors.TextOf(failure)));
                return Status.Internal;
            }
            finally
            {
                pending_ = outer;
            }
        }

        private sealed class Export
        {
            internal Export(NativeApi api, string qualifiedName, Type implementation, Func<string, byte[], NativeObject?> make)
            {
                NativeApi = api;
                QualifiedName = qualifiedName;
                Implementation = implementation;
                Make = make;
            }

            internal NativeApi NativeApi { get; }

            internal string QualifiedName { get; }

            internal Type Implementation { get; }

            /// <summary>Its handle, the C library's user pointer, released when a later Export replaces it.</summary>
            internal IntPtr User { get; set; }

            internal Func<string, byte[], NativeObject?> Make { get; }
        }

        /// <summary>One build in progress: the name the pipeline asked for, and the object built for it.</summary>
        internal sealed class Pending
        {
            internal Pending(NativeApi api, string name)
            {
                NativeApi = api;
                Name = name;
            }

            internal NativeApi NativeApi { get; }

            internal string Name { get; }

            internal NativeObject? Built { get; set; }
        }
    }
}
