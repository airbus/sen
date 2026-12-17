// === Calls.cs ========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;

namespace Sen.Interop
{
    // sen_call_outcome, value for value.
    internal enum CallOutcome
    {
        Unknown = 0,
        Ok = 1,
        BodyThrew = 2,
        Refused = 3,
        ObjectGone = 4,
        ConnectionLost = 7,
        Deadline = 9,
        CallerStopped = 11
    }

    /// <summary>
    /// One call in flight. The C library holds the only table of pending calls; this is what its entry carries
    /// back, and the task's own state is what reaches it, so the runtime keeps no map.
    /// </summary>
    internal abstract class CallRecord
    {
        /// <summary>The C library's handle for this call, held until the task settles.</summary>
        internal IntPtr Handle;

        // Set by ObjectCalls.Post before Handle, so a record that has a handle has its library.
        internal NativeApi? NativeApi;

        /// <summary>The component whose code made the call, which its completion is entered into; null outside one.</summary>
        internal IObjectHost? Owner;

        internal abstract void Settle(CallOutcome outcome, byte[] payload, string message);

        /// <summary>Completes the task as failed and lets the call handle go: every call's task completes.</summary>
        internal abstract void Fail(Exception error);

        /// <summary>Sen runs the work to its answer; only the completion is dropped.</summary>
        internal void Withhold()
        {
            if (Handle == IntPtr.Zero)
            {
                return;
            }
            NativeApi api = NativeApi!;
            Errors.Check(api, api.CallWithholdCompletion(Handle), "withholding a call");
            // The library retires the entry without calling on_done, so this is where the task completes or it never
            // does. RunContext calls this on the runner of the host that made the call, so no completion races it.
            Cancel();
        }

        /// <summary>Completes the task as canceled and lets the call handle go.</summary>
        protected abstract void Cancel();

        internal static Exception FailureFor(CallOutcome outcome, string message)
        {
            switch (outcome)
            {
                case CallOutcome.BodyThrew:
                    return new CallFailedException(CallFailureReason.BodyThrew, message);
                case CallOutcome.ObjectGone:
                    return new CallFailedException(CallFailureReason.ObjectGone, message);
                case CallOutcome.ConnectionLost:
                    return new CallFailedException(CallFailureReason.ConnectionLost, message);
                case CallOutcome.Deadline:
                    return new CallFailedException(CallFailureReason.Deadline, message);
                case CallOutcome.CallerStopped:
                    return new CallFailedException(CallFailureReason.CallerStopped, message);
                default:
                    // Unknown, and Refused, which ends a request and never a method call, have no reason: picking one
                    // would invent a cause.
                    return new SenException(SenErrorKind.Internal,
                                            "the library ended a call with outcome " + (int)outcome
                                            + ", which a method call does not have: " + message);
            }
        }

        // The caller's owner of the call handle, dropped once the task has settled. The completion's owner is
        // the C library's, which drops its own.
        protected void LetHandleGo()
        {
            IntPtr handle = Interlocked.Exchange(ref Handle, IntPtr.Zero);
            if (handle != IntPtr.Zero)
            {
                NativeApi!.CallRelease(handle);
            }
        }
    }

    internal sealed class CallRecord<TResult> : CallRecord
    {
        private readonly TaskCompletionSource<TResult> source_;
        private readonly Func<byte[], TResult>? decode_;

        internal CallRecord(Func<byte[], TResult>? decode)
        {
            decode_ = decode;
            // The record is the task's state, which is how Withhold finds its call without a table.
            source_ = new TaskCompletionSource<TResult>(this);
        }

        internal Task<TResult> Task
        {
            get { return source_.Task; }
        }

        protected override void Cancel()
        {
            try
            {
                source_.TrySetCanceled();
            }
            finally
            {
                LetHandleGo();
            }
        }

        internal override void Fail(Exception error)
        {
            try
            {
                source_.TrySetException(error);
            }
            finally
            {
                LetHandleGo();
            }
        }

        internal override void Settle(CallOutcome outcome, byte[] payload, string message)
        {
            try
            {
                switch (outcome)
                {
                    case CallOutcome.Ok:
                        // No decoder answers the default value; generated code passes none only for a method that
                        // answers nothing.
                        source_.TrySetResult(decode_ == null ? default(TResult)! : decode_(payload));
                        break;
                    default:
                        source_.TrySetException(FailureFor(outcome, message));
                        break;
                }
            }
            catch (Exception e)
            {
                source_.TrySetException(e);
            }
            finally
            {
                LetHandleGo();
            }
        }

    }

