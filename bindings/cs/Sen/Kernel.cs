// === Kernel.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
#if NET6_0_OR_GREATER
using System.Runtime.InteropServices;
#endif
using System.Threading;
using System.Threading.Tasks;
using Sen.Interop;

namespace Sen
{
    /// <summary>
    /// A running Sen kernel. One at a time in a process: disposing this one frees the slot for the next, which
    /// is what an editor's play mode meets. A kernel whose start threw is still yours to dispose.
    /// </summary>
    /// <remarks>
    /// RequestStop, Join and Stopped may be used from any thread at once; Start and Dispose must not run at the same
    /// time. Sen's C library and the models' glue libraries stay loaded until the process ends.
    /// </remarks>
    public sealed class Kernel : IDisposable
    {
        private readonly NativeApi api_;
        private readonly List<Component> components_;
        // Continuations go to the thread pool, so the code after an await on Stopped never runs on the waiting thread.
        private readonly TaskCompletionSource<int> stopped_ =
            new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
        private IntPtr kernel_;
        private Thread? waiter_;
        // Set before the library's start, so a Join on another thread during it waits for the one join there is.
        private int startBegun_;
        private int disposing_;
        private volatile bool joinFailed_;
        private bool joined_;
        private bool disposed_;

        private Kernel(NativeApi api, IntPtr kernel, List<Component> components)
        {
            api_ = api;
            kernel_ = kernel;
            components_ = components;
        }

        /// <summary>Takes the kernel the configuration describes, consuming the configuration.</summary>
        /// <param name="config">The configuration, with its C# components added; not null.</param>
        /// <returns>The kernel, not started yet.</returns>
        /// <exception cref="ArgumentNullException"><paramref name="config"/> is null.</exception>
        /// <exception cref="ObjectDisposedException"><paramref name="config"/> is disposed.</exception>
        /// <exception cref="SenException">
        /// State: <paramref name="config"/> was made into a kernel before, or another kernel of this process has not
        /// been disposed. In the second case the configuration and its components are used up all the same.
        /// </exception>
        public static Kernel Create(KernelConfig config)
        {
            if (config == null)
            {
                throw new ArgumentNullException(nameof(config));
            }
            NativeApi api = NativeApi.Get();
            List<Component> components;
            IntPtr handle = config.Consume(out components);
            IntPtr kernel;
            Status status = api.KernelTakeNew(handle, out kernel);
            if (status != Status.Ok)
            {
                // The configuration is consumed on this path too, so the components it handed over are
                // this call's to give back; nobody else holds them.
                KernelConfig.ReleaseComponents(components);
                throw Errors.For(api, status, "taking the kernel");
            }
            // Each component learns its kernel here, which is what lets one ask for the stop from inside a hook,
            // its start-up hooks included, as a C++ component asks its own api.
            foreach (Component component in components)
            {
                component.AttachedToKernel(kernel);
            }
            return new Kernel(api, kernel, components);
        }

        /// <summary>
        /// Ends with the exit code once the kernel has stopped: the code of the first stop asked, by RequestStop or
        /// by a C# component's failure, which asks 1. A C++ component's own stop goes to Sen directly, and gives the
        /// code if it reaches Sen first. A failed start ends it with 1 whatever came first. It does not end before
        /// Start; disposing a kernel that never started cancels it.
        /// </summary>
        public Task<int> Stopped
        {
            get { return stopped_.Task; }
        }

        /// <summary>
        /// Brings every component up, and returns once each C# component's OnRunStarting has returned.
        /// </summary>
        /// <exception cref="ObjectDisposedException">The kernel is disposed.</exception>
        /// <exception cref="WrongThreadException">Called from a component's thread.</exception>
        /// <exception cref="SenException">
        /// Internal: a component failed to start, and the message is Sen's. When a C# component's OnPreload, OnLoad or
        /// OnInit threw, its exception is the InnerException. State: the kernel was started before.
        /// </exception>
        public void Start()
        {
            ThrowIfDisposed();
            bool first = Interlocked.Exchange(ref startBegun_, 1) == 0;
            Status status = api_.KernelStart(kernel_);
            if (first)
            {
                // A start that ran, or one that failed after Sen shut down what had come up: either way the
                // library's thread ends and a join answers. A start refused outright began nothing.
                if (status == Status.Ok || status == Status.Internal)
                {
                    waiter_ = new Thread(WaitForTheStop) { IsBackground = true, Name = "sen kernel stop" };
                    waiter_.Start();
                }
                else
                {
                    stopped_.TrySetException(Errors.For(api_, status, "starting the kernel"));
                }
            }
            if (status != Status.Ok)
            {
                throw StartFailure(status);
            }
        }

        // A start that failed, with the exception of the C# component whose failure Sen reported, when one did.
        private Exception StartFailure(Status status)
        {
            string message = api_.LastError();
            Exception? cause = null;
            long first = long.MaxValue;
            foreach (Component component in components_)
            {
                long order;
                Exception? behind = component.FailureBehind(message, out order);
                if (behind != null && order < first)
                {
                    cause = behind;
                    first = order;
                }
            }
            return Errors.For(status, "starting the kernel: " + message, cause);
        }

