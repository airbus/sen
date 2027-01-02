// === requested_bytes.h ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_DB_TEST_REQUESTED_BYTES_H
#define SEN_LIBS_DB_TEST_REQUESTED_BYTES_H

// sen
#include "sen/core/base/compiler_macros.h"

// std
#include <cstddef>

namespace sen::db::test
{

/// Counts the bytes that the calling thread asks for while this object lives. One at a time in each thread.
class RequestedBytes final
{
  SEN_NOCOPY_NOMOVE(RequestedBytes)

public:
  RequestedBytes() noexcept;
  ~RequestedBytes() noexcept;

public:
  /// The bytes of the largest single request so far. Always 0 where isAvailable() is false.
  [[nodiscard]] std::size_t get() const noexcept;

  /// False under a sanitizer, which needs its own operator new, and on Windows, where each library has its own.
  [[nodiscard]] static bool isAvailable() noexcept;
};

}  // namespace sen::db::test

#endif  // SEN_LIBS_DB_TEST_REQUESTED_BYTES_H