    /// <summary>
    /// A request in flight. A refusal is the answer's value here, so only a failure of the call itself
    /// becomes an exception.
    /// </summary>
    internal sealed class RequestRecord : CallRecord
    {
        private readonly TaskCompletionSource<RequestOutcome> source_;

        internal RequestRecord()
        {
            source_ = new TaskCompletionSource<RequestOutcome>(this);
        }

        internal Task<RequestOutcome> Task
        {
            get { return source_.Task; }
        }

        protected override void Cancel()
        {
            try
            {
                source_.TrySetCanceled();
            }
            finally
            {
                LetHandleGo();
            }
        }

        internal override void Fail(Exception error)
        {
            try
            {
                source_.TrySetException(error);
            }
            finally
            {
                LetHandleGo();
            }
        }

        internal override void Settle(CallOutcome outcome, byte[] payload, string message)
        {
            try
            {
                switch (outcome)
                {
                    case CallOutcome.Ok:
                        source_.TrySetResult(RequestOutcome.Staged());
                        break;
                    case CallOutcome.Refused:
                        source_.TrySetResult(RequestOutcome.Declined(message));
                        break;
                    default:
                        source_.TrySetException(FailureFor(outcome, message));
                        break;
                }
            }
            catch (Exception e)
            {
                source_.TrySetException(e);
            }
            finally
            {
                LetHandleGo();
            }
        }
    }

    /// <summary>The state of a task settled where it was made, a call through a gone handle: nothing is left to withhold.</summary>
    internal sealed class SettledCall : CallRecord
    {
        internal static readonly SettledCall Instance = new SettledCall();

        internal override void Settle(CallOutcome outcome, byte[] payload, string message)
        {
        }

        internal override void Fail(Exception error)
        {
        }

        protected override void Cancel()
        {
        }
    }

    // The library calls these for as long as an entry is pending, so the delegates are static fields, for the reason
    // Hooks gives.
    internal static class Calls
    {
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        internal delegate void DoneFn(IntPtr user, IntPtr call, int outcome, IntPtr result, UIntPtr resultLen,
                                      IntPtr message);

        private static readonly DoneFn done_ = Completed;
        private static readonly Hooks.FreeFn free_ = LetGo;

        internal static readonly IntPtr Done = Marshal.GetFunctionPointerForDelegate(done_);
        internal static readonly IntPtr Free = Marshal.GetFunctionPointerForDelegate(free_);

        private static void Completed(IntPtr user, IntPtr call, int outcome, IntPtr result, UIntPtr resultLen,
                                      IntPtr message)
        {
            // A throw here would go into C, so a record reached is failed with whatever was raised, decoding included.
            // Settling runs the author's continuation, so it is entered as the caller's hooks are: the library then
            // refuses the kernel's blocking entries, and a Dispose from a continuation at the join cannot release the
            // kernel under that join.
            CallRecord? pending = null;
            IObjectHost? owner = null;
            Component.Entered entered = default(Component.Entered);
            bool wasInAHook = false;
            bool inside = false;
            try
            {
                pending = Handles.Target(user) as CallRecord;
                owner = pending?.Owner;
                if (owner != null)
                {
                    entered = owner.EnterDrain();
                }
                else
                {
                    wasInAHook = HookThread.Enter();
                }
                inside = true;
                if (pending == null)
                {
                    return;
                }
                pending.Settle((CallOutcome)outcome, Memory.Bytes(result, resultLen), Memory.Utf8FromNulTerminated(message));
            }
            catch (Exception e)
            {
                if (pending != null)
                {
                    try
                    {
                        pending.Fail(e);
                    }
                    catch (Exception)
                    {
                    }
                }
            }
            finally
            {
                if (inside && owner != null)
                {
                    Component.Leave(in entered);
                }
                else if (inside)
                {
                    HookThread.Leave(wasInAHook);
                }
            }
        }

        private static void LetGo(IntPtr user)
        {
            try
            {
                Handles.Release(user);
            }
            catch (Exception)
            {
            }
        }
    }
}
