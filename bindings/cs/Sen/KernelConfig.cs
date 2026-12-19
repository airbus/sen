// === KernelConfig.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using Sen.Impl;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// Sen's kernel configuration, as its own launcher takes it, plus the C# components added to it. Creating a
    /// kernel consumes it. A YAML document Sen cannot parse ends the process.
    /// </summary>
    public sealed class KernelConfig : IDisposable
    {
        private readonly List<Component> components_ = new List<Component>();
        private readonly NativeApi api_;
        private IntPtr config_;
        private bool consumed_;
        private bool disposed_;

        private KernelConfig(NativeApi api, IntPtr config)
        {
            api_ = api;
            config_ = config;
        }

        /// <summary>Reads a kernel configuration from a YAML file.</summary>
        /// <param name="path">The file's path; not null.</param>
        /// <returns>The configuration, yours to dispose unless <see cref="Kernel.Create"/> consumes it.</returns>
        /// <exception cref="ArgumentNullException"><paramref name="path"/> is null.</exception>
        /// <exception cref="SenException">
        /// Internal: Sen raised an error reading the configuration, as for a file it cannot open, or the C library
        /// found is not the one this runtime was built for.
        /// </exception>
        /// <exception cref="DllNotFoundException">
        /// Sen's C library was not found. It is looked for at the path in SEN_C_LIBRARY, beside Sen.dll, then on the
        /// platform's search path.
        /// </exception>
        public static KernelConfig FromYamlFile(string path)
        {
            if (path == null)
            {
                throw new ArgumentNullException(nameof(path));
            }
            return Take(delegate(NativeApi api, out IntPtr config)
            {
                return api.ConfigTakeFromYamlFile(Memory.NulTerminatedUtf8(path), out config);
            });
        }

        /// <summary>Reads a kernel configuration from a YAML document held in memory.</summary>
        /// <param name="yaml">The document; not null. An empty one is a valid, empty configuration.</param>
        /// <returns>The configuration, yours to dispose unless <see cref="Kernel.Create"/> consumes it.</returns>
        /// <exception cref="ArgumentNullException"><paramref name="yaml"/> is null.</exception>
        /// <exception cref="SenException">
        /// Internal: Sen raised an error reading the configuration, or the C library found is not the one this runtime
        /// was built for.
        /// </exception>
        /// <exception cref="DllNotFoundException">As for <see cref="FromYamlFile(string)"/>.</exception>
        public static KernelConfig FromYamlString(string yaml)
        {
            if (yaml == null)
            {
                throw new ArgumentNullException(nameof(yaml));
            }
            return Take(delegate(NativeApi api, out IntPtr config)
            {
                return api.ConfigTakeFromYamlString(Memory.NulTerminatedUtf8(yaml), out config);
            });
        }

        /// <summary>Adds a C# component. Its hooks are called on a thread the kernel makes.</summary>
        /// <param name="component">The component, never added to a configuration before; not null.</param>
        /// <exception cref="ArgumentNullException"><paramref name="component"/> is null.</exception>
        /// <exception cref="ObjectDisposedException">The configuration is disposed.</exception>
        /// <exception cref="SenException">
        /// State: the configuration has been made into a kernel, or the component was added to a configuration
        /// before. Refused: its group is zero, its cycle time is negative, or a component added here before has its
        /// name.
        /// </exception>
        public void Add(Component component)
        {
            if (component == null)
            {
                throw new ArgumentNullException(nameof(component));
            }
            ThrowIfUnusable();
            if (component.WasAdded)
            {
                throw new SenException(SenErrorKind.State,
                                       "the component '" + component.Name + "' was added to a configuration before; "
                                       + "one component runs in one kernel, once, so build another");
            }

            IntPtr name = Memory.AllocUtf8(component.Name);
            IntPtr parameters = Memory.AllocUtf8(component.Options.Parameters);
            IntPtr user = Handles.Hold(component);
            try
            {
                ComponentDesc desc = Describe(component, name, parameters);
                ComponentHooks hooks = HooksFor(user);
                IntPtr handle;
                Status status = api_.ConfigAddComponent(config_, ref desc, ref hooks, out handle);
                if (status != Status.Ok)
                {
                    Handles.Release(user);
                    throw Errors.For(api_, status, "adding the component '" + component.Name + "'");
                }
                // Listed first: the configuration's release then gives the handle back whatever Attached does.
                components_.Add(component);
                component.Attached(api_, handle);
            }
            finally
            {
                Memory.FreeUtf8(name);
                Memory.FreeUtf8(parameters);
            }
        }

        /// <summary>
        /// Links a model's generated package for the rest of the process, as a C++ configuration imports one. Needed
        /// for a model no pipeline imports: a kernel takes the types before it starts, and refuses a class it lacks.
        /// </summary>
        /// <typeparam name="T">The model's generated package class.</typeparam>
        /// <returns>The package, whose Export methods export C# classes.</returns>
        /// <exception cref="ObjectDisposedException">The configuration is disposed.</exception>
        /// <exception cref="SenException">
        /// State: the configuration has been made into a kernel. Refused: the model's glue library was generated from
        /// other STL files than its assembly, or by another version of Sen.
        /// </exception>
        /// <exception cref="DllNotFoundException">
        /// The model's glue library was not found beside the model's assembly, beside Sen's C library, or on the
        /// platform's search path.
        /// </exception>
        public T Link<T>()
            where T : ModelPackage, new()
        {
            ThrowIfUnusable();
            T package = new T();
            Glue.Link(api_, package);
            package.Linked(api_);
            return package;
        }

        /// <summary>
        /// Releases the configuration and the components added to it, unless a kernel took them; a second call does
        /// nothing.
        /// </summary>
        public void Dispose()
        {
            if (disposed_)
            {
                return;
            }
            disposed_ = true;
            if (!consumed_ && config_ != IntPtr.Zero)
            {
                api_.ConfigRelease(config_);
            }
            config_ = IntPtr.Zero;
            // A component handle outlives the configuration and is the adder's to release. A kernel takes that
            // duty with the components; a configuration that never became one keeps it.
            ReleaseComponents(components_);
        }

        /// <summary>Releases component handles nobody else will: their free callback lets the object go.</summary>
        internal static void ReleaseComponents(List<Component> components)
        {
            foreach (Component component in components)
            {
                if (component.NativeHandle != IntPtr.Zero)
                {
                    component.Release();
                }
            }
            components.Clear();
        }

        internal IntPtr Consume(out List<Component> components)
        {
            ThrowIfUnusable();
            consumed_ = true;
            components = new List<Component>(components_);
            components_.Clear();
            IntPtr config = config_;
            config_ = IntPtr.Zero;
            return config;
        }

        private static KernelConfig Take(TakeConfig take)
        {
            NativeApi api = NativeApi.Get();
            IntPtr config;
            Status status = take(api, out config);
            Errors.Check(api, status, "reading the kernel configuration");
            return new KernelConfig(api, config);
        }

        private static ComponentHooks HooksFor(IntPtr user)
        {
            ComponentHooks hooks = default;
            hooks.Size = (uint)Marshal.SizeOf(typeof(ComponentHooks));
            hooks.User = user;
            hooks.UserFree = Hooks.Free;
            hooks.Preload = Hooks.Preload;
            hooks.Load = Hooks.Load;
            hooks.Init = Hooks.Init;
            hooks.RunStarting = Hooks.RunStarting;
            hooks.Cycle = Hooks.Cycle;
            hooks.RunEnded = Hooks.RunEnded;
            hooks.Unload = Hooks.Unload;
            hooks.PostUnloadCleanup = Hooks.PostUnloadCleanup;
            return hooks;
        }

        private static ComponentDesc Describe(Component component, IntPtr name, IntPtr parameters)
        {
            ComponentDesc desc = default;
            desc.Size = (uint)Marshal.SizeOf(typeof(ComponentDesc));
            desc.Name = name;
            desc.ParamsYaml = parameters;
            desc.Group = component.Options.Group;
            desc.CycleNs = component.Options.CycleTime.Nanoseconds;
            desc.RealTimeOnly = component.Options.RealTimeOnly ? (byte)1 : (byte)0;
            return desc;
        }

        private void ThrowIfUnusable()
        {
            if (disposed_)
            {
                throw new ObjectDisposedException(nameof(KernelConfig));
            }
            if (consumed_)
            {
                throw new SenException(SenErrorKind.State, "this configuration has been made into a kernel");
            }
        }

        private delegate Status TakeConfig(NativeApi api, out IntPtr config);
    }
}
