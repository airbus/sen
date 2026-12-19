// === calculator_impl.cpp =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================
#include "calculator_impl.h"

// sen
#include "sen/core/meta/class_type.h"
#include "sen/kernel/component_api.h"

// std
#include <cstdint>
#include <future>
#include <stdexcept>
#include <utility>

namespace calculator_cpp
{

namespace
{

[[nodiscard]] uint64_t fibonacciOf(uint32_t n)
{
  uint64_t previous = 0U;
  uint64_t current = 1U;
  for (uint32_t i = 0U; i < n; ++i)
  {
    const uint64_t next = previous + current;
    previous = current;
    current = next;
  }
  return previous;
}

}  // namespace

// --8<-- [start:update]
void CalculatorImpl::update(sen::kernel::RunApi& /*runApi*/)
{
  if (waiting_.empty())
  {
    return;
  }
  auto [n, promise] = std::move(waiting_.front());
  waiting_.pop_front();
  promise.set_value(fibonacciOf(n));
}
// --8<-- [end:update]

float64_t CalculatorImpl::addImpl(float64_t a, float64_t b)
{
  setNextCurrent(a + b);
  return a + b;
}

// --8<-- [start:divide]
float64_t CalculatorImpl::divideImpl(float64_t a, float64_t b)
{
  if (b == 0.0)
  {
    divisionByZero();
    throw std::runtime_error("division by zero");
  }
  setNextCurrent(a / b);
  return a / b;
}
// --8<-- [end:divide]

// --8<-- [start:fibonacci]
void CalculatorImpl::fibonacciImpl(uint32_t n, std::promise<uint64_t>&& promise)
{
  waiting_.emplace_back(n, std::move(promise));
}
// --8<-- [end:fibonacci]

SEN_EXPORT_CLASS(CalculatorImpl)

}  // namespace calculator_cpp
