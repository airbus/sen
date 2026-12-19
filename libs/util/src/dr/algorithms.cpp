// === algorithms.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/util/dr/algorithms.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/timestamp.h"
#include "sen/util/dr/detail/dead_reckoner_impl.h"
#include "sen/util/dr/detail/settable_dead_reckoner_impl.h"

// implementation
#include "utils.h"

// std
#include <algorithm>

namespace sen::util
{

namespace
{

// ----------------------------------------------------------------------------------------------------------
// Helpers
// ----------------------------------------------------------------------------------------------------------

/// Returns the same situation with its TimeStamp updated to time
[[nodiscard]] Situation updateTimeStamp(const Situation& value, sen::TimeStamp time) noexcept
{
  Situation result {value};
  result.timeStamp = time;
  return result;
}

}  // namespace

Situation drFpw(const Situation& value, sen::TimeStamp time) noexcept
{
  return value.isFrozen ? updateTimeStamp(value, time)
                        : Situation {false,
                                     time,
                                     extrapolateLocationWorld(value, time - value.timeStamp),
                                     value.orientation,
                                     value.velocityVector};
}

Situation drFpb(const Situation& value, sen::TimeStamp time) noexcept
{
  return value.isFrozen ? updateTimeStamp(value, time)
                        : Situation {false,
                                     time,
                                     extrapolateLocationBody(value, time - value.timeStamp),
                                     value.orientation,
                                     value.velocityVector};
}

Situation drRpw(const Situation& value, sen::TimeStamp time) noexcept
{
  const auto delta = time - value.timeStamp;

  return value.isFrozen ? updateTimeStamp(value, time)
                        : Situation {false,
                                     time,
                                     extrapolateLocationWorld(value, delta),
                                     extrapolateOrientation(value.orientation, delta, value.angularVelocity),
                                     value.velocityVector,
                                     value.angularVelocity};
}

Situation drRpb(const Situation& value, sen::TimeStamp time) noexcept
{
  const auto delta = time - value.timeStamp;

  return value.isFrozen ? updateTimeStamp(value, time)
                        : Situation {false,
                                     time,
                                     extrapolateLocationBody(value, delta),
                                     extrapolateOrientation(value.orientation, delta, value.angularVelocity),
                                     value.velocityVector,
                                     value.angularVelocity};
}

Situation drRvw(const Situation& value, sen::TimeStamp time) noexcept
{
  const auto delta = time - value.timeStamp;

  return value.isFrozen ? updateTimeStamp(value, time)
                        : Situation {false,
                                     time,
                                     extrapolateLocationWorld(value, delta),
                                     extrapolateOrientation(value.orientation, delta, value.angularVelocity),
                                     value.velocityVector,
                                     value.angularVelocity,
                                     value.accelerationVector};
}

Situation drRvb(const Situation& value, sen::TimeStamp time) noexcept
{
  const auto delta = time - value.timeStamp;

  return value.isFrozen ? updateTimeStamp(value, time)
                        : Situation {false,
                                     time,
                                     extrapolateLocationBody(value, delta),
                                     extrapolateOrientation(value.orientation, delta, value.angularVelocity),
                                     extrapolateVelocity(value.velocityVector, value.accelerationVector, delta),
                                     value.angularVelocity,
                                     value.accelerationVector};
}

Situation drFvw(const Situation& value, sen::TimeStamp time) noexcept
{
  const auto delta = time - value.timeStamp;

  return value.isFrozen ? updateTimeStamp(value, time)
                        : Situation {false,
                                     time,
                                     extrapolateLocationWorld(value, delta),
                                     extrapolateOrientation(value.orientation, delta, value.angularVelocity),
                                     extrapolateVelocity(value.velocityVector, value.accelerationVector, delta),
                                     value.angularVelocity,
                                     value.accelerationVector};
}

Situation drFvb(const Situation& value, sen::TimeStamp time) noexcept
{
  const auto delta = time - value.timeStamp;

  return value.isFrozen ? updateTimeStamp(value, time)
                        : Situation {false,
                                     time,
                                     extrapolateLocationBody(value, delta),
                                     value.orientation,
                                     extrapolateVelocity(value.velocityVector, value.accelerationVector, delta),
                                     {},
                                     value.accelerationVector};
}

// Situation-level functions, which the reckoners call too: code holding a Situation gets the same arithmetic
// without a reckoner and without a model type.

bool isBodyReferenced(SpatialAlgorithm algorithm) noexcept
{
  return std::find(bodyAlgorithms.begin(), bodyAlgorithms.end(), algorithm) != bodyAlgorithms.end();
}

Situation extrapolate(SpatialAlgorithm algorithm, const Situation& value, sen::TimeStamp time)
{
  switch (algorithm)
  {
    case SpatialAlgorithm::drRVW:
      return drRvw(value, time);
    case SpatialAlgorithm::drFVW:
      return drFvw(value, time);
    case SpatialAlgorithm::drFPW:
      return drFpw(value, time);
    case SpatialAlgorithm::drRPW:
      return drRpw(value, time);
    case SpatialAlgorithm::drRVB:
      return drRvb(value, time);
    case SpatialAlgorithm::drFVB:
      return drFvb(value, time);
    case SpatialAlgorithm::drFPB:
      return drFpb(value, time);
    case SpatialAlgorithm::drRPB:
      return drRpb(value, time);
    case SpatialAlgorithm::drStatic:
      return {value.isFrozen, time, value.worldLocation, value.orientation};
    default:
      SEN_UNREACHABLE();
  }
}

bool smooth(Situation& state, const Situation& update, const DrConfig& config)
{
  // do not smooth when frozen, for long differences in time or distance, or with an interval that cannot step
  if (update.isFrozen || update.timeStamp - state.timeStamp > config.maxDeltaTime ||
      impl::computeDistance(state.worldLocation, update.worldLocation) > config.maxDistance ||
      config.smoothingInterval.getNanoseconds() <= 0)
  {
    state = update;
    return false;
  }

  impl::smoothImpl(state, update, config);
  return true;
}

SpatialAlgorithm classify(const Situation& situation, ReferenceSystem referenceSystem)
{
  const auto moving = impl::isMoving(situation.velocityVector);
  const auto accelerating = impl::isAccelerating(situation.accelerationVector);
  const auto rotating = impl::isRotating(situation.angularVelocity);

  // A static spatial carries no angular velocity, so an entity turning on the spot must not take it.
  if (!moving && !accelerating && !rotating)
  {
    return SpatialAlgorithm::drStatic;
  }

  const auto isWorld = referenceSystem == ReferenceSystem::world;

  // not accelerating; a motionless entity has already gone to the static case
  if (!accelerating)
  {
    if (!rotating)
    {
      return isWorld ? SpatialAlgorithm::drFPW : SpatialAlgorithm::drFPB;
    }
    return isWorld ? SpatialAlgorithm::drRPW : SpatialAlgorithm::drRPB;
  }

  if (!rotating)
  {
    return isWorld ? SpatialAlgorithm::drFVW : SpatialAlgorithm::drFVB;
  }
  return isWorld ? SpatialAlgorithm::drRVW : SpatialAlgorithm::drRVB;
}

bool exceedsThreshold(const Location& location,
                      const Orientation& orientation,
                      const Location& extrapolatedLocation,
                      const Orientation& extrapolatedOrientation,
                      f64 distanceThreshold,
                      f64 orientationThresholdCos)
{
  return impl::maxDistanceExceeded(location, extrapolatedLocation, distanceThreshold) ||
         impl::maxRotationExceeded(orientation, extrapolatedOrientation, orientationThresholdCos);
}

GeodeticSituation toGeodeticSituation(SpatialAlgorithm algorithm, const Situation& value)
{
  if (!isBodyReferenced(algorithm))
  {
    return impl::toGeodeticSituation(value);
  }

  const auto geoLocation = impl::toLla(value.worldLocation);
  const auto nedOrientation = impl::ecefToNed(value.orientation, geoLocation);
  return {value.isFrozen,
          value.timeStamp,
          geoLocation,
          nedOrientation,
          impl::bodyToNed(value.velocityVector, nedOrientation),
          value.angularVelocity,
          impl::bodyToNed(value.accelerationVector, nedOrientation),
          value.angularAcceleration};
}

Situation toSituation(const GeodeticSituation& value, ReferenceSystem referenceSystem)
{
  return impl::toSituation(
    value, impl::toEcef(value.worldLocation), impl::nedToEcef(value.orientation, value.worldLocation), referenceSystem);
}

}  // namespace sen::util
