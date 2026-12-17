// === watcher.cpp =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// generated code
#include "netn/netn-physical.xml.h"
#include "rpr/rpr-base_v2.0.xml.h"
#include "rpr/rpr-physical_v2.0.xml.h"
#include "stl/airfield.stl.h"
#include "stl/harness.stl.h"

// harness
#include "document.h"
#include "netn_values.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component_api.h"

// std
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace harness
{

namespace
{

constexpr uint64_t requestAfterRows = 5;  // the cycle with rows on which the requests go out
constexpr auto* describePrefix = "described: ";
constexpr auto* cppMark = " (c++)";
constexpr auto* csMark = " (c#)";

struct ObjectSeen
{
  uint64_t producer = 0;
  uint64_t first = 0;
  uint64_t last = 0;
  uint64_t observed = 0;
  uint64_t decreases = 0;
};

// One drone's arrived deliveries so far: the last raise number and time delivered.
struct ArrivalsSeen
{
  uint64_t count = 0;
  uint64_t last = 0;
  sen::TimeStamp lastAt;
};

struct ProducerCounters
{
  uint64_t objects = 0;
  uint64_t worstSequenceSpread = 0;
  uint64_t drainsWithSequenceSpread = 0;
  int64_t worstInstantSpread = 0;
  uint64_t drainsWithInstantSpread = 0;
  uint64_t drainsMispaired = 0;
};

struct DrainExtremes
{
  uint64_t minSequence = std::numeric_limits<uint64_t>::max();
  uint64_t maxSequence = 0;
  int64_t minInstant = std::numeric_limits<int64_t>::max();
  int64_t maxInstant = std::numeric_limits<int64_t>::min();
  std::vector<std::pair<uint64_t, int64_t>> rows;  // each row's sequence and stamp, in read order
};

// Whether a read put one sequence under two stamps, or one stamp over two sequences: no late cycle does that.
[[nodiscard]] bool mispaired(const std::vector<std::pair<uint64_t, int64_t>>& rows)
{
  std::map<uint64_t, int64_t> stampOf;
  std::map<int64_t, uint64_t> sequenceOf;
  for (const auto& [sequence, stamp]: rows)
  {
    const auto stampFor = stampOf.try_emplace(sequence, stamp).first;
    const auto sequenceFor = sequenceOf.try_emplace(stamp, sequence).first;
    if (stampFor->second != stamp || sequenceFor->second != sequence)
    {
      return true;
    }
  }
  return false;
}

// Where a row came from, read off its Spatial.
struct RowOrigin
{
  uint64_t sequence = 0;
  uint64_t producer = 0;
  uint64_t index = 0;
};

class AttributeCounters
{
public:
  void read(bool isPresent, bool asExpected) noexcept
  {
    present_ += isPresent ? 1 : 0;
    wrong_ += asExpected ? 0 : 1;
  }

  [[nodiscard]] AttributeRead record() const
  {
    AttributeRead out;
    out.rowsPresent.emplace(present_);
    out.rowsWrong.emplace(wrong_);
    return out;
  }

private:
  uint64_t present_ = 0;
  uint64_t wrong_ = 0;
};

// The text of a failed call's error.
template <typename T>
[[nodiscard]] std::string errorText(const sen::MethodResult<T>& result)
{
  std::string text;
  try
  {
    std::rethrow_exception(result.getError());
  }
  catch (const std::exception& err)
  {
    text = err.what();
  }
  catch (...)
  {
    text = "an exception of an unknown type";
  }
  return text;
}

[[nodiscard]] Timing summarise(std::vector<int64_t> samples)
{
  Timing timing;
  if (samples.empty())
  {
    return timing;
  }
  std::sort(samples.begin(), samples.end());
  timing.count.emplace(samples.size());
  timing.min.emplace(samples.front());
  timing.median.emplace(samples[samples.size() / 2]);
  timing.worst.emplace(samples.back());
  return timing;
}

}  // namespace

class WatcherImpl: public WatcherBase
{
  SEN_NOCOPY_NOMOVE(WatcherImpl)

public:
  using WatcherBase::WatcherBase;
  ~WatcherImpl() override = default;

public:
  void registered(sen::kernel::RegistrationApi& api) override
  {
    subscription_ = api.selectFrom<airfield::DroneInterface>(busOf(getQuery()), getQuery());
    netnSubscription_ = api.selectFrom<netn::NETNAircraftInterface>(busOf(getNetnQuery()), getNetnQuery());
    started_ = std::chrono::steady_clock::now();
    loadAtStart_ = readLoadAverage();
  }

  void update(sen::kernel::RunApi& api) override
  {
    if (stopping_)
    {
      return;
    }
    ++cycle_;
    const auto before = std::chrono::steady_clock::now();

    walk();
    watchRequests();

    if (cycle_ > 1)
    {
      cycleSamples_.push_back(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - before).count());
    }

    if (cycle_ >= getCycles())
    {
      stopping_ = true;
      api.requestKernelStop();
    }
  }

  void unregistered(sen::kernel::RegistrationApi& api) override
  {
    std::ignore = api;
    writeDocument(document(), getOutput());
    guards_.clear();
    subscription_.reset();
    netnSubscription_.reset();
  }

private:
  static std::string busOf(const std::string& query)
  {
    const auto from = query.find(" FROM ");
    if (from == std::string::npos)
    {
      throw std::runtime_error("the query names no bus: " + query);
    }
    const auto start = from + 6;
    const auto end = query.find(' ', start);
    return query.substr(start, end == std::string::npos ? std::string::npos : end - start);
  }

  void walk()
  {
    candidate_ = nullptr;
    std::map<uint64_t, DrainExtremes> extremes;

    const auto& typed = subscription_->list.getObjects();
    const auto& untyped = subscription_->list.getUntypedObjects();
    auto object = untyped.begin();
    for (auto* drone: typed)
    {
      const std::shared_ptr<sen::Object> untypedDrone = *object;
      const auto id = untypedDrone->getId();
      const auto origin = row(*drone, *untypedDrone, extremes);
      ++object;
      if (!origin)
      {
        continue;
      }
      if (account(id, origin->producer, origin->sequence))
      {
        ++producers_[origin->producer].objects;
        call(*drone);
        listen(*drone, untypedDrone->getName());
      }
      if (!candidateId_)
      {
        candidateId_ = id;
      }
      if (id == *candidateId_)
      {
        candidate_ = drone;
        candidateObject_ = untypedDrone;
        candidateSequence_ = origin->sequence;
      }
    }

    const auto& netnTyped = netnSubscription_->list.getObjects();
    const auto& netnUntyped = netnSubscription_->list.getUntypedObjects();
    auto netnObject = netnUntyped.begin();
    for (auto* aircraft: netnTyped)
    {
      const auto id = (*netnObject)->getId();
      const auto origin = row(*aircraft, **netnObject, extremes);
      ++netnObject;
      if (!origin)
      {
        continue;
      }
      if (account(id, origin->producer, origin->sequence))
      {
        ++netnObjects_;
      }
      readNetn(*aircraft, *origin);
    }

    for (auto& [producer, ext]: extremes)
    {
      auto& counters = producers_[producer];
      counters.drainsMispaired += mispaired(ext.rows) ? 1 : 0;
      const auto sequenceSpread = ext.maxSequence - ext.minSequence;
      const auto instantSpread = ext.maxInstant - ext.minInstant;
      counters.worstSequenceSpread = std::max(counters.worstSequenceSpread, sequenceSpread);
      counters.drainsWithSequenceSpread += sequenceSpread != 0 ? 1 : 0;
      counters.worstInstantSpread = std::max(counters.worstInstantSpread, instantSpread);
      counters.drainsWithInstantSpread += instantSpread != 0 ? 1 : 0;
    }
  }

  // One row of either population: the Spatial checks, and where the row came from if it can be told.
  std::optional<RowOrigin> row(const rpr::AircraftInterface& aircraft,
                               const sen::Object& object,
                               std::map<uint64_t, DrainExtremes>& extremes)
  {
    ++rowsRead_;
    const auto instant = object.getLastCommitTime().sinceEpoch().getNanoseconds();

    const auto& spatial = aircraft.getSpatial();
    if (spatial.index() != 1)
    {
      return std::nullopt;
    }
    const auto& moving = std::get<1>(spatial);
    ++rowsWithSpatialFP_;
    RowOrigin origin;
    origin.sequence = static_cast<uint64_t>(std::llround(moving.worldLocation.x.get()));
    origin.producer = static_cast<uint64_t>(std::llround(moving.worldLocation.y.get()));
    origin.index = static_cast<uint64_t>(std::llround(moving.worldLocation.z.get()));
    if (moving.orientation.psi.get() != expectedPsi(origin.sequence) ||
        moving.orientation.theta.get() != expectedTheta(origin.sequence) ||
        moving.orientation.phi.get() != expectedPhi(origin.sequence) ||
        moving.velocityVector.xVelocity.get() != expectedXVelocity(origin.sequence))
    {
      ++rowsWrongValue_;
    }

    auto& ext = extremes[origin.producer];
    ext.minSequence = std::min(ext.minSequence, origin.sequence);
    ext.maxSequence = std::max(ext.maxSequence, origin.sequence);
    ext.minInstant = std::min(ext.minInstant, instant);
    ext.maxInstant = std::max(ext.maxInstant, instant);
    ext.rows.emplace_back(origin.sequence, instant);
    return origin;
  }

  // Each NETN attribute against what the fleet publishes for this sequence, producer and index.
  void readNetn(const netn::NETNAircraftInterface& aircraft, const RowOrigin& origin)
  {
    ++netnRows_;
    netnUniqueId_.read(true, aircraft.getUniqueId() == expectedUuid(origin.producer, origin.index));
    netnStatus_.read(true, aircraft.getStatus() == expectedStatus(origin.sequence));
    netnCallsign_.read(true, aircraft.getCallsign() == expectedCallsign(origin.producer, origin.index));

    const auto& sourceUnit = aircraft.getSourceUnit();
    netnSourceUnit_.read(sourceUnit.has_value(), sourceUnit == expectedSourceUnit(origin.sequence, origin.index));
    const auto& embedded = aircraft.getEmbeddedUnitList();
    netnEmbeddedUnitList_.read(embedded.has_value(), embedded == expectedEmbeddedUnitList(origin.sequence));
    const auto& activity = aircraft.getActivity();
    netnActivity_.read(activity.has_value(), activity == expectedActivity(origin.sequence));
    const auto& route = aircraft.getRoute();
    netnRoute_.read(route.has_value(), route == expectedRoute(origin.sequence, origin.index));
    const auto& destination = aircraft.getDestination();
    netnDestination_.read(destination.has_value(),
                          destination == expectedDestination(origin.sequence, origin.index, origin.producer));
    const auto& symbol = aircraft.getSymbolId();
    netnSymbolId_.read(symbol.has_value(), symbol == expectedSymbolId(origin.sequence, origin.index));
  }

  // Whether this is the object's first row.
  bool account(sen::ObjectId id, uint64_t producer, uint64_t sequence)
  {
    auto found = objects_.find(id);
    if (found == objects_.end())
    {
      objects_.emplace(id, ObjectSeen {producer, sequence, sequence, 1, 0});
      return true;
    }
    auto& seen = found->second;
    if (sequence > seen.last)
    {
      seen.last = sequence;
      ++seen.observed;
    }
    else if (sequence < seen.last)
    {
      ++seen.decreases;
      seen.last = sequence;
    }
    return false;
  }

  // Three requests on one drone through the setter method, as the runtime makes them: one the owner's hook
  // refuses, one the range refuses, one the owner accepts, last so its value is the one that stands.
  void watchRequests()
  {
    if (candidate_ == nullptr)
    {
      return;
    }
    readAccepted(candidate_->getCruiseSpeed().get());
    if (!requested_)
    {
      if (rowsWithSpatialFP_ < requestAfterRows)
      {
        return;
      }
      requested_ = true;
      requestCycle_ = cycle_;
      watchChanges();
      request(ownerRefusedSpeed);
      request(outOfRangeSpeed);
      request(acceptedSpeed);
      return;
    }
    if (!visibleAt_ && candidate_->getCruiseSpeed().get() == acceptedSpeed)
    {
      visibleAt_ = cycle_;
    }
  }

  // The commit the accepted value came with: each row read with it should carry a sequence at or after the commit
  // that applied it, each other row one before.
  void readAccepted(double speed)
  {
    if (speed != acceptedSpeed)
    {
      otherLastRead_ = std::max(otherLastRead_.value_or(0), candidateSequence_);
      return;
    }
    acceptedFirstRead_ = std::min(acceptedFirstRead_.value_or(candidateSequence_), candidateSequence_);
  }

  void request(double value)
  {
    const auto* property = airfield::DroneInterface::meta()->searchPropertyByName("cruiseSpeed");
    if (property == nullptr)
    {
      throw std::runtime_error("airfield.Drone has no cruiseSpeed");
    }
    ++requestsMade_;
    candidate_->asObject().invokeUntyped(
      &property->getSetterMethod(),
      {sen::Var {value}},
      {this, [this](const sen::MethodResult<sen::Var>& result) { answered(result); }});
  }

  void answered(const sen::MethodResult<sen::Var>& result)
  {
    if (result.isOk())
    {
      ++accepted_;
      return;
    }
    const std::string text = errorText(result);
    if (firstRefusalText_.empty())
    {
      firstRefusalText_ = text;
    }
    if (text.find(rangeRefusalText) != std::string::npos)
    {
      ++refusedByRange_;
    }
    else if (text.find(ownerRefusalText) != std::string::npos)
    {
      ++refusedByOwner_;
    }
    else if (text.find("object deleted") != std::string::npos || text.find("no longer exists") != std::string::npos)
    {
      ++failed_;
    }
    else
    {
      ++refusedOtherwise_;
    }
  }

  // arrived on a drone seen for the first time, through its generated interface, delivered on this component's
  // queue.
  void listen(airfield::DroneInterface& drone, const std::string& name)
  {
    ++eventsRegistered_;
    registeredNames_.push_back(name);
    guards_.push_back(drone.onArrived(
      {this, [this, name](const std::string& waypoint, sen::TimeStamp at) { arrived(name, waypoint, at); }}));
  }

  // The fleet raises <drone>#<n> on every drone, n counting from 1, so a drone's deliveries count on by one.
  void arrived(const std::string& name, const std::string& waypoint, sen::TimeStamp at)
  {
    ++delivered_;
    auto& seen = arrivals_[name];
    ++seen.count;
    const auto hash = waypoint.rfind('#');
    uint64_t number = 0;
    if (hash != std::string::npos && waypoint.compare(0, hash, name) == 0 && hash + 1 < waypoint.size() &&
        waypoint.find_first_not_of("0123456789", hash + 1) == std::string::npos)
    {
      number = std::stoull(waypoint.substr(hash + 1));
    }
    if (number == 0 || at == sen::TimeStamp {} || at < seen.lastAt)
    {
      ++wrongArguments_;
      std::string what = "on ";
      what.append(name).append(": ").append(waypoint).append(" at ");
      noteEvent(what.append(std::to_string(at.sinceEpoch().getNanoseconds())));
    }
    if (seen.last != 0 && number != seen.last + 1)
    {
      if (number > seen.last + 1)
      {
        ++gaps_;
      }
      else if (number == seen.last)
      {
        ++duplicates_;
      }
      else
      {
        ++outOfOrder_;
      }
      std::string what = "on ";
      what.append(name).append(": ").append(waypoint).append(" after #").append(std::to_string(seen.last));
      noteEvent(what);
    }
    seen.last = std::max(seen.last, number);
    seen.lastAt = std::max(seen.lastAt, at);
  }

  void noteEvent(const std::string& what)
  {
    if (firstEventWrong_.empty())
    {
      firstEventWrong_ = what;
    }
  }

  // The requested drone's cruise speed changes, registered before the requests and read at each delivery, as a
  // C++ change callback reads.
  void watchChanges()
  {
    auto* drone = candidate_;
    guards_.push_back(
      drone->onCruiseSpeedChanged({this, [this, drone, object = candidateObject_]() { changed(drone, object); }}));
  }

  // The interface pointer is the object's own, so holding the object keeps it valid for the read.
  void changed(const airfield::DroneInterface* drone, const std::weak_ptr<sen::Object>& object)
  {
    const auto alive = object.lock();
    if (alive == nullptr)
    {
      return;
    }
    ++changesSeen_;
    if (drone->getCruiseSpeed().get() == acceptedSpeed)
    {
      changeCarriedAccepted_ = true;
    }
  }

  // describe on a drone seen for the first time, through its generated interface; the answer comes back on this
  // component's queue.
  void call(airfield::DroneInterface& drone)
  {
    ++callsMade_;
    const std::string expected = describePrefix + drone.getModel() + " (fixed)";
    drone.describe(
      describePrefix,
      true,
      {this, [this, expected](const sen::MethodResult<std::string>& result) { described(result, expected); }});
  }

  void described(const sen::MethodResult<std::string>& result, const std::string& expected)
  {
    std::string text;
    if (result.isOk())
    {
      text = result.getValue();
      if (text == expected + cppMark)
      {
        ++answeredCpp_;
        return;
      }
      if (text == expected + csMark)
      {
        ++answeredCs_;
        return;
      }
      ++answeredWrong_;
    }
    else
    {
      ++callsFailed_;
      text = errorText(result);
    }
    if (firstWrong_.empty())
    {
      firstWrong_ = text;
    }
  }

  [[nodiscard]] RunDocument document() const
  {
    RunDocument doc;
    doc.setup.binding = "cpp";
    doc.setup.role = "consumer";
    doc.setup.entitiesInWorld = getEntitiesInWorld();
    doc.setup.entitiesVisible = getEntitiesVisible();
    doc.setup.netnInWorld = getNetnInWorld();
    doc.setup.netnVisible = getNetnVisible();
    doc.setup.publishHz = getPublishHz();
    doc.setup.readHz = getReadHz();
    doc.setup.cyclesRequested = getCycles();
    doc.setup.maxMissedFraction = getMaxMissedFraction();
    doc.setup.processes = getProcesses();
    doc.setup.sanitized = sanitizedBuild();
    doc.cyclesRun.emplace(cycle_);
    doc.rowsRead.emplace(rowsRead_);
    doc.rowsWithSpatialFP.emplace(rowsWithSpatialFP_);
    doc.rowsWrongValue.emplace(rowsWrongValue_);

    std::map<uint64_t, ProducerSeen> seen;
    for (const auto& [producer, counters]: producers_)
    {
      auto& entry = seen[producer];
      entry.producerId = producer;
      entry.objectsSeen.emplace(counters.objects);
      entry.updatesExpected.emplace(uint64_t {0});
      entry.updatesObserved.emplace(uint64_t {0});
      entry.updatesMissed.emplace(uint64_t {0});
      entry.sequenceDecreases.emplace(uint64_t {0});
      entry.objectsNeverAdvanced.emplace(uint64_t {0});
      entry.worstSequenceSpread.emplace(counters.worstSequenceSpread);
      entry.drainsWithSequenceSpread.emplace(counters.drainsWithSequenceSpread);
      entry.worstInstantSpreadNanos.emplace(counters.worstInstantSpread);
      entry.drainsWithInstantSpread.emplace(counters.drainsWithInstantSpread);
      entry.drainsMispaired.emplace(counters.drainsMispaired);
    }
    for (const auto& [id, object]: objects_)
    {
      std::ignore = id;
      auto& entry = seen[object.producer];
      const auto expected = object.last >= object.first ? object.last - object.first + 1 : 0;
      *entry.updatesExpected += expected;
      *entry.updatesObserved += object.observed;
      *entry.updatesMissed += expected > object.observed ? expected - object.observed : 0;
      *entry.sequenceDecreases += object.decreases;
      *entry.objectsNeverAdvanced += object.observed <= 1 ? uint64_t {1} : uint64_t {0};
    }
    for (auto& [producer, entry]: seen)
    {
      std::ignore = producer;
      doc.producers.push_back(entry);
    }

    doc.netn.objectsSeen.emplace(netnObjects_);
    doc.netn.rowsRead.emplace(netnRows_);
    doc.netn.uniqueId = netnUniqueId_.record();
    doc.netn.status = netnStatus_.record();
    doc.netn.sourceUnit = netnSourceUnit_.record();
    doc.netn.embeddedUnitList = netnEmbeddedUnitList_.record();
    doc.netn.callsign = netnCallsign_.record();
    doc.netn.activity = netnActivity_.record();
    doc.netn.route = netnRoute_.record();
    doc.netn.destination = netnDestination_.record();
    doc.netn.symbolId = netnSymbolId_.record();

    doc.requests.made.emplace(requestsMade_);
    doc.requests.accepted.emplace(accepted_);
    if (visibleAt_)
    {
      doc.requests.acceptedVisibleAfterCycles.emplace(*visibleAt_ - requestCycle_);
    }
    if (acceptedFirstRead_)
    {
      doc.requests.acceptedFirstRead.emplace(*acceptedFirstRead_);
    }
    if (otherLastRead_)
    {
      doc.requests.otherLastRead.emplace(*otherLastRead_);
    }
    doc.requests.refusedByRange.emplace(refusedByRange_);
    doc.requests.refusedByOwner.emplace(refusedByOwner_);
    doc.requests.refusedOtherwise.emplace(refusedOtherwise_);
    doc.requests.failed.emplace(failed_);
    doc.requests.firstRefusalText = firstRefusalText_;

    // a call that never answered is counted with the failures
    const uint64_t answered = answeredCpp_ + answeredCs_ + answeredWrong_ + callsFailed_;
    doc.calls.made.emplace(callsMade_);
    doc.calls.answeredCpp.emplace(answeredCpp_);
    doc.calls.answeredCs.emplace(answeredCs_);
    doc.calls.answeredWrong.emplace(answeredWrong_);
    doc.calls.failed.emplace(callsFailed_ + (callsMade_ > answered ? callsMade_ - answered : 0U));
    doc.calls.firstWrong = firstWrong_;

    doc.events.registered.emplace(eventsRegistered_);
    doc.events.delivered.emplace(delivered_);
    doc.events.gaps.emplace(gaps_);
    doc.events.duplicates.emplace(duplicates_);
    doc.events.outOfOrder.emplace(outOfOrder_);
    doc.events.wrongArguments.emplace(wrongArguments_);
    uint64_t fewest = registeredNames_.empty() ? 0U : std::numeric_limits<uint64_t>::max();
    uint64_t lowest = std::numeric_limits<uint64_t>::max();
    uint64_t highest = 0;
    for (const auto& name: registeredNames_)
    {
      const auto found = arrivals_.find(name);
      const ArrivalsSeen none {};
      const auto& seen = found == arrivals_.end() ? none : found->second;
      fewest = std::min(fewest, seen.count);
      lowest = std::min(lowest, seen.last);
      highest = std::max(highest, seen.last);
    }
    doc.events.fewestPerDrone.emplace(fewest);
    doc.events.lastSpread.emplace(registeredNames_.empty() ? 0U : highest - lowest);
    doc.events.changesSeen.emplace(changesSeen_);
    doc.events.changeCarriedAccepted.emplace(changeCarriedAccepted_ ? 1U : 0U);
    doc.events.firstWrong = firstEventWrong_;

    doc.cycleNanos = summarise(cycleSamples_);
    doc.wallNanos.emplace(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started_).count());
    doc.loadAtStart = loadAtStart_;
    doc.loadAtEnd = readLoadAverage();
    return doc;
  }

