// === counter_impl.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================
#include "counter_impl.h"

// sen
#include "sen/core/meta/class_type.h"
#include "sen/kernel/component_api.h"

// std
#include <cstdint>

namespace counter_cpp
{

// --8<-- [start:update]
void CounterImpl::update(sen::kernel::RunApi& /*runApi*/)
{
  if (!getRunning() || getValue() >= getLimit())
  {
    return;
  }
  const int32_t next = getValue() + getStep() > getLimit() ? getLimit() : getValue() + getStep();
  setNextValue(next);
  if (next % 10 == 0)
  {
    reachedTen(next);
  }
}
// --8<-- [end:update]

void CounterImpl::resetImpl() { setNextValue(0); }

// --8<-- [start:check]
bool CounterImpl::limitAcceptsSet(int32_t limit) const { return limit >= getValue(); }
// --8<-- [end:check]

SEN_EXPORT_CLASS(CounterImpl)

}  // namespace counter_cpp
