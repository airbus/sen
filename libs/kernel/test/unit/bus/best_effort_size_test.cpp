// === best_effort_size_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "bus/util.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/io/output_stream.h"
#include "sen/kernel/transport.h"

// gtest
#include <gtest/gtest.h>

// std
#include <array>
#include <cstddef>

/// @test
/// A best-effort block filled byte by byte, with the kernel's update header and the transport's own, fits in one IPv4
/// datagram.
/// @requirements(SEN-369)
TEST(BestEffortSize, AFullBlockWithItsHeadersFitsInOneDatagram)
{
  constexpr std::size_t ipv4DatagramSize = 65507U;  // the largest UDP payload over IPv4
  constexpr std::size_t headersSize = 17U + 8U;     // the kernel's update header, then ether's

  auto pool = sen::FixedMemoryBlockPool<sen::kernel::maxBestEffortMessageSize>::make();
  sen::kernel::BestEffortBlockPtr current;
  sen::kernel::BestEffortBufferList blocks;
  while (blocks.size() < 2U)
  {
    auto writer = sen::kernel::impl::getBestEffortBuffer(*pool, current, blocks, 1U);
    sen::OutputStream out(writer);
    out.writeUInt8(0U);
  }

  EXPECT_LE(blocks.front()->size() + headersSize, ipv4DatagramSize);
}

/// @test
/// A value too large to share one datagram with others goes in a block of its own, and is not refused.
/// @requirements(SEN-369)
TEST(BestEffortSize, ALargeValueGoesInABlockOfItsOwn)
{
  constexpr std::size_t largeSize = 65500U;  // past what a block is filled to, below what is refused

  auto pool = sen::FixedMemoryBlockPool<sen::kernel::maxBestEffortMessageSize>::make();
  sen::kernel::BestEffortBlockPtr current;
  sen::kernel::BestEffortBufferList blocks;
  const std::array<std::size_t, 2> sizes {1U, largeSize};
  for (const auto size: sizes)
  {
    auto writer = sen::kernel::impl::getBestEffortBuffer(*pool, current, blocks, size);
    sen::OutputStream out(writer);
    for (std::size_t i = 0U; i < size; ++i)
    {
      out.writeUInt8(0U);
    }
  }

  ASSERT_EQ(blocks.size(), 2U);
  EXPECT_EQ(blocks.back()->size(), largeSize);
}
