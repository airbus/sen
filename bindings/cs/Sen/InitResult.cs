// === InitResult.cs ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

namespace Sen
{
    /// <summary>
    /// What OnInit answers, as C++'s PassResult: <see cref="Done"/>, or <see cref="Delay"/> to be called again later,
    /// as C++'s done() and delay(time). A component that cannot initialise throws instead, which fails the start.
    /// </summary>
    public readonly struct InitResult
    {
        private InitResult(bool done, Duration retryAfter)
        {
            IsDone = done;
            RetryAfter = retryAfter;
        }

        internal bool IsDone { get; }

        internal Duration RetryAfter { get; }

        /// <summary>The component is initialised.</summary>
        public static InitResult Done
        {
            get { return new InitResult(true, default); }
        }

        /// <summary>Not initialised yet: OnInit is called again once the time given has passed.</summary>
        /// <param name="retryAfter">
        /// How long Sen waits before it calls OnInit again; a negative one counts as zero.
        /// </param>
        /// <returns>The answer that asks to be called again after <paramref name="retryAfter"/>.</returns>
        public static InitResult Delay(Duration retryAfter)
        {
            return new InitResult(false, retryAfter);
        }
    }
}
