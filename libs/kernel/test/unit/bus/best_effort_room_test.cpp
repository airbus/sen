// === best_effort_room_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "bus/util.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/obj/detail/native_object_impl.h"
#include "sen/kernel/transport.h"

// gtest
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>

namespace
{

using sen::kernel::maxBestEffortMessageSize;

/// The best-effort blocks of one cycle, as the kernel fills them.
class BestEffortBlocks
{
public:
  void write(uint32_t id, const std::string& value)
  {
    auto provider = [this](std::size_t size)
    { return sen::kernel::impl::getBestEffortBuffer(*pool_, current_, blocks_, size); };
    sen::impl::writePropertyToStream<std::string>(id, value, provider);
  }

  [[nodiscard]] std::size_t getCount() const noexcept { return blocks_.size(); }

private:
  std::shared_ptr<sen::FixedMemoryBlockPool<maxBestEffortMessageSize>> pool_ =
    sen::FixedMemoryBlockPool<maxBestEffortMessageSize>::make();
  sen::kernel::BestEffortBlockPtr current_;
  sen::kernel::BestEffortBufferList blocks_;
};

}  // namespace

/// @test
/// Two best-effort values that together overflow one block go in two.
/// @requirements(SEN-369)
TEST(BestEffortRoom, TwoLargeValuesGoInTwoBlocks)
{
  const std::string value(maxBestEffortMessageSize / 2U, 'x');
  BestEffortBlocks blocks;
  blocks.write(1U, value);
  blocks.write(2U, value);

  EXPECT_EQ(blocks.getCount(), 2U);
}

/// @test
/// A best-effort value larger than a block is refused, and the error says why.
/// @requirements(SEN-369)
TEST(BestEffortRoom, AValueLargerThanABlockIsRefused)
{
  const std::string value(maxBestEffortMessageSize, 'x');
  BestEffortBlocks blocks;

  try
  {
    blocks.write(1U, value);
    FAIL() << "a value larger than a block was taken";
  }
  catch (const std::exception& error)
  {
    EXPECT_NE(std::string(error.what()).find("cannot fit data into a best-effort message"), std::string::npos);
  }
}
