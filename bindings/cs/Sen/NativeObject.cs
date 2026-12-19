// === NativeObject.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.ComponentModel;
using System.Threading;
using System.Threading.Tasks;
using Sen.Impl;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// A Sen object this process publishes, as C++'s sen::NativeObject is: the root of every generated Base. Built in a
    /// hook of its component, on that component's thread, and published with <see cref="Source.Add(NativeObject)"/>;
    /// or built by an export's factory for a pipeline's YAML objects entry, which publishes it.
    /// <see cref="Dispose()"/> lets it go, as dropping C++'s shared_ptr does.
    /// </summary>
    public abstract class NativeObject : IDisposable, IReleasedAtStop
    {
        private readonly IObjectHost owner_;
        private IntPtr native_;
        private int letGo_;
        private bool published_;
        private bool released_;

        /// <summary>
        /// For generated code: builds the object Sen hosts for this one. Only a generated Base calls it.
        /// </summary>
        /// <param name="construction">What the generated Base's call to <c>Build</c> answered.</param>
        /// <exception cref="ArgumentException">
        /// <paramref name="construction"/> was not made by <c>Build</c>.
        /// </exception>
        /// <exception cref="DllNotFoundException">The class's glue library is not found.</exception>
        /// <exception cref="SenException">
        /// State when built outside its component's hooks and an export's factory, before the component runs, or once
        /// its stop has begun, and when the running kernel lacks the class's package; Refused when Sen refuses the
        /// class or a value.
        /// </exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected NativeObject(Construction construction)
        {
            if (construction.Name == null)
            {
                throw new ArgumentException("an object is built through its class's generated Base", nameof(construction));
            }
            // Inside a host's hook the object is that host's: a component's, or a pipeline object's own object, which
            // shares its parent's host. Outside every hook it is the one an export's factory builds for a pipeline.
            IObjectHost? owner = Component.CurrentHost;
            Exports.Pending? pending = owner == null ? Exports.Current : null;
            Name = construction.Name;
            if (owner != null)
            {
                // The class's glue is recorded on first use where the kernel holds its types; a class it lacks is
                // refused.
                if (construction.Package != null)
                {
                    Glue.Link(owner.NativeApi, construction.Package);
                }
                native_ = OwnedHooks.Build(owner, this, construction);
                owner_ = owner;
            }
            else if (pending != null)
            {
                // An export's factory, which a pipeline calls for its YAML objects entry: the pipeline owns the object.
                PipelineHost host = new PipelineHost(pending.NativeApi, construction.Name);
                native_ = OwnedHooks.BuildExported(host, this, construction);
                IntPtr hostHandle;
                Errors.Check(host.NativeApi, host.NativeApi.OwnedHost(native_, out hostHandle), "taking the host of " + Name);
                host.Core.Native = hostHandle;
                host.Root = this;
                pending.Built = this;
                owner_ = host;
            }
            else
            {
                throw new SenException(SenErrorKind.State,
                                       "an object is built inside one of its component's hooks, on its thread");
            }
            if (pending == null)
            {
                owner_.Track(this);  // one a pipeline built is the pipeline's to let go, so only others are tracked
            }
            uint id;
            Errors.Check(owner_.NativeApi, owner_.NativeApi.ObjectIdOf(native_, out id), "reading the id of " + Name);
            Id = new ObjectId(id);
        }

        /// <summary>
        /// For generated code: the kind of a method's body. <c>Build</c> takes one per method in Sen's order: parents'
        /// first, local methods left out.
        /// </summary>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected internal enum Body
        {
            /// <summary>Answers nothing.</summary>
            Void,

            /// <summary>Answers a value, written by the body.</summary>
            Returns,

            /// <summary>Deferred: answered when the task its body returns ends.</summary>
            Deferred
        }

        /// <summary>
        /// For generated code: writes a deferred method's value, as the generated Base's answer writer does.
        /// </summary>
        /// <typeparam name="T">The method's return type.</typeparam>
        /// <param name="wire">The writer the value goes to.</param>
        /// <param name="value">The value the body's task answered.</param>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected delegate void AnswerWriter<T>(ref WireWriter wire, T value);

        /// <summary>The object's name, as Sen knows it.</summary>
        public string Name { get; }

        /// <summary>The object's id, as C++'s getId(): what a consumer's object reports for it.</summary>
        public ObjectId Id { get; }

        /// <summary>When the object last committed, as C++'s getLastCommitTime(); on the component's thread.</summary>
        /// <exception cref="ObjectDisposedException">
        /// The object is released: disposed and off its bus, or its component has stopped.
        /// </exception>
        /// <exception cref="WrongThreadException">Read off the component's thread.</exception>
        public TimeStamp LastCommitTime
        {
            get
            {
                long ns;
                Errors.Check(owner_.NativeApi, owner_.NativeApi.ObjectLastCommit(Live(), out ns),
                                 "reading the last commit of " + Name);
                return new TimeStamp(ns);
            }
        }

        internal IObjectHost Owner
        {
            get { return owner_; }
        }

        internal IntPtr NativeHandle
        {
            get { return native_; }
        }

        /// <summary>
        /// Whether a pipeline built this object from its YAML entry, so it is the pipeline's to publish and let go. Its
        /// own objects are not: they share its host and are published and disposed by their author.
        /// </summary>
        internal bool BuiltByAPipeline
        {
            get
            {
                PipelineHost? host = owner_ as PipelineHost;
                return host != null && ReferenceEquals(host.Root, this);
            }
        }

        /// <summary>The object has left: a late read answers that it was disposed, and reaches no freed memory.</summary>
        internal void MarkDead()
        {
            released_ = true;
        }

        /// <summary>The add this object was last published by, whose refusal Sen may still give.</summary>
        internal RefusalBatch? Batch { get; set; }

        /// <summary>Whether the author has let it go: it takes no new add.</summary>
        internal bool LetGo
        {
            get { return Volatile.Read(ref letGo_) != 0; }
        }

        /// <summary>
        /// Lets the object go, from any thread. Off its bus it goes on the component's thread, at once there or at
        /// the next cycle from elsewhere; a published one keeps working until it is removed or its component stops.
        /// An object a pipeline built from YAML is the pipeline's, and stays. The first call runs
        /// <see cref="Dispose(bool)"/>; later calls do nothing.
        /// </summary>
        public void Dispose()
        {
            if (Interlocked.Exchange(ref letGo_, 1) != 0)
            {
                return;
            }
            Dispose(true);
            GC.SuppressFinalize(this);
        }

        /// <summary>
        /// Releases what a derived class holds of its own: override it, release that state when
        /// <paramref name="disposing"/> is true, then call the base, which lets the object go. It runs once, on
        /// whichever thread disposes.
        /// </summary>
        /// <param name="disposing">
        /// True when called from <see cref="Dispose()"/>; false from a derived class's finalizer, where the base does
        /// nothing.
        /// </param>
        /// <remarks>
        /// A published object keeps running its hooks after it, until it is removed or its component stops, so release
        /// what the hooks use in <see cref="Unregistered"/>.
        /// </remarks>
        protected virtual void Dispose(bool disposing)
        {
            if (!disposing || BuiltByAPipeline)
            {
                return;  // the pipeline's to let go
            }
            if (Environment.CurrentManagedThreadId == owner_.RunnerThread)
            {
                ReleaseIfLetGo();
                return;
            }
            // Only the component's thread reaches the C library, so the release at the stop and this cannot both
            // release it.
            ReleaseIfLetGoLater();
        }

        /// <summary>Whether the object is on its bus, as its add and remove leave it; on the component's thread.</summary>
        internal bool OnBus
        {
            get { return published_; }
            set { published_ = value; }
        }

        // By the release at the stop, the C library has detached the handle, which it releases from any thread.
        void IReleasedAtStop.ReleaseAtStop()
        {
            if (!released_)
            {
                released_ = true;
                owner_.NativeApi.OwnedRelease(native_);
                native_ = IntPtr.Zero;
            }
        }

        /// <summary>Releases it if the author let it go and it is off its bus; on the component's thread.</summary>
        internal void ReleaseIfLetGo()
        {
            if (released_ || published_ || Volatile.Read(ref letGo_) == 0)
            {
                return;
            }
            Status status = owner_.NativeApi.OwnedRelease(native_);
            if (status == Status.State)
            {
                // Inside a checked hook, where the C library releases nothing while Sen's setter runs.
                ReleaseIfLetGoLater();
                return;
            }
            if (status != Status.Ok)
            {
                Volatile.Write(ref letGo_, 0);
                throw Errors.For(owner_.NativeApi, status, "releasing " + Name);
            }
            released_ = true;
            native_ = IntPtr.Zero;
            owner_.Untrack(this);
        }

        /// <summary>The same at the component's next cycle, from another thread or a hook that may not release.</summary>
        internal void ReleaseIfLetGoLater()
        {
            owner_.HandToRunner(state => ((NativeObject)state!).ReleaseIfLetGo(), this);
        }

        /// <summary>For generated code: what a generated Base hands the constructor.</summary>
        /// <param name="classId">The class's id, as its generated code holds it.</param>
        /// <param name="name">The object's name; not null.</param>
        /// <param name="constructorValues">
        /// The static properties' bare encodings, parents' first; null for none.
        /// </param>
        /// <param name="bodies">The kind of each method's body, in <see cref="Body"/>'s order; null for none.</param>
        /// <returns>The construction the generated Base passes to the constructor.</returns>
        /// <exception cref="ArgumentNullException"><paramref name="name"/> is null.</exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected static Construction Build(uint classId, string name, byte[]? constructorValues, Body[]? bodies)
        {
            return Build(null, classId, name, constructorValues, bodies);
        }

        /// <summary>
        /// For generated code: as <see cref="Build(uint, string, byte[], Body[])"/>, with the class's package, linked
        /// when the object is built if this process has not linked it yet.
        /// </summary>
        /// <param name="package">The class's generated package; null links nothing.</param>
        /// <param name="classId">The class's id, as its generated code holds it.</param>
        /// <param name="name">The object's name; not null.</param>
        /// <param name="constructorValues">
        /// The static properties' bare encodings, parents' first; null for none.
        /// </param>
        /// <param name="bodies">The kind of each method's body, in <see cref="Body"/>'s order; null for none.</param>
        /// <returns>The construction the generated Base passes to the constructor.</returns>
        /// <exception cref="ArgumentNullException"><paramref name="name"/> is null.</exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected static Construction Build(ModelPackage? package, uint classId, string name, byte[]? constructorValues,
                                            Body[]? bodies)
        {
            if (name == null)
            {
                throw new ArgumentNullException(nameof(name));
            }
            return new Construction(package, classId, name, constructorValues ?? new byte[0], bodies ?? new Body[0]);
        }

        /// <summary>
        /// For generated code: stages a property's next value from its bare encoding, through the class's setter, so
        /// its checked hook applies; an exception that hook throws is thrown again here.
        /// </summary>
        /// <param name="propertyId">The property's id.</param>
        /// <param name="value">The value's bare encoding.</param>
        /// <exception cref="ObjectDisposedException">The object is released.</exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// Refused when Sen refuses the value or the property; State inside a checked hook, or for a read-only static
        /// property once the object is published.
        /// </exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected void Stage(uint propertyId, byte[] value)
        {
            OwnedHooks.Stage(this, Live(), propertyId, value);
        }

        /// <summary>
        /// For generated code: raises an event from its arguments' bare encodings, dispatched at the commit or as
        /// <see cref="Emit.Now"/>.
        /// </summary>
        /// <param name="eventId">The event's id.</param>
        /// <param name="args">The arguments' bare encodings, in declaration order.</param>
        /// <param name="mode">When the event is dispatched.</param>
        /// <exception cref="ObjectDisposedException">The object is released.</exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">
        /// State while the object is not published; Detached once it is removed; Refused for a value its type refuses.
        /// </exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected void Raise(uint eventId, byte[] args, Emit mode)
        {
            OwnedHooks.Raise(this, Live(), eventId, args, mode);
        }

        /// <summary>
        /// For generated code: a property's next value as its bare encoding: what was staged this cycle, else the
        /// current one.
        /// </summary>
        /// <param name="propertyId">The property's id.</param>
        /// <returns>A new array holding the value's bare encoding.</returns>
        /// <exception cref="ObjectDisposedException">The object is released.</exception>
        /// <exception cref="WrongThreadException">Called off the component's thread.</exception>
        /// <exception cref="SenException">Refused for an id the class does not declare.</exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected byte[] Staged(uint propertyId)
        {
            return OwnedHooks.Staged(this, Live(), propertyId);
        }

        /// <summary>
        /// A property's current value as its bare encoding, what the last commit published, whatever was staged since:
        /// the runtime's own read, for what extrapolates the published value. An author's property reads the next one.
        /// </summary>
        internal byte[] Current(uint propertyId)
        {
            return OwnedHooks.Current(this, Live(), propertyId);
        }

        /// <summary>
        /// The current value into the caller's buffer for Sen.Util, which reads it every cycle. The C library's status
        /// is answered and not thrown: BufferTooSmall with the length needed.
        /// </summary>
        internal Status ReadCurrent(uint propertyId, byte[] buffer, out int length)
        {
            return OwnedHooks.ReadInto(this, Live(), propertyId, true, buffer, out length);
        }

        /// <summary>
        /// The next value, as Staged reads it, into the caller's buffer, answering the library's status.
        /// </summary>
        internal Status ReadStaged(uint propertyId, byte[] buffer, out int length)
        {
            return OwnedHooks.ReadInto(this, Live(), propertyId, false, buffer, out length);
        }

        /// <summary>Stages the first length bytes of value, as Stage does: Sen's refusal throws SenException, Refused.</summary>
        internal void StageBytes(uint propertyId, byte[] value, int length)
        {
            OwnedHooks.Stage(this, Live(), propertyId, value, length);
        }

        /// <summary>For generated code: runs a method's body for its slot. The generated Base overrides it.</summary>
        /// <param name="slot">The method's slot, in <see cref="Body"/>'s order.</param>
        /// <param name="args">The arguments' bare encodings, in declaration order.</param>
        /// <param name="result">Where the body writes its value.</param>
        /// <returns>True when the method answers a value, written to <paramref name="result"/>.</returns>
        /// <exception cref="InvalidOperationException">The class has no body in that slot.</exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected virtual bool InvokeBody(int slot, ref WireCursor args, ref WireWriter result)
        {
            throw new InvalidOperationException(GetType().Name + " has no body in slot " + slot);
        }

        /// <summary>
        /// For generated code: runs a deferred method's body for its slot, which answers through the task it returns.
        /// The generated Base overrides it.
        /// </summary>
        /// <param name="slot">The method's slot, in <see cref="Body"/>'s order.</param>
        /// <param name="args">The arguments' bare encodings, in declaration order.</param>
        /// <returns>The answer that <c>Answer</c> made from the body's task.</returns>
        /// <exception cref="InvalidOperationException">The class has no deferred body in that slot.</exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected virtual DeferredAnswer InvokeDeferred(int slot, ref WireCursor args)
        {
            throw new InvalidOperationException(GetType().Name + " has no deferred body in slot " + slot);
        }

        /// <summary>
        /// For generated code: the answer of a deferred method that returns a value, written once its task has run.
        /// </summary>
        /// <typeparam name="T">The method's return type.</typeparam>
        /// <param name="task">The task the body returned.</param>
        /// <param name="write">Writes the task's value.</param>
        /// <returns>The answer <see cref="InvokeDeferred"/> returns.</returns>
        /// <exception cref="InvalidOperationException">
        /// <paramref name="task"/> is null: the body returned no task.
        /// </exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected static DeferredAnswer Answer<T>(Task<T> task, AnswerWriter<T> write)
        {
            if (task == null)
            {
                throw new InvalidOperationException("a deferred method's body returned no task");
            }
            return new DeferredAnswer(task, delegate
            {
                WireWriter wire = new WireWriter(16);
                write(ref wire, task.Result);
                return wire.ToArray();
            });
        }

        /// <summary>For generated code: the answer of a deferred method that answers nothing.</summary>
        /// <param name="task">The task the body returned.</param>
        /// <returns>The answer <see cref="InvokeDeferred"/> returns.</returns>
        /// <exception cref="InvalidOperationException">
        /// <paramref name="task"/> is null: the body returned no task.
        /// </exception>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected static DeferredAnswer Answer(Task task)
        {
            if (task == null)
            {
                throw new InvalidOperationException("a deferred method's body returned no task");
            }
            return new DeferredAnswer(task, delegate { return new byte[0]; });
        }

        /// <summary>
        /// For generated code: the checked hook of every checked property, by id; the generated Base answers for its
        /// own.
        /// </summary>
        /// <param name="propertyId">The property's id.</param>
        /// <param name="value">The value's bare encoding.</param>
        /// <returns>True to accept the value. The base accepts every value.</returns>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected virtual bool AcceptsSet(uint propertyId, ref WireCursor value)
        {
            return true;
        }

        /// <summary>
        /// Called inside the add, on the component's thread, as C++'s registered(api); a throw fails the component.
        /// </summary>
        /// <param name="context">The run context of the object's component.</param>
        protected virtual void Registered(RunContext context)
        {
        }

        /// <summary>
        /// Called every cycle while published, on the component's thread, as C++'s update(api); a throw fails the
        /// component.
        /// </summary>
        /// <param name="context">The run context of the object's component.</param>
        protected virtual void Update(RunContext context)
        {
        }

        /// <summary>
        /// Called inside the remove, or at the stop while published, as C++'s unregistered(api); a throw fails the
        /// component.
        /// </summary>
        /// <param name="context">The run context of the object's component.</param>
        protected virtual void Unregistered(RunContext context)
        {
        }

        /// <summary>
        /// Called before each drain, only when overridden, as C++'s preDrain(); a throw fails the component.
        /// </summary>
        protected virtual void PreDrain()
        {
        }

        /// <summary>
        /// Called before each commit, only when overridden, as C++'s preCommit(); a throw fails the component.
        /// </summary>
        protected virtual void PreCommit()
        {
        }

        // The runtime's way to the hooks, which stay protected so an override reads the same in every assembly.
        internal bool CallBody(int slot, ref WireCursor args, ref WireWriter result)
        {
            return InvokeBody(slot, ref args, ref result);
        }

        internal DeferredAnswer CallDeferred(int slot, ref WireCursor args)
        {
            return InvokeDeferred(slot, ref args);
        }

        /// <summary>The pipeline that built it let it go: the handle is detached, and the C library frees it.</summary>
        internal void Severed()
        {
            Volatile.Write(ref released_, true);
        }

        internal bool TryLive(out IntPtr native)
        {
            native = native_;
            return !released_;
        }

        internal bool CallAcceptsSet(uint propertyId, ref WireCursor value)
        {
            return AcceptsSet(propertyId, ref value);
        }

        internal void CallRegistered(RunContext context)
        {
            Registered(context);
        }

        internal void CallUpdate(RunContext context)
        {
            Update(context);
        }

        internal void CallUnregistered(RunContext context)
        {
            Unregistered(context);
        }

        internal void CallPreDrain()
        {
            PreDrain();
        }

        internal void CallPreCommit()
        {
            PreCommit();
        }

        private IntPtr Live()
        {
            if (released_)
            {
                throw new ObjectDisposedException(Name);
            }
            return native_;
        }

        /// <summary>
        /// For generated code: what a deferred method's body answers with: its task, and how the task's value is
        /// written.
        /// </summary>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected internal sealed class DeferredAnswer
        {
            internal DeferredAnswer(Task task, Func<byte[]> encode)
            {
                Task = task;
                Encode = encode;
            }

            internal Task Task { get; }

            /// <summary>The value's bare encoding, read once the task has run to completion.</summary>
            internal Func<byte[]> Encode { get; }
        }

        /// <summary>For generated code: what a generated Base hands the constructor, made by <c>Build</c>.</summary>
        [EditorBrowsable(EditorBrowsableState.Never)]
        protected internal readonly struct Construction
        {
            internal Construction(ModelPackage? package, uint classId, string name, byte[] values, Body[] bodies)
            {
                Package = package;
                ClassId = classId;
                Name = name;
                Values = values;
                Bodies = bodies;
            }

            internal ModelPackage? Package { get; }

            internal uint ClassId { get; }

            internal string Name { get; }

            internal byte[] Values { get; }

            internal Body[] Bodies { get; }
        }
    }
}
