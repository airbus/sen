// === TestLibrary.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using NUnit.Framework;
using Sen.Interop;

namespace Sen.Tests
{
    // Where the C library is for this run: SEN_C_LIBRARY, which the build tree sets from the sen_c target.
    internal static class TestLibrary
    {
        internal static string Path
        {
            get
            {
                string path = Environment.GetEnvironmentVariable(Library.EnvironmentVariable);
                if (string.IsNullOrEmpty(path))
                {
                    Assert.Fail(Library.EnvironmentVariable + " is not set; the tests need the built sen_c library's path");
                }
                return path;
            }
        }
    }
}
