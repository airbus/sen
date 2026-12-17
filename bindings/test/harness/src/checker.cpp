// === checker.cpp =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "checker.h"

// generated code
#include "stl/harness.stl.h"

// harness
#include "document.h"

// std
#include <algorithm>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>

namespace harness
{

namespace
{

constexpr auto* reading = "Reading";
constexpr auto* requesting = "Requesting";
constexpr auto* calling = "Calling";
constexpr auto* eventsRow = "Events";

class Bench
{
public:
  explicit Bench(Report& report): report_(report) {}

  // A check over counters; its caller fails it when a counter it reads is unrecorded.
  void check(const char* row, const std::string& assertion, bool passed, const std::string& detail)
  {
    report_.findings.push_back({row, assertion, passed, detail});
  }

  template <typename T>
  [[nodiscard]] static std::string show(const std::optional<T>& value)
  {
    return value ? std::to_string(*value) : "unrecorded";
  }

private:
  Report& report_;
};

[[nodiscard]] std::string ratio(uint64_t num, uint64_t den)
{
  std::ostringstream out;
  out << num << "/" << den;
  if (den != 0)
  {
    out << " = " << (static_cast<double>(num) / static_cast<double>(den));
  }
  return out.str();
}

// The drones the consumer saw, over every producer; a producer that did not record its count adds none.
[[nodiscard]] uint64_t dronesSeen(const RunDocument& consumer)
{
  uint64_t seen = 0;
  for (const auto& producerSeen: consumer.producers)
  {
    seen += producerSeen.objectsSeen.value_or(0);
  }
  return seen;
}

// One NETN attribute: no row wrong, and present in every row or, for an optional, in some rows and not others.
void netnAttribute(Bench& bench, const char* name, const AttributeRead& read, const MaybeCount& rows, bool optional)
{
  const bool recorded = read.rowsWrong && read.rowsPresent && rows;
  bool presence = false;
  if (recorded)
  {
    presence = optional ? (*read.rowsPresent > 0 && *read.rowsPresent < *rows) : *read.rowsPresent == *rows;
  }
  const auto* how =
    optional ? " read as published, present in some rows and absent in others" : " read as published in every row";
  bench.check(reading,
              std::string("netn: ") + name + how,
              recorded && *read.rowsWrong == 0 && presence,
              "wrong " + Bench::show(read.rowsWrong.asOptional()) + ", present " +
                Bench::show(read.rowsPresent.asOptional()) + " of " + Bench::show(rows.asOptional()));
}

}  // namespace

bool Report::passed() const noexcept
{
  for (const auto& finding: findings)
  {
    if (!finding.passed)
    {
      return false;
    }
  }
  return true;
}

const Finding* Report::find(const std::string& assertion) const noexcept
{
  for (const auto& finding: findings)
  {
    if (finding.assertion == assertion)
    {
      return &finding;
    }
  }
  return nullptr;
}

std::string Report::text() const
{
  std::ostringstream out;
  for (const auto& finding: findings)
  {
    out << (finding.passed ? "PASS  " : "FAIL  ") << finding.row << ": " << finding.assertion << '\n'
        << "      " << finding.detail << '\n';
  }
  for (const auto& fact: recordedNotChecked)
  {
    out << "recorded, not checked: " << fact << '\n';
  }
  return out.str();
}

Report check(const RunDocument& consumer, const RunDocument& producer)
{
  Report report;
  Bench bench(report);
  const auto& setup = consumer.setup;

  // the run itself
  {
    const bool parameters = setup.entitiesInWorld != 0 && setup.entitiesVisible != 0 && setup.publishHz != 0 &&
                            setup.readHz != 0 && setup.cyclesRequested != 0 &&
                            setup.entitiesVisible <= setup.entitiesInWorld && setup.netnInWorld != 0 &&
                            setup.netnVisible != 0 && setup.netnVisible <= setup.netnInWorld &&
                            (setup.processes == 1 || setup.processes == 2);
    std::ostringstream detail;
    detail << "N " << setup.entitiesVisible << " of M " << setup.entitiesInWorld << ", N' " << setup.netnVisible
           << " of M' " << setup.netnInWorld << ", P " << setup.publishHz << " Hz, R " << setup.readHz << " Hz, cycles "
           << setup.cyclesRequested << ", processes " << setup.processes << (setup.sanitized ? ", sanitized" : "");
    bench.check(reading, "N of M at P and R, all stated, N <= M", parameters, detail.str());

    const bool ran = consumer.cyclesRun && *consumer.cyclesRun >= setup.cyclesRequested;
    bench.check(reading,
                "the consumer ran the cycles requested",
                ran,
                "ran " + Bench::show(consumer.cyclesRun.asOptional()) + " of " + std::to_string(setup.cyclesRequested));

    const bool published = producer.objectsPublished && *producer.objectsPublished == setup.entitiesInWorld;
    bench.check(reading,
                "the producer published M objects",
                published,
                "published " + Bench::show(producer.objectsPublished.asOptional()) + " of " +
                  std::to_string(setup.entitiesInWorld));

    const bool netnPublished = producer.netnPublished && *producer.netnPublished == setup.netnInWorld;
    bench.check(
      reading,
      "the producer published M' NETN aircraft",
      netnPublished,
      "published " + Bench::show(producer.netnPublished.asOptional()) + " of " + std::to_string(setup.netnInWorld));
  }

  // Reading
  {
    const bool rows = consumer.rowsRead && *consumer.rowsRead > 0;
    bench.check(reading, "rows were read", rows, "rows " + Bench::show(consumer.rowsRead.asOptional()));

    const bool spatial =
      consumer.rowsRead && consumer.rowsWithSpatialFP && *consumer.rowsWithSpatialFP == *consumer.rowsRead;
    bench.check(
      reading,
      "Spatial present in every row as SpatialFPStruct",
      spatial,
      Bench::show(consumer.rowsWithSpatialFP.asOptional()) + " of " + Bench::show(consumer.rowsRead.asOptional()));

    const bool values = consumer.rowsWrongValue && *consumer.rowsWrongValue == 0;
    bench.check(reading,
                "orientation and velocity read as published",
                values,
                "wrong " + Bench::show(consumer.rowsWrongValue.asOptional()));

    const uint64_t objects = dronesSeen(consumer);
    const bool objectsRecorded =
      !consumer.producers.empty() && std::all_of(consumer.producers.begin(),
                                                 consumer.producers.end(),
                                                 [](const ProducerSeen& seen) { return seen.objectsSeen.has_value(); });
    bench.check(reading,
                "every visible entity seen, N of M",
                objectsRecorded && objects == setup.entitiesVisible,
                "seen " + std::to_string(objects) + " of N " + std::to_string(setup.entitiesVisible) + " over " +
                  std::to_string(consumer.producers.size()) + " producer(s)");

    const int64_t period =
      setup.publishHz != 0 ? static_cast<int64_t>(1000000000.0 / static_cast<double>(setup.publishHz)) : 0;
    // Across processes Sen promises no single commit over a producer's objects, nor one object's updates in order:
    // an older update can land after a newer one. There the spreads and the decreases are recorded, not checked.
    const bool spreadsChecked = setup.processes != 2;
    const bool decreasesChecked = setup.processes != 2;
    // A sanitized consumer reads slower than the producer publishes, so there the missed fraction is not checked.
    const bool missedChecked = !setup.sanitized;
    for (const auto& seen: consumer.producers)
    {
      const auto who = "producer " + std::to_string(seen.producerId);

      bench.check(
        reading,
        who + (decreasesChecked ? ": the sequence never decreases" : ": sequence decreases, recorded across processes"),
        seen.sequenceDecreases && (!decreasesChecked || *seen.sequenceDecreases == 0),
        "decreases " + Bench::show(seen.sequenceDecreases.asOptional()));

      // a row that stops updating after its first read passes every other check
      bench.check(reading,
                  who + ": no object's sequence stood still",
                  seen.objectsNeverAdvanced && *seen.objectsNeverAdvanced == 0,
                  "never advanced " + Bench::show(seen.objectsNeverAdvanced.asOptional()));

      const auto spread = seen.worstSequenceSpread;
      bench.check(reading,
                  who + (spreadsChecked ? ": sequence spread within one read at most 1"
                                        : ": sequence spread within one read, recorded across processes"),
                  spread && (!spreadsChecked || *spread <= 1),
                  "worst " + Bench::show(spread.asOptional()) + " in " +
                    Bench::show(seen.drainsWithSequenceSpread.asOptional()) + " drain(s)");

      // A read may mix two adjacent commits, which a late producer cycle puts more than a period apart, so the instant
      // spread is recorded and the read's own fault is checked below: a sequence under two stamps, or the reverse.
      const auto instant = seen.worstInstantSpreadNanos;
      bench.check(reading,
                  who + ": instant spread within one read, recorded",
                  instant.has_value(),
                  "worst " + Bench::show(instant.asOptional()) + " ns in " +
                    Bench::show(seen.drainsWithInstantSpread.asOptional()) + " drain(s), period " +
                    std::to_string(period) + " ns");

      const auto mispairedDrains = seen.drainsMispaired;
      bench.check(reading,
                  who + (spreadsChecked ? ": each read pairs a sequence with one stamp"
                                        : ": the pairing of sequences and stamps, recorded across processes"),
                  mispairedDrains && (!spreadsChecked || *mispairedDrains == 0),
                  "mispaired in " + Bench::show(mispairedDrains.asOptional()) + " drain(s)");

      const bool expected = seen.updatesExpected && *seen.updatesExpected > 0;
      const bool missedRecorded = expected && seen.updatesMissed.has_value();
      const double fraction =
        missedRecorded ? static_cast<double>(*seen.updatesMissed) / static_cast<double>(*seen.updatesExpected) : 1.0;
      bench.check(reading,
                  who + (missedChecked ? ": the missed fraction is under the bound"
                                       : ": the missed fraction, recorded on a sanitized build"),
                  missedRecorded && (!missedChecked || fraction <= setup.maxMissedFraction),
                  "missed " + ratio(seen.updatesMissed.value_or(0), seen.updatesExpected.value_or(0)) + ", bound " +
                    std::to_string(setup.maxMissedFraction) + ", observed " +
                    Bench::show(seen.updatesObserved.asOptional()));
    }
    if (consumer.producers.empty())
    {
      bench.check(reading, "at least one producer was seen", false, "none");
    }
  }

  // Reading, the NETN half
  {
    const auto& netn = consumer.netn;
    bench.check(reading,
                "netn: N' of M' NETN aircraft seen",
                netn.objectsSeen && *netn.objectsSeen == setup.netnVisible,
                "seen " + Bench::show(netn.objectsSeen.asOptional()) + " of N' " + std::to_string(setup.netnVisible));
    bench.check(reading,
                "netn: rows were read",
                netn.rowsRead && *netn.rowsRead > 0,
                "rows " + Bench::show(netn.rowsRead.asOptional()));
    netnAttribute(bench, "uniqueId", netn.uniqueId, netn.rowsRead, false);
    netnAttribute(bench, "status", netn.status, netn.rowsRead, false);
    netnAttribute(bench, "sourceUnit", netn.sourceUnit, netn.rowsRead, true);
    netnAttribute(bench, "embeddedUnitList", netn.embeddedUnitList, netn.rowsRead, true);
    netnAttribute(bench, "callsign", netn.callsign, netn.rowsRead, false);
    netnAttribute(bench, "activity", netn.activity, netn.rowsRead, true);
    netnAttribute(bench, "route", netn.route, netn.rowsRead, true);
    netnAttribute(bench, "destination", netn.destination, netn.rowsRead, true);
    netnAttribute(bench, "symbolId", netn.symbolId, netn.rowsRead, true);
  }

  // Requesting
  {
    const auto& req = consumer.requests;
    const bool allRecorded =
      req.made && req.accepted && req.refusedByRange && req.refusedByOwner && req.refusedOtherwise && req.failed;
    const uint64_t answered =
      allRecorded ? *req.accepted + *req.refusedByRange + *req.refusedByOwner + *req.refusedOtherwise + *req.failed : 0;
    bench.check(requesting,
                "every request answered",
                allRecorded && *req.made > 0 && answered == *req.made,
                "made " + Bench::show(req.made.asOptional()) + ", answered " + std::to_string(answered));

    bench.check(requesting,
                "the request inside the range accepted",
                req.accepted && *req.accepted >= 1,
                "accepted " + Bench::show(req.accepted.asOptional()) + " of " + Bench::show(req.made.asOptional()));

    // A late owner cycle adds a consumer cycle or two, so the cycles are recorded and the value's arrival checked.
    bench.check(requesting,
                "the accepted value read, its cycles recorded",
                req.acceptedVisibleAfterCycles.has_value(),
                "visible after " + Bench::show(req.acceptedVisibleAfterCycles.asOptional()) + " cycle(s)");

    // A consumer may skip a commit, so the value need not first be read at the applying commit: never before it, and
    // never another value from it on. A value never read fails the check above. Across processes the sequence rides
    // the spatial, best effort, and the cruise speed a confirmed channel, so a row may pair two commits: recorded.
    const bool acrossProcesses = setup.processes == 2;
    const auto applied = producer.requestAppliedAt;
    const auto firstRead = req.acceptedFirstRead;
    const auto otherRead = req.otherLastRead;
    const bool neverRead = !firstRead && !req.acceptedVisibleAfterCycles;
    const bool recorded = applied && firstRead;
    const bool paired = recorded && *firstRead >= *applied && (!otherRead || *otherRead < *applied);
    bench.check(requesting,
                acrossProcesses ? "the commit the accepted value came with, recorded across processes"
                                : "the accepted value read with the commit that applied it",
                neverRead || (acrossProcesses ? recorded : paired),
                "applied at sequence " + Bench::show(applied.asOptional()) + ", first read at " +
                  Bench::show(firstRead.asOptional()) + ", another value last read at " +
                  Bench::show(otherRead.asOptional()));

    bench.check(requesting,
                "one request outside the range refused with the range text",
                req.refusedByRange && *req.refusedByRange == 1,
                "range refusals " + Bench::show(req.refusedByRange.asOptional()) + ", texts carrying '" +
                  rangeRefusalText + "'; first refusal: " + req.firstRefusalText);

    const bool ownerSaw = producer.requestsRefusedByOwnerHook && req.refusedByOwner &&
                          *producer.requestsRefusedByOwnerHook == *req.refusedByOwner;
    bench.check(requesting,
                "one request refused by the owner's hook",
                req.refusedByOwner && *req.refusedByOwner == 1 && ownerSaw,
                "owner refusals seen by the consumer " + Bench::show(req.refusedByOwner.asOptional()) +
                  ", refused by the owner's hook " + Bench::show(producer.requestsRefusedByOwnerHook.asOptional()) +
                  ", texts carrying '" + ownerRefusalText + "'");

    bench.check(requesting,
                "no request refused for another reason or failed",
                req.refusedOtherwise && *req.refusedOtherwise == 0 && req.failed && *req.failed == 0,
                "otherwise " + Bench::show(req.refusedOtherwise.asOptional()) + ", failed " +
                  Bench::show(req.failed.asOptional()));
  }

  // Calling: describe once on every drone seen, each answered with the drone's own text and its owner's mark, which
  // names the binding the owner is written in.
  {
    const auto& calls = consumer.calls;
    const uint64_t seen = dronesSeen(consumer);
    bench.check(calling,
                "a call on every drone seen",
                calls.made && *calls.made > 0 && *calls.made == seen,
                "made " + Bench::show(calls.made.asOptional()) + ", drones seen " + std::to_string(seen));

    const bool allRecorded = calls.made && calls.answeredCpp && calls.answeredCs && calls.answeredWrong && calls.failed;
    const uint64_t answered = allRecorded ? *calls.answeredCpp + *calls.answeredCs + *calls.answeredWrong : 0U;
    bench.check(calling,
                "every call answered",
                allRecorded && *calls.failed == 0 && answered == *calls.made,
                "made " + Bench::show(calls.made.asOptional()) + ", answered " + std::to_string(answered) +
                  ", failed or unanswered " + Bench::show(calls.failed.asOptional()) +
                  "; first not right: " + calls.firstWrong);

    const bool fromCpp = producer.setup.binding == "cpp";
    const auto& others = fromCpp ? calls.answeredCs : calls.answeredCpp;
    bench.check(calling,
                "every answer the drone's own text, from its owner's body",
                allRecorded && *calls.answeredWrong == 0 && others && *others == 0,
                "owner " + producer.setup.binding + "; answered by C++ " + Bench::show(calls.answeredCpp.asOptional()) +
                  ", by C# " + Bench::show(calls.answeredCs.asOptional()) + ", wrong " +
                  Bench::show(calls.answeredWrong.asOptional()) + "; first not right: " + calls.firstWrong);
  }

  // Events: arrived registered on every drone seen; every raise after it delivered once, in order, with its arguments,
  // every drone up to the same last raise but one, as many as the run's window allows, two at most; the change watch
  // carrying the accepted speed. Across processes ether carries this best-effort event over TCP (multicastDisabled),
  // so "once" and "in order" check that configuration, not what Sen declares for the event.
  {
    const auto& events = consumer.events;
    const uint64_t seen = dronesSeen(consumer);
    bench.check(eventsRow,
                "a registration on every drone seen",
                events.registered && *events.registered > 0 && *events.registered == seen,
                "registered " + Bench::show(events.registered.asOptional()) + ", drones seen " + std::to_string(seen));

    // the raises in the consumer's window at the fleets' cadence, less one in flight at the stop
    uint64_t window = 0;
    if (consumer.cyclesRun && setup.readHz != 0)
    {
      window = *consumer.cyclesRun * setup.publishHz / (setup.readHz * raiseEvery);
    }
    const uint64_t floor = std::min<uint64_t>(2U, window > 1U ? window - 1U : 0U);
    const bool allRecorded = events.registered && events.delivered && events.gaps && events.duplicates &&
                             events.outOfOrder && events.wrongArguments && events.fewestPerDrone && events.lastSpread;
    const bool everyDrone = allRecorded && *events.fewestPerDrone >= floor && *events.lastSpread <= 1U;
    bench.check(
      eventsRow,
      "every raise delivered once, in order, with its arguments",
      everyDrone && *events.gaps == 0 && *events.duplicates == 0 && *events.outOfOrder == 0 &&
        *events.wrongArguments == 0,
      "delivered " + Bench::show(events.delivered.asOptional()) + " on " + Bench::show(events.registered.asOptional()) +
        " drone(s), the fewest on one " + Bench::show(events.fewestPerDrone.asOptional()) + " against a floor of " +
        std::to_string(floor) + ", the last raise's spread " + Bench::show(events.lastSpread.asOptional()) +
        ", raised " + Bench::show(producer.raisesPerDrone.asOptional()) + " per drone; gaps " +
        Bench::show(events.gaps.asOptional()) + ", duplicates " + Bench::show(events.duplicates.asOptional()) +
        ", out of order " + Bench::show(events.outOfOrder.asOptional()) + ", wrong arguments " +
        Bench::show(events.wrongArguments.asOptional()) + "; first wrong: " + events.firstWrong);

    bench.check(eventsRow,
                "the change watch saw the accepted value",
                events.changeCarriedAccepted && *events.changeCarriedAccepted == 1,
                "changes seen " + Bench::show(events.changesSeen.asOptional()) + ", the accepted speed among them " +
                  Bench::show(events.changeCarriedAccepted.asOptional()));
  }

  report.recordedNotChecked = {
    "cycleNanos, wallNanos, loadAtStart, loadAtEnd: timings and the host's load, which depend on the machine",
    "commits, requestsSeenByOwner: the producer's own counts, which no consumer's figure is compared with",
    "drainsWithSequenceSpread, drainsWithInstantSpread: reported beside the worst spread, which is checked",
    "worstInstantSpreadNanos: a late producer cycle widens it, so the read's pairing of stamps is checked",
    "acceptedVisibleAfterCycles: a late owner cycle adds to it, so the commit the value came with is checked",
    "changesSeen: reported beside the change watch's check, which asks whether one carried the accepted value",
    "raisesPerDrone: reported beside the deliveries, which are checked against the fleets' cadence over the run",
  };
  return report;
}

}  // namespace harness
