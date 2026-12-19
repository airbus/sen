// === drone_impl.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "drone_impl.h"

// generated code
#include "stl/airfield.stl.h"

// sen
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/class_type.h"

// std
#include <string>
#include <tuple>

namespace airfield
{

bool DroneImpl::cruiseSpeedAcceptsSet(Speed val) const
{
  ++requestsSeen_;
  const bool accepted = val.get() <= hookLimit;
  if (!accepted)
  {
    ++requestsRefused_;
  }
  return accepted;
}

std::string DroneImpl::describeImpl(const std::string& prefix, bool fixed) const
{
  return prefix + getModel() + (fixed ? " (fixed)" : "") + " (c++)";
}

bool DroneImpl::takeOffImpl(sen::TimeStamp at)
{
  std::ignore = at;
  setNextState(FlightState::airborne);
  return true;
}

SEN_EXPORT_CLASS(DroneImpl)

}  // namespace airfield
