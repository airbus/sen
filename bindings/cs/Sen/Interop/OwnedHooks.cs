// === OwnedHooks.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Reflection;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Sen.Impl;

namespace Sen.Interop
{
    // An owned object's way into C#: the table the C library is handed, its hooks and bodies, its stage and read-back.
    // The C library calls every hook on the owner's thread, so each is entered as the component's own hooks are. The
    // delegates are static fields, or kept in a list for the process's life, for the reason Hooks gives.
    internal static class OwnedHooks
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate byte AcceptsFn(IntPtr user, IntPtr self, uint propertyId, IntPtr value, UIntPtr length);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void LifecycleFn(IntPtr user, IntPtr self);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void RefusedFn(IntPtr user, IntPtr self, int reason, IntPtr detail);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate Status BodyFn(IntPtr user, IntPtr self, IntPtr args, UIntPtr length, IntPtr sink);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate Status ReleasedFn(IntPtr user, IntPtr self);

        private static readonly AcceptsFn accepts_ = EnterAccepts;
        private static readonly LifecycleFn registered_ = EnterRegistered;
        private static readonly LifecycleFn update_ = EnterUpdate;
        private static readonly LifecycleFn unregistered_ = EnterUnregistered;
        private static readonly LifecycleFn preDrain_ = EnterPreDrain;
        private static readonly LifecycleFn preCommit_ = EnterPreCommit;
        private static readonly RefusedFn refused_ = EnterRefused;
        private static readonly ReleasedFn released_ = EnterReleased;
        private static readonly Hooks.FreeFn freeExported_ = LetGoExported;

        private static readonly IntPtr Accepts = Marshal.GetFunctionPointerForDelegate(accepts_);
        private static readonly IntPtr Registered = Marshal.GetFunctionPointerForDelegate(registered_);
        private static readonly IntPtr Update = Marshal.GetFunctionPointerForDelegate(update_);
        private static readonly IntPtr Unregistered = Marshal.GetFunctionPointerForDelegate(unregistered_);
        private static readonly IntPtr PreDrain = Marshal.GetFunctionPointerForDelegate(preDrain_);
        private static readonly IntPtr PreCommit = Marshal.GetFunctionPointerForDelegate(preCommit_);
        private static readonly IntPtr Refused = Marshal.GetFunctionPointerForDelegate(refused_);
        private static readonly IntPtr ReleasedHook = Marshal.GetFunctionPointerForDelegate(released_);
        private static readonly IntPtr FreeExported = Marshal.GetFunctionPointerForDelegate(freeExported_);

        // The body of a slot does not know its slot, so each slot has its own closure; one array per class lists them.
        private static readonly object lock_ = new object();
        private static readonly List<BodyFn> slots_ = new List<BodyFn>();
        private static readonly List<IntPtr> slotPointers_ = new List<IntPtr>();
        private static readonly List<BodyFn> deferredSlots_ = new List<BodyFn>();
        private static readonly List<IntPtr> deferredSlotPointers_ = new List<IntPtr>();
        private static readonly Dictionary<uint, IntPtr> classBodies_ = new Dictionary<uint, IntPtr>();
        private static readonly Dictionary<Type, bool[]> drainHooks_ = new Dictionary<Type, bool[]>();

        // Set while this thread stages, so a checked hook that throws there is thrown again at the stage.
        [ThreadStatic]
        private static bool staging_;

        [ThreadStatic]
        private static Exception? acceptsFailure_;

        // Receives a property's value, so a read allocates only the array it returns; no hook runs while it is used.
        [ThreadStatic]
        private static byte[]? readBuffer_;

        /// <summary>For tests only: receives every line the runtime writes for a component, its name, level and text.</summary>
        internal static Action<string, LogLevel, string>? LogWatch;

