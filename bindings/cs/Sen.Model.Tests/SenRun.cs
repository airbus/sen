// === SenRun.cs =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;

namespace Sen.Model.Tests
{
    // A `sen run` in a process of its own. On Linux it runs under coreutils' timeout, so it ends even if this host is
    // killed, and stops with SIGTERM, then SIGKILL after a grace; its processes are those whose command line names its
    // file, the crash handler among them (sen-crashpad, a fork outside its tree that holds its pipes a moment after it
    // ends). The Windows half is in SenRunWindows.cs.
    internal sealed partial class SenRun : IDisposable
    {
        private const int SigTerm = 15;
        private const int SigKill = 9;
        private const int OutputLinesKept = 60;
        private static readonly TimeSpan Grace = TimeSpan.FromSeconds(10);
        private static readonly TimeSpan HandlerGrace = TimeSpan.FromSeconds(5);

        // timeout arms its kill on any signal it forwards, so it must come after the grace or the grace never runs.
        private static readonly TimeSpan KillAfter = Grace + TimeSpan.FromSeconds(20);

        private static readonly bool OnLinux = RuntimeInformation.IsOSPlatform(OSPlatform.Linux);

        private readonly object gate_ = new object();
        private readonly Queue<string> output_ = new Queue<string>();
        private readonly Process process_;
        private readonly string configuration_;
        private readonly Timer bound_;
        private RunEnding ending_;

        internal SenRun(string senBinary, string configuration, TimeSpan bound)
            : this(senBinary, new[] { "run", configuration }, configuration, bound)
        {
        }

        // Any program run as `sen run` is, its processes marked by a path its command line carries.
        internal SenRun(string program, IEnumerable<string> arguments, string marker, TimeSpan bound)
        {
            configuration_ = marker;
            if (!OnLinux)
            {
                process_ = StartInGroup(program, arguments);
                bound_ = new Timer(_ => KillTree(), null, bound + KillAfter, Timeout.InfiniteTimeSpan);
                return;
            }
            ProcessStartInfo start = new ProcessStartInfo("timeout")
            {
                UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true
            };
            string killAfter = ((long)KillAfter.TotalSeconds).ToString(CultureInfo.InvariantCulture);
            start.ArgumentList.Add("--kill-after=" + killAfter);
            start.ArgumentList.Add(((long)bound.TotalSeconds).ToString(CultureInfo.InvariantCulture));
            start.ArgumentList.Add(program);
            foreach (string argument in arguments)
            {
                start.ArgumentList.Add(argument);
            }
            process_ = new Process { StartInfo = start };
            process_.OutputDataReceived += Keep;
            process_.ErrorDataReceived += Keep;
            process_.Start();
            process_.BeginOutputReadLine();
            process_.BeginErrorReadLine();
        }

        // The last lines it wrote, both streams.
        internal string Output
        {
            get { lock (gate_) { return string.Join("\n", output_); } }
        }

        // How it ended, stopping it first if it still runs. Asking twice answers the same.
        internal RunEnding Stop()
        {
            if (ending_ != null)
            {
                return ending_;
            }
            if (process_.HasExited)
            {
                Drain();
                ending_ = RunEnding.OnItsOwn(Status());
                return ending_;
            }
            if (!OnLinux)
            {
                ending_ = StopByBreak();
                return ending_;
            }
            kill(process_.Id, SigTerm);
            if (process_.WaitForExit((int)Grace.TotalMilliseconds))
            {
                Drain();
                ending_ = RunEnding.OnRequest(process_.ExitCode);
                return ending_;
            }
            string threads = Threads();
            process_.Kill(true);
            Drain();
            ending_ = RunEnding.Killed("ignored the request to stop for " + Grace + " and was killed; its threads were "
                                       + threads);
            return ending_;
        }

        // For a run that stops itself: whether it ended within the patience given.
        internal bool WaitForExit(TimeSpan patience)
        {
            return process_.WaitForExit((int)patience.TotalMilliseconds);
        }

        // Every process of this run alive now, as "pid name".
        internal List<string> Alive()
        {
            if (!OnLinux)
            {
                return AliveInGroup();
            }
            List<string> alive = new List<string>();
            foreach (int pid in Marked())
            {
                alive.Add(pid + " " + ReadProc("/proc/" + pid + "/comm"));
            }
            return alive;
        }

        // What was still alive once the run had ended, the crash handler given a moment to follow its host; whatever
        // outlasts that is killed, so nothing of the run outlives the test.
        internal List<string> Reap()
        {
            Stopwatch waited = Stopwatch.StartNew();
            List<string> left = Alive();
            while (left.Count > 0 && waited.Elapsed < HandlerGrace)
            {
                Thread.Sleep(100);
                left = Alive();
            }
            if (!OnLinux)
            {
                KillTree();
                return left;
            }
            foreach (int pid in Marked())
            {
                kill(pid, SigKill);
            }
            return left;
        }

        public void Dispose()
        {
            Stop();
            Reap();
            bound_?.Dispose();
            pipe_?.Dispose();
            process_.Dispose();
        }

