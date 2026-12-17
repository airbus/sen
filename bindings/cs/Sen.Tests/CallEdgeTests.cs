// === CallEdgeTests.cs ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System.Threading.Tasks;
using NUnit.Framework;
using Sen.Interop;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // Calls that end with no answer, against a real object: one whose bound expires, one whose caller declines it.
    [TestFixture]
    public sealed class CallEdgeTests
    {
        private static readonly string Yaml = LogmasterConfigYaml("sen_cs_edges", "edges.wire");

        // A call whose bound expires faults with CallFailedException(Deadline), a call whose completion is withheld is
        // canceled, and once the kernel is gone the runtime holds nothing the library could call back into.
        [Test]
        [Timeout(120000)]
        public void ABoundThatExpiresFaultsAndADeclinedCallIsCanceled()
        {
            int before = Handles.Live;
            EdgeCaller caller = new EdgeCaller("edges", AfterLogmaster());

            using (KernelConfig config = KernelConfig.FromYamlString(Yaml))
            {
                config.Add(caller);
                using (Kernel kernel = Kernel.Create(config))
                {
                    kernel.Start();
                    Assert.That(caller.WaitForFinish(Patience), Is.True, "the caller did not finish");
                    kernel.RequestStop(0);
                    Assert.That(JoinWithin(kernel), Is.EqualTo(0));
                }
            }

            Assert.That(caller.Failure, Is.Null, "the component threw: " + caller.Failure);
            Assert.That(caller.NotPosted, Is.Null, "no call was posted");

            Assert.That(caller.Expired.IsCompleted, Is.True, "the expired call never settled");
            Assert.That(caller.Expired.Status, Is.EqualTo(TaskStatus.Faulted), "a bound that expires faults its task");
            Assert.That(caller.Expired.Exception.InnerException,
                        Is.TypeOf<CallFailedException>().With.Property("Reason").EqualTo(CallFailureReason.Deadline),
                        "an expiry reads Deadline");

            Assert.That(caller.Withheld.IsCompleted, Is.True, "the withheld call never settled");
            Assert.That(caller.Withheld.Status, Is.EqualTo(TaskStatus.Canceled),
                        "a declined call is canceled and never faulted, so nothing waits for an observer");

            Assert.That(Handles.Live, Is.EqualTo(before),
                        "the library can still call back into managed objects held for this kernel");
        }
    }
}