        /// <summary>
        /// Builds the hosted object; on a refusal the C library took nothing, so the handle to the target is let go.
        /// </summary>
        internal static IntPtr Build(IObjectHost owner, NativeObject target, NativeObject.Construction construction)
        {
            IntPtr user = Handles.Hold(target);
            ImplTable table = TableFor(target, construction, user, Hooks.Free, false);
            IntPtr native;
            Status status = owner.NativeApi.OwnedTakeNew(owner.Core.Native, construction.ClassId,
                                                         Memory.NulTerminatedUtf8(construction.Name), construction.Values,
                                                         (UIntPtr)(ulong)construction.Values.Length, ref table, out native);
            if (status != Status.Ok)
            {
                Handles.Release(user);
                // As at a stage: Sen's refusal unchanged, as C++'s constructor throws it; any other names the object.
                throw Errors.For(owner.NativeApi, status, status == Status.Refused ? null : "building " + construction.Name);
            }
            return native;
        }

        /// <summary>Builds the object an export's factory makes for a pipeline, which owns it.</summary>
        internal static IntPtr BuildExported(PipelineHost host, NativeObject target, NativeObject.Construction construction)
        {
            IntPtr user = Handles.Hold(target);
            ImplTable table = TableFor(target, construction, user, FreeExported, true);
            IntPtr native;
            Status status = host.NativeApi.OwnedTakeExported(construction.ClassId,
                                                              Memory.NulTerminatedUtf8(construction.Name),
                                                              construction.Values,
                                                              (UIntPtr)(ulong)construction.Values.Length, ref table,
                                                              out native);
            if (status != Status.Ok)
            {
                Handles.Release(user);
                throw Errors.For(host.NativeApi, status, status == Status.Refused ? null : "building " + construction.Name);
            }
            return native;
        }

        private static ImplTable TableFor(NativeObject target, NativeObject.Construction construction, IntPtr user,
                                          IntPtr userFree, bool builtByAPipeline)
        {
            ImplTable table = default;
            table.Size = (uint)Marshal.SizeOf(typeof(ImplTable));
            table.User = user;
            table.UserFree = userFree;
            table.Accepts = Accepts;
            table.OnPublicationRefused = Refused;
            table.Registered = Registered;
            table.Update = Update;
            table.Unregistered = Unregistered;
            bool[] drain = DrainHooksOf(target.GetType());
            table.PreDrain = drain[0] ? PreDrain : IntPtr.Zero;
            table.PreCommit = drain[1] ? PreCommit : IntPtr.Zero;
            table.Methods = BodiesOf(construction.ClassId, construction.Bodies);
            table.MethodCount = (ulong)construction.Bodies.Length;
            // The removal's last steps, which the library runs for the object a pipeline built alone.
            table.Released = builtByAPipeline ? ReleasedHook : IntPtr.Zero;
            return table;
        }

        // The C library's free of an object a pipeline built, as the pipeline lets it go: the handle is detached from
        // here.
        private static void LetGoExported(IntPtr user)
        {
            try
            {
                TargetOf(user)?.Severed();
                Handles.Release(user);
            }
            catch (Exception)
            {
            }
        }

        internal static void Stage(NativeObject target, IntPtr native, uint propertyId, byte[] value)
        {
            Stage(target, native, propertyId, value, value.Length);
        }

        internal static void Stage(NativeObject target, IntPtr native, uint propertyId, byte[] value, int length)
        {
            IObjectHost owner = target.Owner;
            bool outer = staging_;
            staging_ = true;
            acceptsFailure_ = null;
            Status status;
            try
            {
                status = owner.NativeApi.OwnedStage(native, propertyId, value, (UIntPtr)(ulong)length);
            }
            finally
            {
                staging_ = outer;
            }
            Exception? thrown = acceptsFailure_;
            acceptsFailure_ = null;
            if (status != Status.Ok && thrown != null)
            {
                ExceptionDispatchInfo.Capture(thrown).Throw();
            }
            // A refusal carries Sen's text unchanged, as C++'s setter throws it; any other failure says what failed. The
            // text is built only on a failure, so a stage that succeeds allocates nothing here.
            if (status != Status.Ok)
            {
                throw Errors.For(owner.NativeApi, status,
                                 status == Status.Refused ? null : "staging a property of " + target.Name);
            }
        }