        // The process this started and every process it started, however far it got; on Windows also those seen under
        // it, which outlive a launcher that has ended.
        private void KillTree()
        {
            try
            {
                if (!process_.HasExited)
                {
                    process_.Kill(true);
                }
            }
            catch (InvalidOperationException)
            {
            }
            catch (Win32Exception)
            {
            }
            if (!OnLinux)
            {
                KillSeen();
            }
        }

        // Its output ends when the last holder of the pipes does, the crash handler included, so the wait is bounded.
        private void Drain()
        {
            if (reader_ != null)
            {
                reader_.Join(HandlerGrace);
                return;
            }
            process_.WaitForExit((int)HandlerGrace.TotalMilliseconds);
        }

        private void Keep(object sender, DataReceivedEventArgs line)
        {
            if (line.Data != null)
            {
                Keep(line.Data);
            }
        }

        private void Keep(string line)
        {
            lock (gate_)
            {
                output_.Enqueue(line);
                while (output_.Count > OutputLinesKept)
                {
                    output_.Dequeue();
                }
            }
        }

        // What each thread of each marked process waits in, runner.py's report: futex_wait is a lock or a join,
        // ep_poll a socket event that never came.
        private string Threads()
        {
            if (!OnLinux)
            {
                return "not read on this system";
            }
            List<string> seen = new List<string>();
            foreach (int pid in Marked())
            {
                Dictionary<string, int> waits = new Dictionary<string, int>();
                string[] tasks;
                try
                {
                    tasks = Directory.GetDirectories("/proc/" + pid + "/task");
                }
                catch (IOException)
                {
                    continue;
                }
                foreach (string task in tasks)
                {
                    string where = ReadProc(task + "/comm") + " in " + ReadProc(task + "/wchan");
                    int count;
                    waits.TryGetValue(where, out count);
                    waits[where] = count + 1;
                }
                foreach (KeyValuePair<string, int> wait in waits)
                {
                    seen.Add(pid + ": " + wait.Value + " x " + wait.Key);
                }
            }
            return seen.Count == 0 ? "gone before they could be read" : string.Join("; ", seen);
        }

        private List<int> Marked()
        {
            List<int> marked = new List<int>();
            foreach (int pid in Living())
            {
                if (ReadProc("/proc/" + pid + "/cmdline").Contains(configuration_))
                {
                    marked.Add(pid);
                }
            }
            return marked;
        }

        // A zombie has ended; in a container nothing may reap an orphan, so it is not counted as alive.
        private static List<int> Living()
        {
            List<int> living = new List<int>();
            foreach (string entry in Directory.GetDirectories("/proc"))
            {
                int pid;
                if (!int.TryParse(Path.GetFileName(entry), out pid))
                {
                    continue;
                }
                string stat = ReadProc(entry + "/stat");
                int name = stat.LastIndexOf(')');
                string state = name < 0 || name + 2 >= stat.Length ? string.Empty : stat.Substring(name + 2, 1);
                if (state.Length == 1 && state != "Z" && state != "X")
                {
                    living.Add(pid);
                }
            }
            return living;
        }

        // A process can end between listing and reading, so a file that went is read as empty.
        private static string ReadProc(string path)
        {
            try
            {
                return File.ReadAllText(path).Trim();
            }
            catch (IOException)
            {
                return string.Empty;
            }
            catch (UnauthorizedAccessException)
            {
                return string.Empty;
            }
        }

        [DllImport("libc", SetLastError = true)]
        private static extern int kill(int pid, int signal);
    }

    internal enum RunEndingKind
    {
        EndedOnItsOwn,
        StoppedOnRequest,
        Killed,
    }

    // How a run ended: its kind and its exit status, which two endings are compared by, and a sentence for messages.
    internal sealed class RunEnding : IEquatable<RunEnding>
    {
        private readonly string text_;

        private RunEnding(RunEndingKind kind, int? status, string text)
        {
            Kind = kind;
            Status = status;
            text_ = text;
        }

        internal RunEndingKind Kind { get; }

        // Null for a run that was killed.
        internal int? Status { get; }

        internal static RunEnding OnItsOwn(int status)
        {
            return new RunEnding(RunEndingKind.EndedOnItsOwn, status,
                                 "ended on its own with status " + status + " before it was asked to stop");
        }

        internal static RunEnding OnRequest(int status)
        {
            return new RunEnding(RunEndingKind.StoppedOnRequest, status, "stopped on request with status " + status);
        }

        internal static RunEnding Killed(string why)
        {
            return new RunEnding(RunEndingKind.Killed, null, why);
        }

        public bool Equals(RunEnding other)
        {
            return other != null && Kind == other.Kind && Status == other.Status;
        }

        public override bool Equals(object obj)
        {
            return Equals(obj as RunEnding);
        }

        public override int GetHashCode()
        {
            return ((int)Kind * 397) ^ (Status ?? -1);
        }

        public override string ToString()
        {
            return text_;
        }
    }
}
