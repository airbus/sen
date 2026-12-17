// === ModelPackage.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.ComponentModel;
using Sen.Interop;

namespace Sen.Impl
{
    /// <summary>
    /// For generated code: a model's generated package as a configuration links it, its glue library's name and the
    /// contract token generated over the model's inputs. <see cref="KernelConfig.Link{T}"/> takes each glued
    /// model's own Package.
    /// </summary>
    [EditorBrowsable(EditorBrowsableState.Never)]
    public abstract class ModelPackage
    {
        private NativeApi? api_;

        /// <summary>The package's name, which names its glue library and that library's link entry.</summary>
        public abstract string PackageName { get; }

        /// <summary>
        /// The contract token generated over the model's inputs; a glue generated from other inputs refuses it.
        /// </summary>
        public abstract ulong ContractToken { get; }

        internal void Linked(NativeApi api)
        {
            api_ = api;
        }

        /// <summary>
        /// For generated code: exports a C# class implementing a class of this package under the implementation's
        /// name, built through <paramref name="make"/> for a pipeline's YAML objects entry.
        /// </summary>
        /// <param name="classId">The id of the class it implements, as the class's generated code holds it.</param>
        /// <param name="implementation">The C# class; not null, and not generic.</param>
        /// <param name="make">
        /// Builds the object from its name and its constructor values' bare encodings; not null.
        /// </param>
        /// <exception cref="ArgumentNullException">
        /// <paramref name="implementation"/> or <paramref name="make"/> is null.
        /// </exception>
        /// <exception cref="SenException">
        /// State when this is not the package <see cref="KernelConfig.Link{T}"/> returned, or while a kernel runs;
        /// Refused for a generic class, a name another class is exported under, or a class Sen cannot build.
        /// </exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected void ExportClass(uint classId, Type implementation, Func<string, byte[], NativeObject> make)
        {
            if (implementation == null)
            {
                throw new ArgumentNullException(nameof(implementation));
            }
            if (make == null)
            {
                throw new ArgumentNullException(nameof(make));
            }
            if (api_ == null)
            {
                throw new SenException(SenErrorKind.State, "call Export on the package that config.Link<"
                                                                     + GetType().FullName + ">() returns");
            }
            if (implementation.IsGenericType)
            {
                throw new SenException(SenErrorKind.Refused, implementation.FullName
                                                                       + " is generic, and a YAML entry names a plain class");
            }
            Exports.Add(api_, this, classId, implementation, make);
        }
    }
}
