// === ObjectCallTests.cs ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading.Tasks;
using NUnit.Framework;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // A call posted to a real object and its answer read back: setLevel() on one of logmaster's Loggers.
    [TestFixture]
    public sealed class ObjectCallTests
    {
        private static readonly string Yaml = LogmasterConfigYaml("sen_cs_calls", "calls.wire");

        // A call to a real object completes on the caller's runner, the change it causes is delivered there as the
        // property's block, and the event and request entries refuse what the class does not allow.
        [Test]
        [Timeout(120000)]
        public void ACallToARealObjectCompletesOnTheRunner()
        {
            Caller caller = new Caller("caller", AfterLogmaster());

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(caller);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(caller.WaitForFinish(Patience), Is.True,
                                "the caller did not finish: " + string.Join(" | ", caller.Steps));
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }

            string steps = string.Join(" | ", caller.Steps);
            Assert.That(caller.Posted, Is.True, "the call was never posted: " + steps);
            Assert.That(caller.CallStatus, Is.EqualTo(TaskStatus.RanToCompletion),
                        "the call did not run to completion: " + steps);
            Assert.That(caller.Changes, Is.GreaterThan(0),
                        "no change callback arrived for level, so the registration delivered nothing: " + steps);
            Assert.That(caller.CompletionThread, Is.EqualTo(caller.RunnerThreadSeen),
                        "the call's own completion did not run on the component's runner");
            Assert.That(caller.DeliveryThread, Is.EqualTo(caller.RunnerThreadSeen),
                        "the change callback did not run on the component's runner");

            // A changed block is the member id, the value's byte length, then the value itself, which is what
            // the C library's own registration test reads. LogLevel is a u8 and debug is its fifth member.
            byte[] block = caller.Block;
            Assert.That(block.Length, Is.EqualTo(9), "a u8 property's block is the two headers and one byte");
            Assert.That(BitConverter.ToUInt32(block, 0), Is.EqualTo(caller.LevelId), "the block names level first");
            Assert.That(BitConverter.ToUInt32(block, 4), Is.EqualTo(1U), "a u8 value is one byte long");
            Assert.That(block[8], Is.EqualTo((byte)4), "the value carried is debug");

            Assert.That(caller.EventRefusal, Is.EqualTo(SenErrorKind.Refused),
                        "registering for an event the class does not declare");
            Assert.That(caller.RequestRefusal, Is.EqualTo(SenErrorKind.Refused),
                        "requesting a property that is not writable");
        }
    }
}
