// === calculator_impl.h ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================
#pragma once

// sen
#include "sen/kernel/component_api.h"

// generated code
#include "stl/calculator_model/calculator.stl.h"

// std
#include <cstdint>
#include <deque>
#include <future>
#include <utility>

namespace calculator_cpp
{

// The calculator model in C++. A Fibonacci call waits for the next cycle, which answers one waiting call.
class CalculatorImpl: public calculator_model::CalculatorBase
{
public:
  SEN_NOCOPY_NOMOVE(CalculatorImpl)

  using calculator_model::CalculatorBase::CalculatorBase;
  ~CalculatorImpl() override = default;

public:
  void update(sen::kernel::RunApi& runApi) override;

protected:
  float64_t addImpl(float64_t a, float64_t b) override;
  float64_t divideImpl(float64_t a, float64_t b) override;
  void fibonacciImpl(uint32_t n, std::promise<uint64_t>&& promise) override;

private:
  std::deque<std::pair<uint32_t, std::promise<uint64_t>>> waiting_;
};

}  // namespace calculator_cpp
