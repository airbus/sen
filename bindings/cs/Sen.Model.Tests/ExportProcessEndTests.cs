// === ExportProcessEndTests.cs ========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using NUnit.Framework;

namespace Sen.Model.Tests
{
    // A throw in an object a pipeline built ends the process, as a C++ object's throw does. Each test runs a mode of
    // the harness host (bindings/cs/Sen.Harness.Host/ExportDeath.cs) in a process of its own, whose output holds what
    // Sen reported.
    [TestFixture]
    public sealed class ExportProcessEndTests
    {
        // An Update that throws ends the process with the drone's name and the exception's text.
        [Test]
        [Timeout(180000)]
        public void AnUpdateThatThrowsEndsTheProcessAsACppObjectsDoes()
        {
            HarnessHostRun run = RunToTheEnd("--export-death", "sim.death", "airfield.ThrowingDrone", "thrower");

            Assert.That(run.Output, Does.Contain("thrower: InvalidOperationException: the drone's update threw"),
                        run.Ending);
        }

        // A child's Unregistered that throws at its parent's removal ends the process, reported through the child's own
        // handle, once its sibling's Unregistered has run.
        [Test]
        [Timeout(180000)]
        public void AChildsUnregisteredThatThrowsAtTheStopEndsTheProcessAfterItsSiblings()
        {
            HarnessHostRun run = RunToTheEnd("--export-child-death", "sim.childdeath", "airfield.ParentDrone",
                                             "parent");

            Assert.That(run.Output,
                        Does.Contain("thrower-child: InvalidOperationException: the child's unregistered threw"),
                        run.Ending);
            Assert.That(run.Output, Does.Contain("the sibling's unregistered ran"), run.Ending);
        }

        // An event handler of a pipeline's object that throws ends the process at the object's next update, with the
        // handler's text.
        [Test]
        [Timeout(180000)]
        public void AHandlerThatThrowsInABuiltObjectEndsTheProcess()
        {
            HarnessHostRun run = RunToTheEnd("--export-handler-death", "sim.handlerdeath", "airfield.HandlerDrone",
                                             "handler");

            Assert.That(run.Output,
                        Does.Contain("a handler threw: InvalidOperationException: the drone's handler threw"),
                        run.Ending);
        }

        // A refusal callback of a pipeline's object that throws ends the process at the object's next update, as a
        // handler's throw does, with the callback's text.
        [Test]
        [Timeout(180000)]
        public void ARefusalCallbackThatThrowsInABuiltObjectEndsTheProcess()
        {
            HarnessHostRun run = RunToTheEnd("--export-refusal-death", "sim.refusaldeath", "airfield.RefusingDrone",
                                             "refuser");

            Assert.That(run.Output,
                        Does.Contain("a handler threw: InvalidOperationException: the refusal callback threw"),
                        run.Ending);
        }

        // A child's Update that throws ends the process, as a C++ child's throw does, reported through the child's own
        // handle.
        [Test]
        [Timeout(180000)]
        public void AChildsUpdateThatThrowsEndsTheProcess()
        {
            HarnessHostRun run = RunToTheEnd("--export-child-update-death", "sim.childupdate",
                                             "airfield.UpdatingParentDrone", "parent");

            Assert.That(run.Output, Does.Contain("update-thrower: InvalidOperationException: the child's update threw"),
                        run.Ending);
        }

        // The host's mode over a pipeline of one drone of that class: the process ended on its own with a status other
        // than 0, before the host could write that it outlived the throw.
        private static HarnessHostRun RunToTheEnd(string mode, string bus, string klass, string name)
        {
            HarnessHostRun run = HarnessHostRun.Of(
                mode, ExportYaml.Pipeline(ExportYaml.DroneEntry(bus, klass, name, "model-" + name, false)),
                "sen-" + mode.TrimStart('-'));
            Assert.That(run.EndingKind, Is.EqualTo(RunEndingKind.EndedOnItsOwn), run.Ending + "\n" + run.Output);
            Assert.That(run.Status, Is.Not.EqualTo(0), run.Ending + "\n" + run.Output);
            Assert.That(run.Output, Does.Not.Contain("still alive"), run.Ending);
            return run;
        }
    }
}
