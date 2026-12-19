// === bounded_writer.h ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_BOUNDED_WRITER_H
#define SEN_C_BOUNDED_WRITER_H

// sen
#include "sen/core/io/buffer_writer.h"

// std
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sen::c::impl
{

/// A writer over the caller's buffer that never writes past it and never stops counting: past the cap it
/// hands out scratch instead, so Sen's own writers run to their end and the size they needed is known.
/// The buffer's bytes are unspecified once anything overflowed, as sen.h's buffer convention allows.
class BoundedWriter final: public sen::Writer
{
  SEN_NOCOPY_NOMOVE(BoundedWriter)

public:
  BoundedWriter(uint8_t* buffer, std::size_t capacity) noexcept: buffer_(buffer), capacity_(capacity) {}
  ~BoundedWriter() override = default;

public:  // implements sen::Writer
  [[nodiscard]] uint8_t* advance(std::size_t size) override;
  void reverse(std::size_t size) override;

public:
  /// Bytes handed out so far: the cursor.
  [[nodiscard]] std::size_t written() const noexcept { return written_; }

  /// The most bytes the cursor ever reached: the size the caller's buffer needs.
  [[nodiscard]] std::size_t needed() const noexcept { return highWater_; }

  [[nodiscard]] bool overflowed() const noexcept { return highWater_ > capacity_; }

  /// Writes a little-endian uint32 at an offset handed out earlier, when that slot lies inside the buffer.
  void patchUInt32(std::size_t at, uint32_t value) noexcept;

private:
  uint8_t* buffer_;
  std::size_t capacity_;
  std::size_t written_ = 0U;
  std::size_t highWater_ = 0U;
  std::vector<uint8_t> scratch_;
};

}  // namespace sen::c::impl

#endif  // SEN_C_BOUNDED_WRITER_H
