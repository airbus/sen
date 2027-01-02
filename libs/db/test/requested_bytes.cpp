// === requested_bytes.cpp =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "requested_bytes.h"

// std
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <new>

#if defined(_MSC_VER) || defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
// see isAvailable()
#elif defined(__has_feature)
#  if !__has_feature(address_sanitizer) && !__has_feature(thread_sanitizer) && !__has_feature(memory_sanitizer)
#    define SEN_TEST_COUNTS_REQUESTS
#  endif
#else
#  define SEN_TEST_COUNTS_REQUESTS
#endif

namespace
{

thread_local bool isCounting = false;
thread_local std::size_t largestRequest = 0U;

}  // namespace

namespace sen::db::test
{

RequestedBytes::RequestedBytes() noexcept
{
  largestRequest = 0U;
  isCounting = true;
}

RequestedBytes::~RequestedBytes() noexcept { isCounting = false; }

std::size_t RequestedBytes::get() const noexcept { return largestRequest; }

bool RequestedBytes::isAvailable() noexcept
{
#ifdef SEN_TEST_COUNTS_REQUESTS
  return true;
#else
  return false;
#endif
}

}  // namespace sen::db::test

#ifdef SEN_TEST_COUNTS_REQUESTS

// NOLINTBEGIN(hicpp-no-malloc,cppcoreguidelines-owning-memory)

void* operator new(std::size_t size)
{
  if (isCounting)
  {
    largestRequest = std::max(largestRequest, size);
  }

  void* const memory = std::malloc(size == 0U ? 1U : size);
  if (memory == nullptr)
  {
    throw std::bad_alloc {};
  }
  return memory;
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t /*size*/) noexcept { std::free(memory); }

// NOLINTEND(hicpp-no-malloc,cppcoreguidelines-owning-memory)

#endif
