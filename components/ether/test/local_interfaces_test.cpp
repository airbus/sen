// === local_interfaces_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "util.h"

// generated code
#include "stl/configuration.stl.h"

// google test
#include <gtest/gtest.h>

namespace sen::components::ether
{

/// @test
/// Every local interface has a name and an address that others can connect to.
TEST(LocalInterfaces, EachHasANameAndAnAddress)
{
  TcpDiscovery discovery {};
  discovery.allowVirtualInterfaces = true;
  Configuration config {};
  config.discovery = discovery;

  const auto interfaces = getLocalInterfaces(config);
  if (interfaces.empty())
  {
    GTEST_SKIP() << "this machine has no network card";
  }
  for (const auto& entry: interfaces)
  {
    EXPECT_FALSE(entry.deviceName.empty());
    EXPECT_FALSE(entry.address.is_unspecified());
  }
}

}  // namespace sen::components::ether
