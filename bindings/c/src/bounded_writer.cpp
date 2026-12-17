// === bounded_writer.cpp ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "bounded_writer.h"

// std
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace sen::c::impl
{

uint8_t* BoundedWriter::advance(std::size_t size)
{
  const std::size_t at = written_;
  written_ += size;
  highWater_ = std::max(highWater_, written_);

  if (written_ <= capacity_)
  {
    return buffer_ + at;  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
  }

  // Past the cap, or straddling it: the whole write goes to scratch and the buffer's bytes from here on
  // are unspecified. Nothing reads the scratch back, so one area serves every overflowing write.
  if (scratch_.size() < std::max<std::size_t>(size, 1U))
  {
    scratch_.resize(std::max<std::size_t>(size, 1U));
  }
  return scratch_.data();
}

void BoundedWriter::reverse(std::size_t size) { written_ = size > written_ ? 0U : written_ - size; }

void BoundedWriter::patchUInt32(std::size_t at, uint32_t value) noexcept
{
  if (at > capacity_ || capacity_ - at < 4U)
  {
    return;
  }

  // Byte by byte, so the patch is little-endian on every host as the encoding is.
  buffer_[at] = static_cast<uint8_t>(value & 0xffU);                // NOLINT
  buffer_[at + 1U] = static_cast<uint8_t>((value >> 8U) & 0xffU);   // NOLINT
  buffer_[at + 2U] = static_cast<uint8_t>((value >> 16U) & 0xffU);  // NOLINT
  buffer_[at + 3U] = static_cast<uint8_t>((value >> 24U) & 0xffU);  // NOLINT
}

}  // namespace sen::c::impl
