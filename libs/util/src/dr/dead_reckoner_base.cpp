// === dead_reckoner_base.cpp ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/util/dr/detail/dead_reckoner_base.h"

// sen
#include "sen/core/base/timestamp.h"
#include "sen/util/dr/algorithms.h"

// std
#include <utility>

namespace sen::util
{

DeadReckonerBase::DeadReckonerBase(DrConfig config): config_ {std::move(config)} {}

Situation DeadReckonerBase::situation(sen::TimeStamp timeStamp)
{
  if (!isSituationCached(timeStamp))
  {
    const auto update = extrapolate(config_.algorithm, lastSituation_, timeStamp);
    // Smoothing is only available for world centered algorithms, as in DeadReckoner.
    setCachedSituation(isBodyReferenced(config_.algorithm) ? update : smoothIfEnabled(update));
  }

  return cachedSituation_;
}

GeodeticSituation DeadReckonerBase::geodeticSituation(sen::TimeStamp timeStamp)
{
  if (!isGeodeticSituationCached(timeStamp))
  {
    setCachedGeodeticSituation(sen::util::toGeodeticSituation(config_.algorithm, situation(timeStamp)));
  }

  return cachedGeodeticSituation_;
}

void DeadReckonerBase::updateSituation(const Situation& value)
{
  lastSituation_ = value;
  invalidateCache();
}

void DeadReckonerBase::updateGeodeticSituation(const GeodeticSituation& value)
{
  lastSituation_ =
    sen::util::toSituation(value, isBodyReferenced(config_.algorithm) ? ReferenceSystem::body : ReferenceSystem::world);
  invalidateCache();
}

const DrConfig& DeadReckonerBase::getConfig() const noexcept { return config_; }

void DeadReckonerBase::setConfig(const DrConfig& config) { config_ = config; }

const Situation& DeadReckonerBase::getSmoothSituation() const noexcept { return smoothSituation_; }

const Situation& DeadReckonerBase::smoothIfEnabled(const Situation& update)
{
  // The walk costs around 250 ns per fresh query; see dead_reckoner_benchmark.
  if (!config_.smoothing)
  {
    return update;
  }

  smooth(update);
  return smoothSituation_;
}

void DeadReckonerBase::smooth(const Situation& update) { sen::util::smooth(smoothSituation_, update, config_); }

}  // namespace sen::util