        internal static void Raise(NativeObject target, IntPtr native, uint eventId, byte[] args, Emit mode)
        {
            IObjectHost owner = target.Owner;
            Status status = owner.NativeApi.OwnedRaise(native, eventId, args, (UIntPtr)(ulong)args.Length,
                                                        mode == Emit.Now ? (byte)1 : (byte)0);
            // As at a stage: a value its type refuses carries Sen's text unchanged; any other failure says what failed.
            if (status != Status.Ok)
            {
                throw Errors.For(owner.NativeApi, status,
                                 status == Status.Refused ? null : "raising an event of " + target.Name);
            }
        }

        internal static byte[] Staged(NativeObject target, IntPtr native, uint propertyId)
        {
            return Read(target, native, propertyId, false);
        }

        internal static byte[] Current(NativeObject target, IntPtr native, uint propertyId)
        {
            return Read(target, native, propertyId, true);
        }

        /// <summary>One read into the caller's buffer, answering the C library's status.</summary>
        internal static Status ReadInto(NativeObject target, IntPtr native, uint propertyId, bool current, byte[] buffer,
                                        out int length)
        {
            NativeApi api = target.Owner.NativeApi;
            OwnedReadFn read = current ? api.OwnedCurrent : api.OwnedStaged;
            UIntPtr needed;
            Status status = read(native, propertyId, buffer, (UIntPtr)(ulong)buffer.Length, out needed);
            length = (int)(ulong)needed;
            return status;
        }

        private static byte[] Read(NativeObject target, IntPtr native, uint propertyId, bool current)
        {
            IObjectHost owner = target.Owner;
            byte[] buffer = readBuffer_ ?? (readBuffer_ = new byte[64]);
            while (true)
            {
                int length;
                Status status = ReadInto(target, native, propertyId, current, buffer, out length);
                if (status == Status.Ok)
                {
                    byte[] value = new byte[length];
                    Buffer.BlockCopy(buffer, 0, value, 0, length);
                    return value;
                }
                if (status != Status.BufferTooSmall || length <= buffer.Length)
                {
                    Errors.Check(owner.NativeApi, status == Status.BufferTooSmall ? Status.Internal : status,
                                 "reading a property of " + target.Name);
                }
                buffer = readBuffer_ = new byte[length];
            }
        }

        /// <summary>Gives Sen's refusal of an add to the add's callback, once per batch, or to the log without one.</summary>
        private static void Give(NativeObject target, PublicationRefusalReason reason, string detail)
        {
            RefusalBatch? batch = target.Batch;
            if (batch == null || batch.Given)
            {
                return;
            }
            batch.Given = true;
            if (batch.OnRefused != null)
            {
                batch.OnRefused(new PublicationRefusal(reason, detail, batch.Objects));
                return;
            }
            LogLine(target.Owner, LogLevel.Warn, "Sen refused the publication of " + target.Name + " and "
                                                 + (batch.Objects.Count - 1) + " other(s): " + reason + ", " + detail);
        }

        /// <summary>A line the runtime writes on a component's behalf, to its logger, then to LogWatch.</summary>
        internal static void LogLine(IObjectHost owner, LogLevel level, string text)
        {
            owner.NativeApi.Log((int)level, Memory.NulTerminatedUtf8(owner.Name), Memory.NulTerminatedUtf8(text));
            Volatile.Read(ref LogWatch)?.Invoke(owner.Name, level, text);
        }

        private static IntPtr BodiesOf(uint classId, NativeObject.Body[] bodies)
        {
            if (bodies.Length == 0)
            {
                return IntPtr.Zero;
            }
            lock (lock_)
            {
                IntPtr array;
                if (classBodies_.TryGetValue(classId, out array))
                {
                    return array;
                }
                // Copied by the C library at every build; kept for the process, as the class is.
                array = Marshal.AllocHGlobal(IntPtr.Size * bodies.Length);
                for (int slot = 0; slot < bodies.Length; slot++)
                {
                    Marshal.WriteIntPtr(array, slot * IntPtr.Size,
                                        bodies[slot] == NativeObject.Body.Deferred ? DeferredSlotPointer(slot) : SlotPointer(slot));
                }
                classBodies_.Add(classId, array);
                return array;
            }
        }