        /// <summary>
        /// Asks the kernel to stop. From any thread, a component's own included; it only signals. The first stop asked
        /// gives the exit code, as <see cref="Stopped"/> says. A stop asked once the run has ended does nothing,
        /// whoever asks it, as with C++'s requestStop.
        /// </summary>
        /// <param name="exitCode">The exit code the kernel answers when this is the first stop asked.</param>
        /// <exception cref="ObjectDisposedException">The kernel is disposed.</exception>
        /// <exception cref="SenException">State: the kernel has not been started.</exception>
        public void RequestStop(int exitCode)
        {
            ThrowIfDisposed();
            Status status = api_.KernelRequestStop(kernel_, exitCode);
            if (status == Status.State && Volatile.Read(ref startBegun_) == 1)
            {
                return;  // started and no longer running: it has stopped, or is stopping, by itself
            }
            Errors.Check(api_, status, "asking the kernel to stop");
        }

        /// <summary>
        /// Waits for the kernel to finish and answers its exit code, as C++'s run(KernelBlockMode::doBlock) does.
        /// <see cref="Stopped"/> is the same wait, without blocking.
        /// </summary>
        /// <returns>The exit code, as <see cref="Stopped"/> says.</returns>
        /// <exception cref="ObjectDisposedException">The kernel is disposed.</exception>
        /// <exception cref="WrongThreadException">
        /// Called from a component's hook or handler, or from a hook of an object a pipeline built.
        /// </exception>
        /// <exception cref="SenException">State: the kernel has not been started.</exception>
        public int Join()
        {
            ThrowIfDisposed();
            if (HookThread.Inside)
            {
                if (Thread.CurrentThread == waiter_)
                {
                    throw new WrongThreadException(
                      "joining the kernel: this code runs inside the kernel's own join, which cannot wait for itself");
                }
                // A component's runner or the kernel's own thread: the library refuses both, and says which.
                int refused;
                Errors.Check(api_, api_.KernelJoin(kernel_, out refused), "joining the kernel");
                return refused;
            }
            if (Volatile.Read(ref startBegun_) == 0)
            {
                // Never started: the library's own answer.
                int exitCode;
                Errors.Check(api_, api_.KernelJoin(kernel_, out exitCode), "joining the kernel");
                joined_ = true;
                ReleaseHandles();
                return exitCode;
            }
            return stopped_.Task.GetAwaiter().GetResult();
        }

        /// <summary>
        /// Starts the kernel, waits for it to stop and answers its exit code, as <see cref="Start"/> and then
        /// <see cref="Join"/> do.
        /// </summary>
        /// <remarks>
        /// Until it answers, Ctrl+C and the console's other break keys ask a stop with exit code 0 in place of ending
        /// the process; in the build for .NET 8, SIGTERM does the same. A program that must not block, or that handles
        /// the signals itself, calls Start and Join instead.
        /// </remarks>
        /// <returns>The exit code, as <see cref="Stopped"/> says.</returns>
        /// <exception cref="ObjectDisposedException">The kernel is disposed.</exception>
        /// <exception cref="WrongThreadException">As <see cref="Start"/> and <see cref="Join"/> throw it.</exception>
        /// <exception cref="SenException">As <see cref="Start"/> throws it.</exception>
        public int Run()
        {
            // A handler can still be running as Run answers. Clearing waiting under the lock first means it asks no
            // stop of a kernel the caller may then dispose; that signal ends the process, as it would without Run.
            object handlerLock = new object();
            bool waiting = true;
            bool AskTheStop()
            {
                lock (handlerLock)
                {
                    if (!waiting)
                    {
                        return false;
                    }
                    try
                    {
                        RequestStop(0);
                    }
                    catch (SenException)
                    {
                        // before Start: there is nothing to stop yet
                    }
                    return true;
                }
            }
            ConsoleCancelEventHandler onCtrlC = (sender, e) => e.Cancel = AskTheStop();
            IDisposable? onSigterm = null;
            try
            {
                Console.CancelKeyPress += onCtrlC;
#if NET6_0_OR_GREATER
                onSigterm = PosixSignalRegistration.Create(PosixSignal.SIGTERM,
                                                           context => context.Cancel = AskTheStop());
#endif
                Start();
                return Join();
            }
            finally
            {
                lock (handlerLock)
                {
                    waiting = false;
                }
                Console.CancelKeyPress -= onCtrlC;
                onSigterm?.Dispose();
            }
        }

