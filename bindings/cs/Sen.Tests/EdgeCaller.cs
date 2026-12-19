// === EdgeCaller.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Threading;
using System.Threading.Tasks;
using Sen.Interop;

namespace Sen.Tests
{
    // Calls that end without an answer, because their bound expires or their caller declines the completion.
    // Both are posted against a real object, and both settle on the runner.
    internal sealed class EdgeCaller : Component
    {
        private const int MemberMethod = 2;
        private const byte Debug = 4;

        // The answer takes about half a second, so a five-millisecond bound expires long before it.
        private static readonly Duration TooSoon = new Duration(5000000L);

        private readonly ManualResetEventSlim finished_ = new ManualResetEventSlim(false);
        private readonly LoggerFinder finder_;
        private Task expired_;
        private Task withheld_;
        private int cycles_;
        private RunContext context_;

        internal EdgeCaller(string name, ComponentOptions options)
            : base(name, options)
        {
            finder_ = new LoggerFinder(this);
        }

        /// <summary>What the component's cycle threw, or null. Read once the caller has finished.</summary>
        internal Exception Failure { get; private set; }

        /// <summary>Why the caller finished without posting; null when it posted. Read once it has finished.</summary>
        internal string NotPosted { get; private set; }

        internal Task Expired { get { return expired_; } }

        internal Task Withheld { get { return withheld_; } }

        internal bool WaitForFinish(TimeSpan patience)
        {
            return finished_.Wait(patience);
        }

        protected override void OnRunStarting(RunContext context)
        {
            context_ = context;
        }

        protected override void OnCycle(Cycle cycle)
        {
            if (finished_.IsSet)
            {
                return;
            }
            cycles_++;
            try
            {
                if (expired_ == null && !Post())
                {
                    if (finder_.Refused || cycles_ >= LoggerFinder.CycleBudget)
                    {
                        NotPosted = "no object to call within " + cycles_ + " cycles: " + finder_.SubscriptionStatus
                                    + " " + finder_.LastRefusal;
                        finished_.Set();
                    }
                    return;
                }
                if ((expired_.IsCompleted && withheld_.IsCompleted) || cycles_ >= LoggerFinder.CycleBudget)
                {
                    finished_.Set();
                }
            }
            catch (Exception e)
            {
                Failure = e;
                finished_.Set();
            }
        }

        private bool Post()
        {
            IntPtr obj = finder_.TrySubscribe() && finder_.Count() > 0 ? finder_.ObjectAt(0U) : IntPtr.Zero;
            uint setLevelId;
            if (obj == IntPtr.Zero
                || NativeApi.MemberId(MemberMethod, Memory.NulTerminatedUtf8("setLevel"), out setLevelId) != Status.Ok)
            {
                return false;
            }
            NativeApi api = NativeApi;
            expired_ = ObjectCalls.Call(api, obj, setLevelId, new byte[] { Debug }, Deadline.Of(TooSoon));
            withheld_ = ObjectCalls.Call(api, obj, setLevelId, new byte[] { Debug }, Deadline.Default);
            context_.Withhold(withheld_);
            return true;
        }

        protected override void OnRunEnded()
        {
            finder_.Release();
        }
    }
}
