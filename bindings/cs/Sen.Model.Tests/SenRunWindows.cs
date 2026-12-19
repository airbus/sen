// === SenRunWindows.cs ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace Sen.Model.Tests
{
    // SenRun on Windows. `sen run` stops there only on a console event (cli_run's console handler), and .NET's Process
    // cannot start a process group, so the run is started by CreateProcess in a group of its own on this process's
    // console, and stopped with Ctrl+Break sent to that group. sen.exe only launches cli_run and ends at once on the
    // event, so a stop waits for every process of the run, and the run's status is the one cli_run ends with.
    internal sealed partial class SenRun
    {
        private const uint CtrlBreakEvent = 1;
        private const uint CreateSuspended = 0x4;
        private const uint CreateNewProcessGroup = 0x200;
        private const int StartfUseStdHandles = 0x100;
        private const int StdInputHandle = -10;
        private const uint SnapProcess = 0x2;
        private const int StatusControlCExit = unchecked((int)0xC000013A);
        private static readonly IntPtr InvalidHandle = new IntPtr(-1);

        private readonly object treeGate_ = new object();
        private readonly List<Seen> seen_ = new List<Seen>();
        private AnonymousPipeServerStream pipe_;
        private Thread reader_;

        // Started suspended, so it is held open before it can end, then let go. Both streams go to one pipe.
        private Process StartInGroup(string program, IEnumerable<string> arguments)
        {
            pipe_ = new AnonymousPipeServerStream(PipeDirection.In, HandleInheritability.Inheritable);
            StartupInfo info = new StartupInfo();
            info.cb = Marshal.SizeOf(info);
            info.dwFlags = StartfUseStdHandles;
            info.hStdInput = GetStdHandle(StdInputHandle);
            info.hStdOutput = pipe_.ClientSafePipeHandle.DangerousGetHandle();
            info.hStdError = info.hStdOutput;
            ProcessInformation started;
            bool made = CreateProcessW(null, new StringBuilder(CommandLine(program, arguments)), IntPtr.Zero,
                                       IntPtr.Zero, true, CreateSuspended | CreateNewProcessGroup, IntPtr.Zero, null,
                                       ref info, out started);
            int error = Marshal.GetLastWin32Error();
            pipe_.DisposeLocalCopyOfClientHandle();
            if (!made)
            {
                throw new Win32Exception(error, "starting " + program);
            }
            Process process;
            try
            {
                process = Process.GetProcessById(started.dwProcessId);
                _ = process.Handle;  // opened while it lives, so its status still reads once it has ended
            }
            catch (Exception)
            {
                TerminateProcess(started.hProcess, 1);
                CloseHandle(started.hThread);
                CloseHandle(started.hProcess);
                throw;
            }
            ResumeThread(started.hThread);
            CloseHandle(started.hThread);
            CloseHandle(started.hProcess);
            reader_ = new Thread(ReadOutput) { IsBackground = true, Name = "SenRun output" };
            reader_.Start();
            return process;
        }

        // Ctrl+Break to the run's group, then the grace for every process of the run to end.
        private RunEnding StopByBreak()
        {
            LookForChildren();
            if (!GenerateConsoleCtrlEvent(CtrlBreakEvent, (uint)process_.Id))
            {
                int error = Marshal.GetLastWin32Error();
                KillTree();
                Drain();
                return RunEnding.Killed("could not be sent Ctrl+Break (error " + error + ") and was killed");
            }
            if (WaitForRun(Grace))
            {
                Drain();
                return RunEnding.OnRequest(Status());
            }
            KillTree();
            Drain();
            return RunEnding.Killed("ignored the request to stop for " + Grace + " and was killed");
        }

        // The launcher's status, unless the console event ended the launcher itself: then the status of the process it
        // started, which is the one that handled the event.
        private int Status()
        {
            if (OnLinux || process_.ExitCode != StatusControlCExit)
            {
                return process_.ExitCode;
            }
            lock (treeGate_)
            {
                foreach (Seen one in seen_)
                {
                    if (one.Parent == process_.Id && one.Process.HasExited)
                    {
                        return one.Process.ExitCode;
                    }
                }
            }
            return process_.ExitCode;
        }

        private bool WaitForRun(TimeSpan patience)
        {
            Stopwatch waited = Stopwatch.StartNew();
            if (!process_.WaitForExit((int)patience.TotalMilliseconds))
            {
                return false;
            }
            foreach (Process other in SeenProcesses())
            {
                TimeSpan left = patience - waited.Elapsed;
                if (left < TimeSpan.Zero || !other.WaitForExit((int)left.TotalMilliseconds))
                {
                    return false;
                }
            }
            return true;
        }

        private List<string> AliveInGroup()
        {
            LookForChildren();
            List<string> alive = new List<string>();
            AddIfAlive(alive, process_);
            foreach (Process other in SeenProcesses())
            {
                AddIfAlive(alive, other);
            }
            return alive;
        }

        private static void AddIfAlive(List<string> alive, Process process)
        {
            try
            {
                if (!process.HasExited)
                {
                    alive.Add(process.Id + " " + process.ProcessName);
                }
            }
            catch (InvalidOperationException)
            {
                // it ended between the two reads
            }
        }

        private void KillSeen()
        {
            foreach (Process other in SeenProcesses())
            {
                try
                {
                    if (!other.HasExited)
                    {
                        other.Kill(true);
                    }
                }
                catch (InvalidOperationException)
                {
                }
                catch (Win32Exception)
                {
                }
            }
        }

        private List<Process> SeenProcesses()
        {
            List<Process> processes = new List<Process>();
            lock (treeGate_)
            {
                foreach (Seen one in seen_)
                {
                    processes.Add(one.Process);
                }
            }
            return processes;
        }

        // Every process started by the run or by one of its processes, read while it lives and kept, so one whose
        // launcher has ended is still known. A number is taken only from a process that started after the run did, so
        // a number Windows reused is not mistaken for one of its own.
        private void LookForChildren()
        {
            Dictionary<int, List<int>> children = new Dictionary<int, List<int>>();
            IntPtr snapshot = CreateToolhelp32Snapshot(SnapProcess, 0);
            if (snapshot == InvalidHandle)
            {
                return;
            }
            try
            {
                ProcessEntry entry = new ProcessEntry();
                entry.dwSize = Marshal.SizeOf(entry);
                for (bool more = Process32FirstW(snapshot, ref entry); more; more = Process32NextW(snapshot, ref entry))
                {
                    List<int> list;
                    if (!children.TryGetValue(entry.th32ParentProcessID, out list))
                    {
                        list = new List<int>();
                        children[entry.th32ParentProcessID] = list;
                    }
                    list.Add(entry.th32ProcessID);
                }
            }
            finally
            {
                CloseHandle(snapshot);
            }

            DateTime runStarted = process_.StartTime;
            lock (treeGate_)
            {
                Queue<int> parents = new Queue<int>();
                parents.Enqueue(process_.Id);
                foreach (Seen one in seen_)
                {
                    parents.Enqueue(one.Process.Id);
                }
                while (parents.Count > 0)
                {
                    int parent = parents.Dequeue();
                    List<int> list;
                    if (!children.TryGetValue(parent, out list))
                    {
                        continue;
                    }
                    foreach (int pid in list)
                    {
                        if (pid == process_.Id || seen_.Exists(one => one.Process.Id == pid))
                        {
                            continue;
                        }
                        Process child = Opened(pid, runStarted);
                        if (child != null)
                        {
                            seen_.Add(new Seen(child, parent));
                            parents.Enqueue(pid);
                        }
                    }
                }
            }
        }

        private static Process Opened(int pid, DateTime runStarted)
        {
            try
            {
                Process process = Process.GetProcessById(pid);
                _ = process.Handle;
                return process.StartTime >= runStarted ? process : null;
            }
            catch (ArgumentException)
            {
                return null;  // ended before it could be opened
            }
            catch (InvalidOperationException)
            {
                return null;
            }
            catch (Win32Exception)
            {
                return null;  // not this user's
            }
        }

        private void ReadOutput()
        {
            try
            {
                using (StreamReader reader = new StreamReader(pipe_))
                {
                    string line;
                    while ((line = reader.ReadLine()) != null)
                    {
                        Keep(line);
                    }
                }
            }
            catch (IOException)
            {
            }
            catch (ObjectDisposedException)
            {
            }
        }

        // The rules CommandLineToArgvW reads: an argument with a space, a tab or a quote goes in quotes, a quote is
        // escaped, and the backslashes before a quote or before the closing quote are doubled.
        private static string CommandLine(string program, IEnumerable<string> arguments)
        {
            StringBuilder line = new StringBuilder(Quote(program));
            foreach (string argument in arguments)
            {
                line.Append(' ').Append(Quote(argument));
            }
            return line.ToString();
        }

        private static string Quote(string argument)
        {
            if (argument.Length > 0 && argument.IndexOfAny(new[] { ' ', '\t', '"' }) < 0)
            {
                return argument;
            }
            StringBuilder quoted = new StringBuilder("\"");
            int slashes = 0;
            foreach (char c in argument)
            {
                if (c == '\\')
                {
                    slashes++;
                    continue;
                }
                quoted.Append('\\', c == '"' ? 2 * slashes + 1 : slashes).Append(c);
                slashes = 0;
            }
            quoted.Append('\\', 2 * slashes).Append('"');
            return quoted.ToString();
        }

        private sealed class Seen
        {
            internal Seen(Process process, int parent)
            {
                Process = process;
                Parent = parent;
            }

            internal Process Process { get; }

            internal int Parent { get; }
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct StartupInfo
        {
            public int cb;
            public string lpReserved;
            public string lpDesktop;
            public string lpTitle;
            public int dwX;
            public int dwY;
            public int dwXSize;
            public int dwYSize;
            public int dwXCountChars;
            public int dwYCountChars;
            public int dwFillAttribute;
            public int dwFlags;
            public short wShowWindow;
            public short cbReserved2;
            public IntPtr lpReserved2;
            public IntPtr hStdInput;
            public IntPtr hStdOutput;
            public IntPtr hStdError;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct ProcessInformation
        {
            public IntPtr hProcess;
            public IntPtr hThread;
            public int dwProcessId;
            public int dwThreadId;
        }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct ProcessEntry
        {
            public int dwSize;
            public int cntUsage;
            public int th32ProcessID;
            public IntPtr th32DefaultHeapID;
            public int th32ModuleID;
            public int cntThreads;
            public int th32ParentProcessID;
            public int pcPriClassBase;
            public int dwFlags;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
            public string szExeFile;
        }

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        private static extern bool CreateProcessW(string applicationName, StringBuilder commandLine,
                                                  IntPtr processAttributes, IntPtr threadAttributes,
                                                  bool inheritHandles, uint creationFlags, IntPtr environment,
                                                  string currentDirectory, ref StartupInfo startupInfo,
                                                  out ProcessInformation processInformation);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GenerateConsoleCtrlEvent(uint ctrlEvent, uint processGroupId);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr GetStdHandle(int stdHandle);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern int ResumeThread(IntPtr thread);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool TerminateProcess(IntPtr process, uint exitCode);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool CloseHandle(IntPtr handle);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr CreateToolhelp32Snapshot(uint flags, int processId);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        private static extern bool Process32FirstW(IntPtr snapshot, ref ProcessEntry entry);

        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        private static extern bool Process32NextW(IntPtr snapshot, ref ProcessEntry entry);
    }
}
