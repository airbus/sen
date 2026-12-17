// === counter_impl.h ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================
#pragma once

// sen
#include "sen/kernel/component_api.h"

// generated code
#include "stl/counter_model/counter.stl.h"

namespace counter_cpp
{

// The counter model in C++: while it runs, the value grows by the step each cycle, up to the limit.
class CounterImpl: public counter_model::CounterBase
{
public:
  SEN_NOCOPY_NOMOVE(CounterImpl)

  using counter_model::CounterBase::CounterBase;
  ~CounterImpl() override = default;

public:
  void update(sen::kernel::RunApi& runApi) override;

protected:
  void resetImpl() override;
  [[nodiscard]] bool limitAcceptsSet(int32_t limit) const override;
};

}  // namespace counter_cpp