private:
  std::shared_ptr<sen::Subscription<airfield::DroneInterface>> subscription_;
  std::shared_ptr<sen::Subscription<netn::NETNAircraftInterface>> netnSubscription_;
  std::unordered_map<sen::ObjectId, ObjectSeen> objects_;
  std::map<uint64_t, ProducerCounters> producers_;
  std::vector<int64_t> cycleSamples_;
  std::chrono::steady_clock::time_point started_;
  std::string loadAtStart_;
  std::optional<sen::ObjectId> candidateId_;
  airfield::DroneInterface* candidate_ = nullptr;  // this cycle's; the change watch keeps it with its object's weak_ptr
  bool requested_ = false;
  bool stopping_ = false;
  uint64_t cycle_ = 0;
  uint64_t requestCycle_ = 0;
  std::optional<uint64_t> visibleAt_;
  uint64_t candidateSequence_ = 0;  // the sequence of the candidate's row this cycle
  std::optional<uint64_t> acceptedFirstRead_;
  std::optional<uint64_t> otherLastRead_;
  uint64_t rowsRead_ = 0;
  uint64_t rowsWithSpatialFP_ = 0;
  uint64_t rowsWrongValue_ = 0;
  uint64_t netnObjects_ = 0;
  uint64_t netnRows_ = 0;
  AttributeCounters netnUniqueId_;
  AttributeCounters netnStatus_;
  AttributeCounters netnSourceUnit_;
  AttributeCounters netnEmbeddedUnitList_;
  AttributeCounters netnCallsign_;
  AttributeCounters netnActivity_;
  AttributeCounters netnRoute_;
  AttributeCounters netnDestination_;
  AttributeCounters netnSymbolId_;
  uint64_t requestsMade_ = 0;
  uint64_t accepted_ = 0;
  uint64_t refusedByRange_ = 0;
  uint64_t refusedByOwner_ = 0;
  uint64_t refusedOtherwise_ = 0;
  uint64_t failed_ = 0;
  std::string firstRefusalText_;
  uint64_t callsMade_ = 0;
  uint64_t answeredCpp_ = 0;
  uint64_t answeredCs_ = 0;
  uint64_t answeredWrong_ = 0;
  uint64_t callsFailed_ = 0;
  std::string firstWrong_;
  std::weak_ptr<sen::Object> candidateObject_;
  std::vector<sen::ConnectionGuard> guards_;      // the registrations, kept until the stop
  std::map<std::string, ArrivalsSeen> arrivals_;  // by the drone's name
  std::vector<std::string> registeredNames_;
  uint64_t eventsRegistered_ = 0;
  uint64_t delivered_ = 0;
  uint64_t gaps_ = 0;
  uint64_t duplicates_ = 0;
  uint64_t outOfOrder_ = 0;
  uint64_t wrongArguments_ = 0;
  uint64_t changesSeen_ = 0;
  bool changeCarriedAccepted_ = false;
  std::string firstEventWrong_;
};

SEN_EXPORT_CLASS(WatcherImpl)

}  // namespace harness