        private static IntPtr SlotPointer(int slot)
        {
            while (slots_.Count <= slot)
            {
                int index = slots_.Count;
                BodyFn body = (user, self, args, length, sink) => EnterBody(index, user, args, length, sink);
                slots_.Add(body);
                slotPointers_.Add(Marshal.GetFunctionPointerForDelegate(body));
            }
            return slotPointers_[slot];
        }

        // A deferred body is handed the C library's answer where a body is handed its sink: the same pointer, in the
        // same place.
        private static IntPtr DeferredSlotPointer(int slot)
        {
            while (deferredSlots_.Count <= slot)
            {
                int index = deferredSlots_.Count;
                BodyFn body = (user, self, args, length, answer) => EnterDeferred(index, user, args, length, answer);
                deferredSlots_.Add(body);
                deferredSlotPointers_.Add(Marshal.GetFunctionPointerForDelegate(body));
            }
            return deferredSlotPointers_[slot];
        }

        // Sen asks preDrain and preCommit only of an object that wants them, so each is set only when overridden.
        internal static bool[] DrainHooksOf(Type type)
        {
            lock (lock_)
            {
                bool[]? found;
                if (!drainHooks_.TryGetValue(type, out found))
                {
                    found = new[] { Overrides(type, "PreDrain"), Overrides(type, "PreCommit") };
                    drainHooks_.Add(type, found);
                }
                return found;
            }
        }

        private static bool Overrides(Type type, string hook)
        {
            MethodInfo? method = type.GetMethod(hook, BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic,
                                               null, Type.EmptyTypes, null);
            return method != null && method.DeclaringType != typeof(NativeObject);
        }

        private static byte[] Copy(IntPtr bytes, UIntPtr length)
        {
            byte[] copy = new byte[(int)(ulong)length];
            if (copy.Length != 0)
            {
                Marshal.Copy(bytes, copy, 0, copy.Length);
            }
            return copy;
        }

        private static Status EnterBody(int slot, IntPtr user, IntPtr args, UIntPtr length, IntPtr sink)
        {
            NativeObject? target = TargetOf(user);
            if (target == null)
            {
                return Status.Internal;
            }
            IObjectHost owner = target.Owner;
            Component.Entered entered = owner.Enter();
            try
            {
                byte[] bytes = Copy(args, length);
                WireCursor cursor = new WireCursor(bytes, 0, bytes.Length);
                WireWriter writer = new WireWriter(16);
                if (!target.CallBody(slot, ref cursor, ref writer))
                {
                    return Status.Ok;
                }
                byte[] result = writer.ToArray();
                return owner.NativeApi.SinkWrite(sink, result, (UIntPtr)(ulong)result.Length);
            }
            catch (Exception failure)
            {
                // What the caller sees, as C++'s caller sees what().
                owner.NativeApi.SetLastError(Memory.NulTerminatedUtf8(failure.Message));
                return Status.Internal;
            }
            finally
            {
                Component.Leave(in entered);
            }
        }

        private static Status EnterDeferred(int slot, IntPtr user, IntPtr args, UIntPtr length, IntPtr answer)
        {
            NativeObject? target = TargetOf(user);
            if (target == null)
            {
                return Status.Internal;
            }
            IObjectHost owner = target.Owner;
            Component.Entered entered = owner.Enter();
            try
            {
                byte[] bytes = Copy(args, length);
                WireCursor cursor = new WireCursor(bytes, 0, bytes.Length);
                NativeObject.DeferredAnswer pending = target.CallDeferred(slot, ref cursor);
                WhenDone(target, answer, pending);
                return Status.Ok;
            }
            catch (Exception failure)
            {
                // A throw before the task exists answers the caller now, as a C++ body's throw does.
                owner.NativeApi.SetLastError(Memory.NulTerminatedUtf8(failure.Message));
                return Status.Internal;
            }
            finally
            {
                Component.Leave(in entered);
            }
        }

