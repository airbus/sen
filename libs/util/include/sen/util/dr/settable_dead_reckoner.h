// === settable_dead_reckoner.h ========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_UTIL_DR_SETTABLE_DEAD_RECKONER_H
#define SEN_UTIL_DR_SETTABLE_DEAD_RECKONER_H

#include "dead_reckoner.h"
#include "detail/settable_dead_reckoner_impl.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/util/dr/algorithms.h"

// std
#include <cmath>

namespace sen::util
{

/// \addtogroup dr
/// @{

//--------------------------------------------------------------------------------------------------------------
// Types
//--------------------------------------------------------------------------------------------------------------

// --8<-- [start:dr_threshold]
/// How far the extrapolation may drift from the data before the Spatial is written: a distance per axis and an angle
/// between orientations, both compared in ECEF. The reference system selects which algorithm family the written
/// Spatial is tagged with, not the frame of the comparison.
struct DrThreshold
{
  LengthMeters distanceThreshold {1.0};
  AngleRadians orientationThreshold {0.05f};
  ReferenceSystem referenceSystem {ReferenceSystem::world};
};
// --8<-- [end:dr_threshold]

/// Allows the user to get the extrapolated situation of an object and to set the Spatial when the error of the
/// extrapolation exceeds a configurable threshold.
template <typename T>
/// @tparam T rpr::BaseEntityBase or a subclass of it
class SettableDeadReckoner: public DeadReckonerTemplateBase<T>
{
public:
  SEN_NOCOPY_NOMOVE(SettableDeadReckoner)

public:
  explicit SettableDeadReckoner(T& object, DrThreshold thresholds = {});
  ~SettableDeadReckoner() override = default;

public:
  using Parent = DeadReckonerTemplateBase<T>;
  using SpatialVariant = typename Parent::SpatialVariant;
  using StaticSpatial = typename Parent::StaticSpatial;
  using FpsSpatial = typename Parent::FpsSpatial;
  using RpsSpatial = typename Parent::RpsSpatial;
  using RvsSpatial = typename Parent::RvsSpatial;
  using FvsSpatial = typename Parent::FvsSpatial;
  using RprLocation = typename Parent::RprLocation;
  using RprOrientation = typename Parent::RprOrientation;
  using RprVelocity = typename Parent::RprVelocity;
  using RprAcceleration = typename Parent::RprAcceleration;
  using RprAngularVelocity = typename Parent::RprAngularVelocity;

public:
  /// Returns a mutable reference to the RPR object whose position is extrapolated
  [[nodiscard]] T& object() noexcept;

  /// Returns a constant reference to the RPR object whose position is extrapolated
  [[nodiscard]] const T& object() const noexcept;

public:
  /// Updates the spatial property of the object when the extrapolation error exceeds the threshold.
  /// Returns true if the spatial was updated.
  bool setSpatial(const Situation& situation);

  /// Updates the spatial property of the object from a Geodetic Situation input when the extrapolation
  /// error exceeds the threshold. Returns true if the spatial was updated.
  bool setSpatial(const GeodeticSituation& situation);