        // The one join of a started kernel, on a thread of its own. The release at the stop runs before the task
        // ends, so whoever sees the exit code sees every component released.
        private void WaitForTheStop()
        {
            int exitCode;
            Status status = api_.KernelJoin(kernel_, out exitCode);
            if (status != Status.Ok)
            {
                joinFailed_ = true;
                stopped_.TrySetException(Errors.For(api_, status, "joining the kernel"));
                return;
            }
            try
            {
                ReleaseHandles();
            }
            catch (Exception failure)
            {
                stopped_.TrySetException(failure);
                return;
            }
            stopped_.TrySetResult(exitCode);
        }

        /// <summary>
        /// The release at the stop for every component that has not had one: those that failed or never came up,
        /// whose managed hooks never fired. It runs before Join answers, so every count is readable once Join has.
        /// </summary>
        private void ReleaseHandles()
        {
            // One component's failure does not keep the release from the others.
            List<Exception>? failures = null;
            foreach (Component component in components_)
            {
                try
                {
                    component.ReleaseHandles();
                }
                catch (Exception failure)
                {
                    failures = failures ?? new List<Exception>();
                    failures.Add(failure);
                }
            }
            try
            {
                PipelineHost.ReleaseEveryHost();
            }
            catch (Exception failure)
            {
                failures = failures ?? new List<Exception>();
                failures.Add(failure);
            }
            if (failures != null)
            {
                throw new AggregateException("releasing what the components held", failures);
            }
        }

        /// <summary>
        /// Stops the kernel if it still runs, waits for it and releases it and its components, freeing the slot for the
        /// next kernel. A second call does nothing.
        /// </summary>
        /// <exception cref="WrongThreadException">
        /// Called from a component's hook or handler, or from a hook of an object a pipeline built. Nothing has
        /// changed, and the kernel is still yours to dispose from another thread.
        /// </exception>
        public void Dispose()
        {
            if (disposed_)
            {
                return;
            }
            // Asked before anything of the library is: the entries below are refused on both threads a hook
            // is entered on, and a stop asked for and then refused would be a change. A refused disposal
            // makes none, so the kernel is still the caller's to dispose from a thread that may.
            if (HookThread.Inside)
            {
                throw new WrongThreadException(
                  "disposing the kernel: a component's own thread cannot end the kernel it runs in, and this "
                  + "kernel is unchanged and still yours to dispose from another thread");
            }
            // An await on Stopped wakes a second disposer as the first one wakes; only one goes on.
            if (Interlocked.Exchange(ref disposing_, 1) == 1)
            {
                return;
            }
            try
            {
                Release();
            }
            catch
            {
                Volatile.Write(ref disposing_, 0);
                throw;
            }
            disposed_ = true;
            stopped_.TrySetCanceled();
            // The components' own handles go after the kernel's: releasing one before is refused, and by here
            // the join has already run each component's free callback.
            KernelConfig.ReleaseComponents(components_);
        }

        private void Release()
        {
            if (kernel_ != IntPtr.Zero)
            {
                // Disposing means the caller is finished with this kernel. Releasing is refused while one is
                // running and joining a kernel nobody stopped never returns, so the stop is asked for first,
                // whatever it answers.
                if (waiter_ != null)
                {
                    // The waiting thread joins and runs the release; its task ends when both are done, whatever
                    // the answer, and the kernel handle is alive until then.
                    api_.KernelRequestStop(kernel_, 0);
                    ((IAsyncResult)stopped_.Task).AsyncWaitHandle.WaitOne();
                    // A join of the waiting thread's that failed ran no release; this one is the kernel's last chance.
                    int ignored;
                    if (joinFailed_ && api_.KernelJoin(kernel_, out ignored) == Status.Ok)
                    {
                        ReleaseHandles();
                    }
                }
                else if (!joined_)
                {
                    int ignored;
                    api_.KernelRequestStop(kernel_, 0);
                    joined_ = api_.KernelJoin(kernel_, out ignored) == Status.Ok;
                    // A kernel disposed without a join still owes its components the release, run while the handle
                    // is alive, and only after a join that answered: a refused one leaves every component running.
                    if (joined_)
                    {
                        ReleaseHandles();
                    }
                }
                // After the stop and join above the library has no reason to refuse the release; if it does, nothing
                // is given up and the kernel stays the caller's, whole. Each component lets go of the handle before
                // it is freed, so a stop asked on another thread cannot reach a freed kernel; a refused release gives
                // it back.
                foreach (Component component in components_)
                {
                    component.AttachedToKernel(IntPtr.Zero);
                }
                Status released = api_.KernelRelease(kernel_);
                if (released != Status.Ok)
                {
                    foreach (Component component in components_)
                    {
                        component.AttachedToKernel(kernel_);
                    }
                }
                Errors.Check(api_, released, "disposing the kernel");
                kernel_ = IntPtr.Zero;
            }
        }

        /// <summary>For tests only, and the test harness: what the C library holds for the whole process.</summary>
        internal Counts ReadCounts()
        {
            ThrowIfDisposed();
            return api_.ReadCounts();
        }

        private void ThrowIfDisposed()
        {
            if (disposed_)
            {
                throw new ObjectDisposedException(nameof(Kernel));
            }
        }
    }
}
