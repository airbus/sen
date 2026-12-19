// === fleet.cpp =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// generated code
#include "netn/netn-physical.xml.h"
#include "rpr/rpr-base_v2.0.xml.h"
#include "stl/harness.stl.h"

// harness
#include "document.h"
#include "drone_impl.h"
#include "netn_values.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component_api.h"

// std
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace harness
{

namespace
{

// The generated base is the whole owner: no method to implement, no hook to refuse with.
using NetnAircraft = netn::NETNAircraftBase<>;

static_assert(acceptedSpeed <= airfield::DroneImpl::hookLimit && ownerRefusedSpeed > airfield::DroneImpl::hookLimit,
              "the watcher's accepted request passes the drones' hook and its owner-refused one does not");

constexpr uint16_t visibleEntityNumber = 1;
constexpr uint16_t hiddenEntityNumber = 2;

}  // namespace

class FleetImpl: public FleetBase
{
  SEN_NOCOPY_NOMOVE(FleetImpl)

public:
  using FleetBase::FleetBase;
  ~FleetImpl() override = default;

public:
  void registered(sen::kernel::RegistrationApi& api) override
  {
    bus_ = api.getSource(getDronesBus());

    drones_.reserve(getCount());
    for (uint64_t i = 0; i < getCount(); ++i)
    {
      const auto model = i < getVisible() ? "visible" : "hidden";
      auto drone = std::make_shared<airfield::DroneImpl>(std::to_string(getProducerId()) + "-" + std::to_string(i),
                                                         rpr::EntityTypeStruct {},
                                                         rpr::EntityIdentifierStruct {},
                                                         rpr::EntityTypeStruct {},
                                                         model);
      stage(*drone, i, 0);
      drones_.push_back(std::move(drone));
    }

    netn_.reserve(getNetnCount());
    for (uint64_t i = 0; i < getNetnCount(); ++i)
    {
      rpr::EntityIdentifierStruct identifier;
      identifier.entityNumber = i < getNetnVisible() ? visibleEntityNumber : hiddenEntityNumber;
      auto aircraft = std::make_shared<NetnAircraft>(std::to_string(getProducerId()) + "-netn-" + std::to_string(i),
                                                     rpr::EntityTypeStruct {},
                                                     identifier,
                                                     rpr::EntityTypeStruct {},
                                                     expectedUuid(getProducerId(), i),
                                                     expectedCallsign(getProducerId(), i));
      stage(*aircraft, i, 0);
      stageNetn(*aircraft, i, 0);
      netn_.push_back(std::move(aircraft));
    }

    // staged before the add, so the first commit carries the trajectory and not the default
    bus_->add(drones_);
    bus_->add(netn_);
  }

  void update(sen::kernel::RunApi& api) override
  {
    if (cycle_ == 0)
    {
      periodHz_ =
        api.getTargetCycleTime() ? static_cast<uint64_t>(std::llround(1.0 / api.getTargetCycleTime()->toSeconds())) : 0;
    }
    ++cycle_;
    const uint64_t sequence = cycle_;

    noteAcceptedCommit();
    for (uint64_t i = 0; i < drones_.size(); ++i)
    {
      stage(*drones_[i], i, sequence);
    }
    for (uint64_t i = 0; i < netn_.size(); ++i)
    {
      stage(*netn_[i], i, sequence);
      stageNetn(*netn_[i], i, sequence);
    }
    raise(api.getTime());
    ++commits_;
    lastSequence_ = sequence;
  }

  void unregistered(sen::kernel::RegistrationApi& api) override
  {
    std::ignore = api;
    bus_->remove(drones_);
    bus_->remove(netn_);

    RunDocument document;
    document.setup.binding = "cpp";
    document.setup.role = "producer";
    document.setup.entitiesInWorld = getCount();
    document.setup.entitiesVisible = getVisible();
    document.setup.netnInWorld = getNetnCount();
    document.setup.netnVisible = getNetnVisible();
    document.setup.publishHz = periodHz_;
    document.commits.emplace(commits_);
    document.objectsPublished.emplace(drones_.size());
    document.netnPublished.emplace(netn_.size());
    uint64_t seen = 0;
    uint64_t refused = 0;
    for (const auto& drone: drones_)
    {
      seen += drone->requestsSeen();
      refused += drone->requestsRefused();
    }
    document.requestsSeenByOwner.emplace(seen);
    document.requestsRefusedByOwnerHook.emplace(refused);
    if (requestAppliedAt_)
    {
      document.requestAppliedAt.emplace(*requestAppliedAt_);
    }
    document.raisesPerDrone.emplace(raises_);
    writeDocument(document, getOutput());

    drones_.clear();
    netn_.clear();
    bus_.reset();
  }

private:
  // A drone's cruise speed is what the last commit carried, and that commit carried lastSequence_.
  void noteAcceptedCommit()
  {
    if (requestAppliedAt_)
    {
      return;
    }
    for (const auto& drone: drones_)
    {
      if (drone->getCruiseSpeed().get() == acceptedSpeed)
      {
        requestAppliedAt_ = lastSequence_;
        return;
      }
    }
  }

  // arrived on every drone every few cycles, the waypoint naming the drone and the raise's number
  void raise(sen::TimeStamp now)
  {
    if (cycle_ % raiseEvery != 0)
    {
      return;
    }
    ++raises_;
    for (const auto& drone: drones_)
    {
      drone->arrived(drone->getName() + "#" + std::to_string(raises_), now);
    }
  }

  // x carries the sequence, y the producer and z the drone, so a row names where it came from.
  template <class Aircraft>
  void stage(Aircraft& drone, uint64_t index, uint64_t sequence) const
  {
    if (getStaticSpatial())
    {
      rpr::SpatialStaticStruct fixed;
      fixed.worldLocation.x = static_cast<double>(sequence);
      fixed.worldLocation.y = static_cast<double>(getProducerId());
      fixed.worldLocation.z = static_cast<double>(index);
      drone.setNextSpatial(rpr::SpatialVariantStruct {fixed});
      return;
    }

    rpr::SpatialFPStruct moving;
    moving.worldLocation.x = static_cast<double>(sequence);
    moving.worldLocation.y = static_cast<double>(getProducerId());
    moving.worldLocation.z = static_cast<double>(index);
    moving.orientation.psi = expectedPsi(sequence);
    moving.orientation.theta = expectedTheta(sequence);
    moving.orientation.phi = expectedPhi(sequence);
    moving.velocityVector.xVelocity = expectedXVelocity(sequence);
    moving.velocityVector.yVelocity = 1.0F;
    moving.velocityVector.zVelocity = 2.0F;
    drone.setNextSpatial(rpr::SpatialVariantStruct {std::in_place_index<1>, moving});
  }

  // The NETN attributes that change with the sequence.
  void stageNetn(NetnAircraft& aircraft, uint64_t index, uint64_t sequence) const
  {
    aircraft.setNextStatus(expectedStatus(sequence));
    aircraft.setNextSourceUnit(expectedSourceUnit(sequence, index));
    aircraft.setNextEmbeddedUnitList(expectedEmbeddedUnitList(sequence));
    aircraft.setNextActivity(expectedActivity(sequence));
    aircraft.setNextRoute(expectedRoute(sequence, index));
    aircraft.setNextDestination(expectedDestination(sequence, index, getProducerId()));
    aircraft.setNextSymbolId(expectedSymbolId(sequence, index));
  }

private:
  std::shared_ptr<sen::ObjectSource> bus_;
  std::vector<std::shared_ptr<airfield::DroneImpl>> drones_;
  std::vector<std::shared_ptr<NetnAircraft>> netn_;
  uint64_t cycle_ = 0;
  uint64_t raises_ = 0;
  uint64_t commits_ = 0;
  uint64_t periodHz_ = 0;
  uint64_t lastSequence_ = 0;  // staged before the add, so the first commit carries 0
  std::optional<uint64_t> requestAppliedAt_;
};

SEN_EXPORT_CLASS(FleetImpl)

}  // namespace harness