  /// Directly sets the frozen state of the object's spatial to true/false. The timestamp is needed to coherently
  /// apply the new frozen state to the current extrapolated situation.
  void setFrozen(sen::TimeStamp timeStamp, bool value);

private:
  /// Returns the spatial corresponding to the Situation given as input. The type of spatial is automatically
  /// selected given the reference system received in the threshold config and the dynamics of the entity
  SpatialVariant toSpatialVariant(const Situation& situation, const DrThreshold& threshold);

private:
  T& obj_;
  sen::TimeStamp lastTimeStamp_;
  DrThreshold threshold_;
  const f64 orientationThresholdCos;  // constant used to determine if the orientation threshold has been exceeded
};

/// @}

//-------------------------------------------------------------------------------------------------------------------
// Inline implementation
//-------------------------------------------------------------------------------------------------------------------

template <typename T>
inline SettableDeadReckoner<T>::SettableDeadReckoner(T& object, DrThreshold thresholds)
  : obj_ {object}
  , threshold_ {thresholds}
  , orientationThresholdCos {cos(static_cast<f64>(threshold_.orientationThreshold) * 0.5)}
{
}

template <typename T>
inline T& SettableDeadReckoner<T>::object() noexcept
{
  return obj_;
}

template <typename T>
inline const T& SettableDeadReckoner<T>::object() const noexcept
{
  return obj_;
}

template <typename T>
inline bool SettableDeadReckoner<T>::setSpatial(const Situation& situation)
{
  const auto extrapolation = Parent::extrapolate(obj_.getSpatial(), situation.timeStamp, lastTimeStamp_);
  if (exceedsThreshold(situation.worldLocation,
                       situation.orientation,
                       extrapolation.worldLocation,
                       extrapolation.orientation,
                       threshold_.distanceThreshold,
                       orientationThresholdCos))
  {
    lastTimeStamp_ = situation.timeStamp;
    obj_.setNextSpatial(toSpatialVariant(situation, threshold_));
    return true;
  }

  return false;
}

template <typename T>
inline bool SettableDeadReckoner<T>::setSpatial(const GeodeticSituation& situation)
{
  // translate input geodetic situation to standard reference system
  const auto ecefPosition = impl::toEcef(situation.worldLocation);
  const auto ecefOrientation = impl::nedToEcef(situation.orientation, situation.worldLocation);
  const auto extrapolation = Parent::extrapolate(obj_.getSpatial(), situation.timeStamp, lastTimeStamp_);
  if (exceedsThreshold(ecefPosition,
                       ecefOrientation,
                       extrapolation.worldLocation,
                       extrapolation.orientation,
                       threshold_.distanceThreshold,
                       orientationThresholdCos))
  {
    lastTimeStamp_ = situation.timeStamp;
    obj_.setNextSpatial(toSpatialVariant(
      impl::toSituation(situation, ecefPosition, ecefOrientation, threshold_.referenceSystem), threshold_));
    return true;
  }

  return false;
}

template <typename T>
inline void SettableDeadReckoner<T>::setFrozen(sen::TimeStamp timeStamp, bool value)
{
  auto situation = Parent::extrapolate(obj_.getNextSpatial(), timeStamp, lastTimeStamp_);
  if (situation.isFrozen == value)
  {
    return;
  }

  situation.isFrozen = value;
  lastTimeStamp_ = timeStamp;

  obj_.setNextSpatial(toSpatialVariant(situation, threshold_));
}

template <typename T>
inline typename SettableDeadReckoner<T>::SpatialVariant SettableDeadReckoner<T>::toSpatialVariant(
  const Situation& situation,
  const DrThreshold& threshold)
{
  const auto location = impl::toRpr<RprLocation>(situation.worldLocation);
  const auto orientation = impl::toRpr<RprOrientation>(situation.orientation);
  const auto velocity = impl::toRpr<RprVelocity>(situation.velocityVector);
  const auto acceleration = impl::toRpr<RprAcceleration>(situation.accelerationVector);
  const auto angularVelocity = impl::toRpr<RprAngularVelocity>(situation.angularVelocity);

  switch (classify(situation, threshold.referenceSystem))
  {
    case SpatialAlgorithm::drStatic:
      return SpatialVariant {std::in_place_index<static_cast<size_t>(SpatialAlgorithm::drStatic)>,
                             StaticSpatial {location, situation.isFrozen, orientation}};
    case SpatialAlgorithm::drFPW:
      return SpatialVariant {std::in_place_index<static_cast<size_t>(SpatialAlgorithm::drFPW)>,
                             FpsSpatial {location, situation.isFrozen, orientation, velocity}};
    case SpatialAlgorithm::drFPB:
      return SpatialVariant {std::in_place_index<static_cast<size_t>(SpatialAlgorithm::drFPB)>,
                             FpsSpatial {location, situation.isFrozen, orientation, velocity}};
    case SpatialAlgorithm::drRPW:
      return SpatialVariant {std::in_place_index<static_cast<size_t>(SpatialAlgorithm::drRPW)>,
                             RpsSpatial {location, situation.isFrozen, orientation, velocity, angularVelocity}};
    case SpatialAlgorithm::drRPB:
      return SpatialVariant {std::in_place_index<static_cast<size_t>(SpatialAlgorithm::drRPB)>,
                             RpsSpatial {location, situation.isFrozen, orientation, velocity, angularVelocity}};
    case SpatialAlgorithm::drFVW:
      return SpatialVariant {std::in_place_index<static_cast<size_t>(SpatialAlgorithm::drFVW)>,
                             FvsSpatial {location, situation.isFrozen, orientation, velocity, acceleration}};
    case SpatialAlgorithm::drFVB:
      return SpatialVariant {std::in_place_index<static_cast<size_t>(SpatialAlgorithm::drFVB)>,
                             FvsSpatial {location, situation.isFrozen, orientation, velocity, acceleration}};
    case SpatialAlgorithm::drRVW:
      return SpatialVariant {
        std::in_place_index<static_cast<size_t>(SpatialAlgorithm::drRVW)>,
        RvsSpatial {location, situation.isFrozen, orientation, velocity, acceleration, angularVelocity}};
    case SpatialAlgorithm::drRVB:
      return SpatialVariant {
        std::in_place_index<static_cast<size_t>(SpatialAlgorithm::drRVB)>,
        RvsSpatial {location, situation.isFrozen, orientation, velocity, acceleration, angularVelocity}};
    default:
      SEN_UNREACHABLE();
  }
}

}  // namespace sen::util

#endif  // SEN_UTIL_DR_SETTABLE_DEAD_RECKONER_H
