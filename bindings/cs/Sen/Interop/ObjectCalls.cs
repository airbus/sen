// === ObjectCalls.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;
using System.Threading.Tasks;

namespace Sen.Interop
{
    /// <summary>
    /// What generated code reaches to call an object, request a property of it, or register for one of its
    /// events or changes. Every entry here is the component's runner's.
    /// </summary>
    internal static class ObjectCalls
    {
        internal static Task<TResult> Call<TResult>(NativeApi api, IntPtr obj, uint methodId, byte[]? args,
                                                    Sen.Deadline deadline, Func<byte[], TResult>? decode)
        {
            CallRecord<TResult> pending = new CallRecord<TResult>(decode);
            Post(api, pending, deadline, "calling method " + methodId, delegate(IntPtr bound, IntPtr user)
            {
                IntPtr call;
                Status status = api.ObjectCall(obj, methodId, args ?? Empty, Length(args), bound, Calls.Done,
                                                user, Calls.Free, out call);
                return new Posted(status, call);
            });
            return pending.Task;
        }

        /// <summary>A method that answers nothing. The task still completes, as every call's does.</summary>
        internal static Task Call(NativeApi api, IntPtr obj, uint methodId, byte[]? args, Sen.Deadline deadline)
        {
            return Call<bool>(api, obj, methodId, args, deadline, null);
        }

        internal static Task<RequestOutcome> Request(NativeApi api, IntPtr obj, uint propertyId, byte[]? value,
                                                     Sen.Deadline deadline)
        {
            RequestRecord pending = new RequestRecord();
            Post(api, pending, deadline, "requesting property " + propertyId, delegate(IntPtr bound, IntPtr user)
            {
                IntPtr call;
                Status status = api.ObjectRequest(obj, propertyId, value ?? Empty, Length(value), bound,
                                                   Calls.Done, user, Calls.Free, out call);
                return new Posted(status, call);
            });
            return pending.Task;
        }

        /// <summary>A request through an object that has gone, answered as the library answers a call on one.</summary>
        internal static Task<RequestOutcome> Gone(string why)
        {
            return Gone<RequestOutcome>(why);
        }

        /// <summary>A request or a call through an object that has gone.</summary>
        internal static Task<TResult> Gone<TResult>(string why)
        {
            // Over a settled call, so withholding it does nothing, as for any call that has its answer.
            TaskCompletionSource<TResult> source = new TaskCompletionSource<TResult>(SettledCall.Instance);
            source.SetException(new CallFailedException(CallFailureReason.ObjectGone, why));
            return source.Task;
        }

        // These two take the component where the entries above take the C library: a registration is a disposable
        // the author may forget, so it goes on its component's list, and every way to one passes its owner. A call
        // is a task and its record is Calls's own, so it is not on that list.
        internal static IDisposable OnEvent(IObjectHost owner, IntPtr obj, uint eventId, RawDelivery deliver)
        {
            NativeApi api = owner.NativeApi;
            return Register(owner, deliver, "registering for event " + eventId, delegate(IntPtr user)
            {
                IntPtr registration;
                Status status = api.ObjectOnEvent(obj, eventId, Registrations.Event, user, Registrations.Free,
                                                   out registration);
                return new Posted(status, registration);
            });
        }

        internal static IDisposable OnChanged(IObjectHost owner, IntPtr obj, uint propertyId, RawDelivery deliver)
        {
            NativeApi api = owner.NativeApi;
            return Register(owner, deliver, "registering for changes of property " + propertyId,
                            delegate(IntPtr user)
            {
                IntPtr registration;
                Status status = api.ObjectOnChanged(obj, propertyId, Registrations.Changed, user,
                                                     Registrations.Free, out registration);
                return new Posted(status, registration);
            });
        }

        private static readonly byte[] Empty = new byte[0];

        // What an entry answered: its status and the handle it made. A delegate with an `out` parameter
        // cannot be written as a lambda, and this is the shape that reads the same at both call sites.
        private struct Posted
        {
            internal readonly Status Status;
            internal readonly IntPtr Handle;

            internal Posted(Status status, IntPtr handle)
            {
                Status = status;
                Handle = handle;
            }
        }

        private delegate Posted Posting(IntPtr deadline, IntPtr user);

        private delegate Posted Registering(IntPtr user);

        private static UIntPtr Length(byte[]? bytes)
        {
            return (UIntPtr)(ulong)(bytes == null ? 0 : bytes.Length);
        }

        private static void Post(NativeApi api, CallRecord pending, Sen.Deadline deadline, string what, Posting post)
        {
            pending.NativeApi = api;
            pending.Owner = Component.CurrentHost;
            IntPtr bound = AllocDeadline(deadline);
            IntPtr user = Handles.Hold(pending);
            // Ours until an entry exists to own it. A throw out of the entry leaves nothing downstream
            // that will ever free this hold.
            bool ours = true;
            try
            {
                Posted posted = post(bound, user);
                if (posted.Status != Status.Ok)
                {
                    // No entry was made, so the C library will never run the free callback for this hold.
                    Handles.Release(user);
                    ours = false;
                    throw Refusal(api, posted.Status, what);
                }
                // Safe to publish after the entry exists: every path here is the runner's, and a completion is
                // delivered on the runner inside its drain or at its sweep, never inside this call.
                pending.Handle = posted.Handle;
                ours = false;
            }
            finally
            {
                if (ours)
                {
                    Handles.Release(user);
                }
                FreeDeadline(bound);
            }
        }

        private static IDisposable Register(IObjectHost owner, RawDelivery deliver, string what,
                                            Registering register)
        {
            NativeApi api = owner.NativeApi;
            RegistrationRecord record = new RegistrationRecord { Owner = owner, Deliver = deliver };
            IntPtr user = Handles.Hold(record);
            bool ours = true;
            try
            {
                Posted posted = register(user);
                if (posted.Status != Status.Ok)
                {
                    Handles.Release(user);
                    ours = false;
                    throw Refusal(api, posted.Status, what);
                }
                record.Handle = posted.Handle;
                ours = false;
                Registration registration = new Registration(record, owner, api);
                owner.Track(registration);
                return registration;
            }
            finally
            {
                if (ours)
                {
                    Handles.Release(user);
                }
            }
        }

        // A value its type refuses, a quantity outside its range: Sen's text unchanged, as a stage's.
        private static Exception Refusal(NativeApi api, Status status, string what)
        {
            return Errors.For(api, status, status == Status.Refused ? null : what);
        }

        // Sen's own bound goes to the C library as a null pointer: that is how a binding asks for it, and a number
        // chosen here would be a bound Sen never chose.
        private static IntPtr AllocDeadline(Sen.Deadline deadline)
        {
            if (deadline.IsDefault)
            {
                return IntPtr.Zero;
            }
            Interop.Deadline wire = new Interop.Deadline
            {
                Size = (uint)Marshal.SizeOf(typeof(Interop.Deadline)),
                Reserved0 = 0U,
                TimeoutNs = deadline.Nanoseconds
            };
            IntPtr block = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(Interop.Deadline)));
            Marshal.StructureToPtr(wire, block, false);
            return block;
        }

        private static void FreeDeadline(IntPtr block)
        {
            if (block != IntPtr.Zero)
            {
                Marshal.FreeHGlobal(block);
            }
        }
    }
}
