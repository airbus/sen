// === MonoStub.cs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// Mono's entry, compiled by mcs against the scenario Roslyn built.
public static class MonoStub
{
    public static int Main()
    {
        return Sen.Mono.Scenario.Program.Run();
    }
}
