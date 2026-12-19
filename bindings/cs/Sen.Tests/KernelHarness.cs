// === KernelHarness.cs ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Runtime.ExceptionServices;
using System.Threading;
using NUnit.Framework;
using Sen.Interop;

namespace Sen.Tests
{
    // What the tests that run a kernel share: the configurations, the components' options, the bound on every wait,
    // and the checks made once a kernel has stopped.
    internal static class KernelHarness
    {
        /// <summary>The bound on every wait for a kernel or a component, generous against a loaded machine.</summary>
        internal static readonly TimeSpan Patience = TimeSpan.FromSeconds(30.0);

        /// <summary>
        /// How many times a test runs that reads what is held once a kernel has stopped: the release and the library's
        /// free callbacks run on the kernel's threads as it stops, in an order that varies from run to run.
        /// </summary>
        internal const int ReleaseRuns = 3;

        /// <summary>The cycle time <see cref="Options"/> gives, short so a test sees many cycles quickly.</summary>
        internal static readonly Duration ShortCycle = new Duration(2000000L);

        /// <summary>A kernel configuration that names the application, and its bus when one is given.</summary>
        internal static string ConfigYaml(string appName, string bus = null)
        {
            return "kernel:\n  appName: " + appName + "\n" + (bus == null ? string.Empty : "  bus: " + bus + "\n");
        }

        /// <summary>
        /// A kernel configuration that loads logmaster in group 3, publishing on <see cref="LoggerFinder.Bus"/>, with a
        /// logger of its own so logmaster has a Logger to publish.
        /// </summary>
        internal static string LogmasterConfigYaml(string appName, string bus)
        {
            return "kernel:\n"
                   + "  appName: " + appName + "\n"
                   + "  bus: " + bus + "\n"
                   + "  logConfig:\n"
                   + "    sinks:\n"
                   + "      - name: \"" + appName + "_sink\"\n"
                   + "        singleThreaded: true\n"
                   + "        level: info\n"
                   + "        config:\n"
                   + "          type: Stderr\n"
                   + "    loggers:\n"
                   + "      - name: \"" + appName + "_logger\"\n"
                   + "        sinks: [\"" + appName + "_sink\"]\n"
                   + "        level: info\n"
                   + "load:\n"
                   + "  - name: logmaster\n"
                   + "    group: 3\n"
                   + "    targetBus: " + LoggerFinder.Bus + "\n";
        }

        /// <summary>Options for a component alone in its kernel: group 1, every <see cref="ShortCycle"/>.</summary>
        internal static ComponentOptions Options()
        {
            return new ComponentOptions { Group = 1U, CycleTime = ShortCycle };
        }

        /// <summary>Options for a component that reads logmaster's Loggers: group 4, every 20 ms.</summary>
        internal static ComponentOptions AfterLogmaster()
        {
            return new ComponentOptions { Group = 4U, CycleTime = new Duration(20000000L) };
        }

        /// <summary>
        /// Runs a kernel holding the component until the component's first cycle, then asks the stop with exit code 0
        /// and answers the join's. The wait is the component's own.
        /// </summary>
        internal static int RunToFirstCycle(string yaml, Component component, Func<TimeSpan, bool> waitForFirstCycle)
        {
            using (KernelConfig config = KernelConfig.FromYamlString(yaml))
            {
                config.Add(component);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(waitForFirstCycle(Patience), Is.True,
                                component.Name + "'s first cycle did not come within " + Patience);
                    kernel.RequestStop(0);
                    return JoinWithin(kernel);
                }
            }
        }

        /// <summary>
        /// The kernel's join, bounded by <see cref="Patience"/>; answers the exit code. A join waits without a bound,
        /// so inline it would turn a kernel that does not stop into a hang that names nothing.
        /// </summary>
        internal static int JoinWithin(Kernel kernel)
        {
            return OnItsOwnThread("the kernel's join", () => kernel.Join());
        }

        /// <summary>
        /// Runs the work on a thread of its own and waits for it within <see cref="Patience"/>. What the work throws
        /// is thrown here, where it fails the test: unhandled on that thread it would end the test process.
        /// </summary>
        internal static T OnItsOwnThread<T>(string what, Func<T> work)
        {
            T result = default(T);
            ExceptionDispatchInfo failure = null;
            Thread thread = new Thread(delegate()
            {
                try
                {
                    result = work();
                }
                catch (Exception caught)
                {
                    failure = ExceptionDispatchInfo.Capture(caught);
                }
            });
            thread.IsBackground = true;
            thread.Start();
            Assert.That(thread.Join(Patience), Is.True, what + " did not return within " + Patience);
            failure?.Throw();
            return result;
        }

        /// <summary>As <see cref="OnItsOwnThread{T}"/>, for work that answers nothing.</summary>
        internal static void OnItsOwnThread(string what, Action work)
        {
            OnItsOwnThread(what, delegate
            {
                work();
                return 0;
            });
        }

        /// <summary>
        /// Asserts that the C library holds nothing for the kernel's components: every count of a held thing is zero.
        /// ByNameUses counts uses, not held things, so it is not read.
        /// </summary>
        internal static void AssertNothingHeld(Counts counts, string when)
        {
            Assert.That(counts.HeldUsers, Is.EqualTo(0UL), when + ": held users");
            Assert.That(counts.OwnedObjects, Is.EqualTo(0UL), when + ": owned objects");
            Assert.That(counts.Subscriptions, Is.EqualTo(0UL), when + ": subscriptions");
            Assert.That(counts.Registrations, Is.EqualTo(0UL), when + ": registrations");
            Assert.That(counts.PendingCalls, Is.EqualTo(0UL), when + ": pending calls");
            Assert.That(counts.MappedBytes, Is.EqualTo(0UL), when + ": mapped bytes");
            Assert.That(counts.DetachedHandles, Is.EqualTo(0UL), when + ": detached handles, where a leak shows");
            Assert.That(counts.HeldAnswers, Is.EqualTo(0UL), when + ": held answers");
        }

        /// <summary>Asserts that no kernel is alive: Kernel.Create refuses while one lives.</summary>
        internal static void AssertNoKernelIsAlive(string after)
        {
            using (KernelConfig config = KernelConfig.FromYamlString(ConfigYaml("sen_cs_tests")))
            {
                Assert.DoesNotThrow(delegate { Kernel.Create(config).Dispose(); }, "a kernel was still alive " + after);
            }
        }
    }
}