        // The answer is given on the component's thread: now when the task has ended, else when it ends, carried there
        // from any other thread. A hand-off made after the release at the stop is dropped, and the answer with it.
        private static void WhenDone(NativeObject target, IntPtr answer, NativeObject.DeferredAnswer pending)
        {
            if (pending.Task.IsCompleted)
            {
                Give(target, answer, pending);
                return;
            }
            pending.Task.ContinueWith(delegate
            {
                IObjectHost owner = target.Owner;
                if (Environment.CurrentManagedThreadId == owner.RunnerThread)
                {
                    Give(target, answer, pending);
                    return;
                }
                owner.HandToRunner(state => Give(target, answer, pending), null);
            }, CancellationToken.None, TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
        }

        private static void Give(NativeObject target, IntPtr answer, NativeObject.DeferredAnswer pending)
        {
            IntPtr native;
            if (!target.TryLive(out native))
            {
                return;  // released at the stop, after the C library failed what it held
            }
            NativeApi api = target.Owner.NativeApi;
            Status status;
            if (pending.Task.Status == TaskStatus.RanToCompletion)
            {
                byte[]? value = null;
                string? unwritable = null;
                try
                {
                    value = pending.Encode();
                }
                catch (Exception failure)
                {
                    unwritable = failure.Message;  // a value its writer refuses, as a body's that throws
                }
                status = value != null
                             ? api.DeferredComplete(native, answer, value, (UIntPtr)(ulong)value.Length)
                             : api.DeferredFail(native, answer, Memory.NulTerminatedUtf8(unwritable));
            }
            else
            {
                status = api.DeferredFail(native, answer, Memory.NulTerminatedUtf8(FailureOf(pending.Task)));
            }
            // Detached: the object left its source or its component stopped, which failed the answer already.
            // TypeMismatch: the C library failed the call with the reader's text, as for an ordinary body's value.
            if (status != Status.Ok && status != Status.Detached && status != Status.TypeMismatch)
            {
                LogLine(target.Owner, LogLevel.Error, "answering a deferred call of " + target.Name + " failed: " + api.LastError());
            }
        }

        // What the caller is told of a task that did not run to completion: its exception's message, as for a body's throw.
        private static string FailureOf(Task task)
        {
            if (task.IsCanceled)
            {
                return "the task answering the call was canceled";
            }
            AggregateException? failure = task.Exception;
            if (failure != null && failure.InnerExceptions.Count == 1)
            {
                return failure.InnerExceptions[0].Message;
            }
            return failure == null ? "the task answering the call failed" : failure.Message;
        }

        private static byte EnterAccepts(IntPtr user, IntPtr self, uint propertyId, IntPtr value, UIntPtr length)
        {
            NativeObject? target = TargetOf(user);
            if (target == null)
            {
                return 0;
            }
            IObjectHost owner = target.Owner;
            Component.Entered entered = owner.Enter();
            try
            {
                byte[] bytes = Copy(value, length);
                WireCursor cursor = new WireCursor(bytes, 0, bytes.Length);
                return target.CallAcceptsSet(propertyId, ref cursor) ? (byte)1 : (byte)0;
            }
            catch (Exception failure)
            {
                // Refused either way: thrown again at the owner's own stage, logged for a request.
                if (staging_)
                {
                    acceptsFailure_ = failure;
                }
                else
                {
                    LogLine(owner, LogLevel.Error,
                            target.Name + "'s checked hook threw, so the value was refused: " + failure.Message);
                }
                return 0;
            }
            finally
            {
                Component.Leave(in entered);
            }
        }

        private static void EnterRegistered(IntPtr user, IntPtr self)
        {
            Lifecycle(user, target =>
            {
                RootHost(target)?.Registered();
                target.CallRegistered(target.Owner.ContextForObjects);
            });
        }

        private static void EnterUpdate(IntPtr user, IntPtr self)
        {
            Lifecycle(user, target =>
            {
                // The host's cycle runs in its own object's update: the reads advance, the queue drains, then Update.
                RootHost(target)?.BeforeUpdate();
                target.CallUpdate(target.Owner.ContextForObjects);
            });
        }

        private static void EnterUnregistered(IntPtr user, IntPtr self)
        {
            Lifecycle(user, target =>
            {
                PipelineHost? host = RootHost(target);
                try
                {
                    host?.BeforeUnregistered();
                }
                finally
                {
                    target.CallUnregistered(target.Owner.ContextForObjects);
                }
            });
        }

        // The removal's last steps for the object a pipeline built, after the library's release; the phase is
        // "released" there, so a failure is the hook's answer and is not reported through the object's handle.
        private static Status EnterReleased(IntPtr user, IntPtr self)
        {
            NativeObject? target = TargetOf(user);
            PipelineHost? host = target == null ? null : RootHost(target);
            if (target == null || host == null)
            {
                return Status.Ok;
            }
            Component.Entered entered = host.Enter();
            Exception? failure;
            try
            {
                failure = host.Released();
            }
            catch (Exception thrown)
            {
                failure = thrown;
            }
            finally
            {
                Component.Leave(in entered);
            }
            if (failure == null)
            {
                return Status.Ok;
            }
            // Set after the host's release, which clears it on success, just before the answer.
            host.NativeApi.SetLastError(Memory.NulTerminatedUtf8(target.Name + ": " + Errors.TextOf(failure)));
            return Status.Internal;
        }

        // The pipeline's host of the object it built, or null for its own objects and a component's.
        private static PipelineHost? RootHost(NativeObject target)
        {
            PipelineHost? host = target.Owner as PipelineHost;
            return host != null && ReferenceEquals(host.Root, target) ? host : null;
        }

        private static void EnterPreDrain(IntPtr user, IntPtr self)
        {
            Lifecycle(user, target => target.CallPreDrain());
        }

        private static void EnterPreCommit(IntPtr user, IntPtr self)
        {
            Lifecycle(user, target => target.CallPreCommit());
        }

        // Sen took the object back inside its add. It leaves its bus once the callback returns, so one the author
        // lets go, there or before, goes at the next cycle, outside the call that delivers its refusal. The callback
        // is a handler: its throw is kept for the owner's next hook, as any handler's is.
        private static void EnterRefused(IntPtr user, IntPtr self, int reason, IntPtr detail)
        {
            string text = detail == IntPtr.Zero ? string.Empty : Memory.Utf8FromNulTerminated(detail);
            Lifecycle(user, target =>
            {
                try
                {
                    Give(target, (PublicationRefusalReason)reason, text);
                }
                catch (Exception failure)
                {
                    target.Owner.Core.KeepFailure(failure);
                }
                finally
                {
                    target.OnBus = false;
                    target.ReleaseIfLetGoLater();
                }
            });
        }

        // A hook has no answer, so its failure is the component's, reported as a failing hook of its own is.
        private static void Lifecycle(IntPtr user, Action<NativeObject> hook)
        {
            NativeObject? target = TargetOf(user);
            if (target == null)
            {
                return;
            }
            IObjectHost owner = target.Owner;
            Component.Entered entered = owner.Enter();
            try
            {
                hook(target);
            }
            catch (Exception failure)
            {
                owner.ReportFailure(target.NativeHandle, target.Name + ": " + Errors.TextOf(failure));
            }
            finally
            {
                Component.Leave(in entered);
            }
        }

        private static NativeObject? TargetOf(IntPtr user)
        {
            try
            {
                return Handles.Target(user) as NativeObject;
            }
            catch (InvalidOperationException)
            {
                return null;
            }
        }
    }

    /// <summary>One Source.Add: its callback, its objects, and whether Sen's refusal has been given.</summary>
    internal sealed class RefusalBatch
    {
        internal RefusalBatch(Action<PublicationRefusal>? onRefused, IReadOnlyList<NativeObject> objects)
        {
            OnRefused = onRefused;
            Objects = objects;
        }

        internal Action<PublicationRefusal>? OnRefused { get; }

        internal IReadOnlyList<NativeObject> Objects { get; }

        internal bool Given { get; set; }
    }
}
