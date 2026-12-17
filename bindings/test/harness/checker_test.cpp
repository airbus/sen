// === checker_test.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The checker over documents written here: a pair that passes, then one wrong figure per check, each failing that
// check and no other.

#include "src/checker.h"
#include "src/document.h"
#include "stl/harness.stl.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

namespace
{

using harness::check;
using harness::RunDocument;

struct Pair
{
  RunDocument consumer;
  RunDocument producer;
};

Pair passing()
{
  Pair pair;
  auto& c = pair.consumer;
  c.setup.binding = "cpp";
  c.setup.role = "consumer";
  c.setup.entitiesInWorld = 60;
  c.setup.entitiesVisible = 20;
  c.setup.publishHz = 30;
  c.setup.readHz = 60;
  c.setup.cyclesRequested = 120;
  c.setup.maxMissedFraction = 0.05;
  c.setup.netnInWorld = 30;
  c.setup.netnVisible = 10;
  c.setup.processes = 1;
  c.cyclesRun.emplace(120);
  c.rowsRead.emplace(3600);
  c.rowsWithSpatialFP.emplace(3600);
  c.rowsWrongValue.emplace(0);
  harness::ProducerSeen seen;
  seen.producerId = 1;
  seen.objectsSeen.emplace(20);
  seen.updatesExpected.emplace(1200);
  seen.updatesObserved.emplace(1190);
  seen.updatesMissed.emplace(10);
  seen.sequenceDecreases.emplace(0);
  seen.objectsNeverAdvanced.emplace(0);
  seen.worstSequenceSpread.emplace(1);
  seen.drainsWithSequenceSpread.emplace(3);
  seen.worstInstantSpreadNanos.emplace(33000000);
  seen.drainsWithInstantSpread.emplace(3);
  seen.drainsMispaired.emplace(0);
  c.producers.push_back(seen);
  c.netn.objectsSeen.emplace(10);
  c.netn.rowsRead.emplace(1200);
  for (auto* attribute: {&c.netn.uniqueId, &c.netn.status, &c.netn.callsign})
  {
    attribute->rowsPresent.emplace(1200);
    attribute->rowsWrong.emplace(0);
  }
  for (auto* attribute: {&c.netn.sourceUnit,
                         &c.netn.embeddedUnitList,
                         &c.netn.activity,
                         &c.netn.route,
                         &c.netn.destination,
                         &c.netn.symbolId})
  {
    attribute->rowsPresent.emplace(900);
    attribute->rowsWrong.emplace(0);
  }
  c.requests.made.emplace(3);
  c.requests.accepted.emplace(1);
  c.requests.acceptedVisibleAfterCycles.emplace(2);
  c.requests.acceptedFirstRead.emplace(9);
  c.requests.otherLastRead.emplace(8);
  c.requests.refusedByRange.emplace(1);
  c.requests.refusedByOwner.emplace(1);
  c.requests.refusedOtherwise.emplace(0);
  c.requests.failed.emplace(0);
  c.requests.firstRefusalText = "800.000000 is out of the range [0.000000, 700.000000]";
  c.calls.made.emplace(20);
  c.calls.answeredCpp.emplace(20);
  c.calls.answeredCs.emplace(0);
  c.calls.answeredWrong.emplace(0);
  c.calls.failed.emplace(0);
  c.events.registered.emplace(20);
  c.events.delivered.emplace(200);
  c.events.gaps.emplace(0);
  c.events.duplicates.emplace(0);
  c.events.outOfOrder.emplace(0);
  c.events.wrongArguments.emplace(0);
  c.events.fewestPerDrone.emplace(10);
  c.events.lastSpread.emplace(0);
  c.events.changesSeen.emplace(1);
  c.events.changeCarriedAccepted.emplace(1);
  c.cycleNanos.count.emplace(119);
  c.cycleNanos.min.emplace(1000);
  c.cycleNanos.median.emplace(2000);
  c.cycleNanos.worst.emplace(9000);
  c.wallNanos.emplace(2000000000);

  auto& p = pair.producer;
  p.setup = c.setup;
  p.setup.role = "producer";
  p.commits.emplace(60);
  p.objectsPublished.emplace(60);
  p.netnPublished.emplace(30);
  p.requestsSeenByOwner.emplace(2);
  p.requestsRefusedByOwnerHook.emplace(1);
  p.requestAppliedAt.emplace(9);
  p.raisesPerDrone.emplace(12);
  return pair;
}

// The wrong figure must fail the named check and leave every other one passing.
void expectOnly(const Pair& pair, const std::string& assertion)
{
  const auto report = check(pair.consumer, pair.producer);
  const auto* finding = report.find(assertion);
  ASSERT_NE(finding, nullptr) << "no check named '" << assertion << "'\n" << report.text();
  EXPECT_FALSE(finding->passed) << report.text();
  for (const auto& other: report.findings)
  {
    if (other.assertion != assertion)
    {
      EXPECT_TRUE(other.passed) << other.assertion << " failed beside '" << assertion << "'\n" << report.text();
    }
  }
}

}  // namespace

/// @test
/// Verifies a pair of documents with every figure in bounds passes every check, and the report checks each behaviour.
/// The tests below name each check.
TEST(Checker, aPassingPairPasses)
{
  const auto pair = passing();
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();
  for (const char* row: {"Reading", "Requesting", "Calling", "Events"})
  {
    const auto checked = std::any_of(report.findings.begin(),
                                     report.findings.end(),
                                     [row](const harness::Finding& finding) { return finding.row == row; });
    EXPECT_TRUE(checked) << "no " << row << " check\n" << report.text();
  }
}

/// @test
/// Verifies the documents pass the same after Sen's JSON conversion there and back, and come back unchanged.
TEST(Checker, theReportSurvivesTheJsonRoundTrip)
{
  const auto pair = passing();
  const auto consumer = harness::fromJson(harness::toJson(pair.consumer));
  const auto producer = harness::fromJson(harness::toJson(pair.producer));
  EXPECT_TRUE(check(consumer, producer).passed()) << check(consumer, producer).text();
  EXPECT_EQ(harness::toJson(consumer), harness::toJson(pair.consumer));
}

/// @test
/// Verifies a counter whose key is missing from the JSON reads as unrecorded, not as zero, and fails its check.
TEST(Checker, aCounterAbsentFromTheJsonIsUnrecordedAndNotZero)
{
  auto pair = passing();
  auto json = harness::toJson(pair.consumer);
  const auto at = json.find("\"rowsWrongValue\"");
  ASSERT_NE(at, std::string::npos);
  const auto end = json.find('\n', at);
  json.erase(at, end - at + 1);
  const auto consumer = harness::fromJson(json);
  EXPECT_FALSE(consumer.rowsWrongValue.has_value());
  const auto report = check(consumer, pair.producer);
  const auto* finding = report.find("orientation and velocity read as published");
  ASSERT_NE(finding, nullptr);
  EXPECT_FALSE(finding->passed);
  EXPECT_NE(finding->detail.find("unrecorded"), std::string::npos) << finding->detail;
}

/// @test
/// Verifies a counter written as null reads as unrecorded and fails its check alone.
TEST(Checker, aNullCounterIsUnrecordedAndNotZero)
{
  auto pair = passing();
  pair.consumer.rowsWrongValue.reset();
  const auto consumer = harness::fromJson(harness::toJson(pair.consumer));
  EXPECT_FALSE(consumer.rowsWrongValue.has_value());
  expectOnly({consumer, pair.producer}, "orientation and velocity read as published");
}

/// @test
/// Verifies a run parameter left at zero fails the setup check.
TEST(Checker, aParameterMissingFailsTheSetup)
{
  auto pair = passing();
  pair.consumer.setup.cyclesRequested = 0;
  expectOnly(pair, "N of M at P and R, all stated, N <= M");
}

/// @test
/// Verifies a run that states neither one process nor two fails the setup check.
TEST(Checker, aRunThatStatesNoProcessCountFailsTheSetup)
{
  auto pair = passing();
  pair.consumer.setup.processes = 0;
  expectOnly(pair, "N of M at P and R, all stated, N <= M");
}

/// @test
/// Verifies a consumer that ran fewer cycles than requested fails.
TEST(Checker, aRunShortOfItsCyclesFails)
{
  auto pair = passing();
  pair.consumer.cyclesRun.emplace(60);
  expectOnly(pair, "the consumer ran the cycles requested");
}

/// @test
/// Verifies a producer that published fewer than M drones fails.
TEST(Checker, aProducerShortOfMFails)
{
  auto pair = passing();
  pair.producer.objectsPublished.emplace(59);
  expectOnly(pair, "the producer published M objects");
}

/// @test
/// Verifies a consumer that read no row fails.
TEST(Checker, noRowsFails)
{
  auto pair = passing();
  pair.consumer.rowsRead.emplace(0);
  pair.consumer.rowsWithSpatialFP.emplace(0);
  expectOnly(pair, "rows were read");
}

/// @test
/// Verifies a row whose Spatial is not the SpatialFPStruct alternative fails.
TEST(Checker, aRowWithoutSpatialFPFails)
{
  auto pair = passing();
  pair.consumer.rowsWithSpatialFP.emplace(2399);
  expectOnly(pair, "Spatial present in every row as SpatialFPStruct");
}

/// @test
/// Verifies a row whose orientation or velocity differs from the expected value fails.
TEST(Checker, aWrongValueFails)
{
  auto pair = passing();
  pair.consumer.rowsWrongValue.emplace(1);
  expectOnly(pair, "orientation and velocity read as published");
}

/// @test
/// Verifies a visible drone the consumer never saw fails.
TEST(Checker, anEntityNeverSeenFails)
{
  auto pair = passing();
  pair.consumer.producers[0].objectsSeen.emplace(19);
  pair.consumer.calls.made.emplace(19);  // a drone never seen is never called, nor registered on
  pair.consumer.calls.answeredCpp.emplace(19);
  pair.consumer.events.registered.emplace(19);
  expectOnly(pair, "every visible entity seen, N of M");
}

/// @test
/// Verifies a sequence read going back fails in one process.
TEST(Checker, aSequenceDecreaseFails)
{
  auto pair = passing();
  pair.consumer.producers[0].sequenceDecreases.emplace(1);
  expectOnly(pair, "producer 1: the sequence never decreases");
}

/// @test
/// Verifies an object whose sequence never rose while it was read fails.
TEST(Checker, anObjectWhoseSequenceStoodStillFails)
{
  auto pair = passing();
  pair.consumer.producers[0].objectsNeverAdvanced.emplace(1);
  expectOnly(pair, "producer 1: no object's sequence stood still");
}

/// @test
/// Verifies one read holding sequences two apart from one producer fails in one process.
TEST(Checker, aSequenceSpreadOfTwoFails)
{
  auto pair = passing();
  pair.consumer.producers[0].worstSequenceSpread.emplace(2);
  expectOnly(pair, "producer 1: sequence spread within one read at most 1");
}

/// @test
/// Verifies an instant spread of two producer periods passes: a producer cycle that ran late puts two adjacent commits
/// that far apart, and the read is not at fault.
TEST(Checker, anInstantSpreadOfTwoPeriodsPasses)
{
  auto pair = passing();
  pair.consumer.producers[0].worstInstantSpreadNanos.emplace(66666666);
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();
}

/// @test
/// Verifies a read that put one sequence under two stamps fails.
TEST(Checker, aSequenceUnderTwoStampsFails)
{
  auto pair = passing();
  pair.consumer.producers[0].worstSequenceSpread.emplace(0);
  pair.consumer.producers[0].worstInstantSpreadNanos.emplace(0);
  pair.consumer.producers[0].drainsMispaired.emplace(1);
  expectOnly(pair, "producer 1: each read pairs a sequence with one stamp");
}

/// @test
/// Verifies a document that does not record the pairing of sequences and stamps fails.
TEST(Checker, aPairingNotRecordedFails)
{
  auto pair = passing();
  pair.consumer.producers[0].drainsMispaired.reset();
  expectOnly(pair, "producer 1: each read pairs a sequence with one stamp");
}

/// @test
/// Verifies spreads and mispaired reads pass across processes, where a read may mix a producer's commits: they are
/// recorded, not checked.
TEST(Checker, acrossProcessesSpreadsOfTwoPass)
{
  auto pair = passing();
  pair.consumer.setup.processes = 2;
  pair.consumer.producers[0].worstSequenceSpread.emplace(2);
  pair.consumer.producers[0].worstInstantSpreadNanos.emplace(66666666);
  pair.consumer.producers[0].drainsMispaired.emplace(2);
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();
}

/// @test
/// Verifies an instant spread the document does not record fails across processes too.
TEST(Checker, acrossProcessesASpreadNotRecordedFails)
{
  auto pair = passing();
  pair.consumer.setup.processes = 2;
  pair.consumer.producers[0].worstInstantSpreadNanos.reset();
  expectOnly(pair, "producer 1: instant spread within one read, recorded");
}

/// @test
/// Verifies a pairing the document does not record fails across processes too.
TEST(Checker, acrossProcessesAPairingNotRecordedFails)
{
  auto pair = passing();
  pair.consumer.setup.processes = 2;
  pair.consumer.producers[0].drainsMispaired.reset();
  expectOnly(pair, "producer 1: the pairing of sequences and stamps, recorded across processes");
}

/// @test
/// Verifies sequence decreases pass across processes, where an older update can land after a newer one, under a check
/// that says they are recorded.
TEST(Checker, acrossProcessesADecreasePasses)
{
  auto pair = passing();
  pair.consumer.setup.processes = 2;
  pair.consumer.producers[0].sequenceDecreases.emplace(4);
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();
  EXPECT_NE(report.find("producer 1: sequence decreases, recorded across processes"), nullptr) << report.text();
}

/// @test
/// Verifies decreases the document does not record fail across processes too.
TEST(Checker, acrossProcessesADecreaseNotRecordedFails)
{
  auto pair = passing();
  pair.consumer.setup.processes = 2;
  pair.consumer.producers[0].sequenceDecreases.reset();
  expectOnly(pair, "producer 1: sequence decreases, recorded across processes");
}

/// @test
/// Verifies a missed fraction over the run's bound fails.
TEST(Checker, aMissedFractionOverTheBoundFails)
{
  auto pair = passing();
  pair.consumer.producers[0].updatesMissed.emplace(61);
  expectOnly(pair, "producer 1: the missed fraction is under the bound");
}

/// @test
/// Verifies a sanitized consumer's missed fraction, over the bound, passes as recorded: such a consumer falls behind
/// the producer. The document goes through the JSON, as the watcher hands it over.
TEST(Checker, aSanitizedRunRecordsTheMissedFraction)
{
  auto pair = passing();
  pair.consumer.setup.sanitized = true;
  pair.consumer.producers[0].updatesMissed.emplace(1134);
  const auto consumer = harness::fromJson(harness::toJson(pair.consumer));
  const auto report = check(consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();
  EXPECT_NE(report.find("producer 1: the missed fraction, recorded on a sanitized build"), nullptr) << report.text();
}

/// @test
/// Verifies a sanitized run that does not record its missed count fails.
TEST(Checker, aSanitizedRunWithTheMissedCountNotRecordedFails)
{
  auto pair = passing();
  pair.consumer.setup.sanitized = true;
  pair.consumer.producers[0].updatesMissed.reset();
  expectOnly(pair, "producer 1: the missed fraction, recorded on a sanitized build");
}

/// @test
/// Verifies a consumer that saw no producer fails.
TEST(Checker, noProducerSeenFails)
{
  auto pair = passing();
  pair.consumer.producers.clear();
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_FALSE(report.passed());
  ASSERT_NE(report.find("at least one producer was seen"), nullptr);
  EXPECT_FALSE(report.find("at least one producer was seen")->passed);
}

/// @test
/// Verifies a request with no answer fails.
TEST(Checker, aRequestNeverAnsweredFails)
{
  auto pair = passing();
  pair.consumer.requests.made.emplace(4);
  expectOnly(pair, "every request answered");
}

/// @test
/// Verifies a run where no request was accepted fails.
TEST(Checker, noAcceptedRequestFails)
{
  auto pair = passing();
  pair.consumer.requests.accepted.emplace(0);
  pair.consumer.requests.made.emplace(2);
  expectOnly(pair, "the request inside the range accepted");
}

/// @test
/// Verifies an accepted value the consumer never read fails.
TEST(Checker, anAcceptedValueNeverVisibleFails)
{
  auto pair = passing();
  pair.consumer.requests.acceptedVisibleAfterCycles.reset();
  expectOnly(pair, "the accepted value read, its cycles recorded");
}

/// @test
/// Verifies an accepted value read four consumer cycles after the request passes: a late owner cycle adds one to the
/// usual three, so the count is recorded, not checked.
TEST(Checker, anAcceptedValueVisibleLatePasses)
{
  auto pair = passing();
  pair.consumer.requests.acceptedVisibleAfterCycles.emplace(4);
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();
}

/// @test
/// Verifies an accepted value read under a sequence before the commit that applied it fails.
TEST(Checker, anAcceptedValueReadBeforeTheCommitThatAppliedItFails)
{
  auto pair = passing();
  pair.consumer.requests.acceptedFirstRead.emplace(8);
  expectOnly(pair, "the accepted value read with the commit that applied it");
}

/// @test
/// Verifies another value read at or after the commit that applied the accepted one fails.
TEST(Checker, anotherValueReadAtTheCommitThatAppliedTheAcceptedOneFails)
{
  auto pair = passing();
  pair.consumer.requests.otherLastRead.emplace(9);
  pair.consumer.requests.acceptedFirstRead.emplace(10);
  expectOnly(pair, "the accepted value read with the commit that applied it");
}

/// @test
/// Verifies a producer that recorded no commit applying the accepted value fails.
TEST(Checker, aProducerThatRecordedNoApplyingCommitFails)
{
  auto pair = passing();
  pair.producer.requestAppliedAt.reset();
  expectOnly(pair, "the accepted value read with the commit that applied it");
}

/// @test
/// Verifies a consumer that saw the accepted value and filed no row for it fails: the record is missing, not the
/// value.
TEST(Checker, aValueSeenWithNoRowFiledFails)
{
  auto pair = passing();
  pair.consumer.requests.acceptedFirstRead.reset();
  expectOnly(pair, "the accepted value read with the commit that applied it");
}

/// @test
/// Verifies an accepted value read under an earlier commit passes across processes, where a row may pair a confirmed
/// cruise speed with a best-effort spatial a commit older.
TEST(Checker, acrossProcessesAValueReadUnderAnEarlierCommitIsRecorded)
{
  auto pair = passing();
  pair.consumer.setup.processes = 2;
  pair.consumer.requests.acceptedFirstRead.emplace(8);
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();
}

/// @test
/// Verifies an applying commit the producer did not record fails across processes too.
TEST(Checker, acrossProcessesAnUnrecordedApplyingCommitFails)
{
  auto pair = passing();
  pair.consumer.setup.processes = 2;
  pair.producer.requestAppliedAt.reset();
  expectOnly(pair, "the commit the accepted value came with, recorded across processes");
}

/// @test
/// Verifies a consumer that first read the accepted value at the commit after the applying one passes: a late consumer
/// cycle can skip the applying commit.
TEST(Checker, aConsumerThatSkippedTheApplyingCommitPasses)
{
  auto pair = passing();
  pair.consumer.requests.acceptedFirstRead.emplace(10);
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();
}

/// @test
/// Verifies an accepted value read many cycles late passes across processes: the cycles are recorded and only the
/// value's arrival is checked.
TEST(Checker, acrossProcessesAValueVisibleLatePasses)
{
  auto pair = passing();
  pair.consumer.setup.processes = 2;
  pair.consumer.requests.acceptedVisibleAfterCycles.emplace(40);
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();
}

/// @test
/// Verifies an accepted value never read fails across processes too.
TEST(Checker, acrossProcessesAValueNeverVisibleFails)
{
  auto pair = passing();
  pair.consumer.setup.processes = 2;
  pair.consumer.requests.acceptedVisibleAfterCycles.reset();
  expectOnly(pair, "the accepted value read, its cycles recorded");
}

/// @test
/// Verifies a run where the range refused no request fails.
TEST(Checker, noRangeRefusalFails)
{
  auto pair = passing();
  pair.consumer.requests.refusedByRange.emplace(0);
  pair.consumer.requests.accepted.emplace(2);
  expectOnly(pair, "one request outside the range refused with the range text");
}

/// @test
/// Verifies a run where the owner's hook refused no request fails.
TEST(Checker, noOwnerRefusalFails)
{
  auto pair = passing();
  pair.consumer.requests.refusedByOwner.emplace(0);
  pair.consumer.requests.accepted.emplace(2);
  pair.producer.requestsRefusedByOwnerHook.emplace(0);
  expectOnly(pair, "one request refused by the owner's hook");
}

/// @test
/// Verifies a refusal the owner's hook counted and the consumer never saw fails.
TEST(Checker, anOwnerRefusalTheConsumerNeverSawFails)
{
  auto pair = passing();
  pair.producer.requestsRefusedByOwnerHook.emplace(2);
  expectOnly(pair, "one request refused by the owner's hook");
}

/// @test
/// Verifies a request refused with a text that names neither the range nor the owner fails.
TEST(Checker, aRefusalForAnotherReasonFails)
{
  auto pair = passing();
  pair.consumer.requests.refusedOtherwise.emplace(1);
  pair.consumer.requests.made.emplace(4);
  expectOnly(pair, "no request refused for another reason or failed");
}

// the NETN half

/// @test
/// Verifies a run with no NETN aircraft fails the setup check.
TEST(Checker, aRunWithoutNetnAircraftFailsTheSetup)
{
  auto pair = passing();
  pair.consumer.setup.netnInWorld = 0;
  pair.consumer.setup.netnVisible = 0;
  pair.consumer.netn.objectsSeen.emplace(0);
  pair.producer.netnPublished.emplace(0);
  expectOnly(pair, "N of M at P and R, all stated, N <= M");
}

/// @test
/// Verifies a producer that published fewer than M' NETN aircraft fails.
TEST(Checker, aProducerShortOfNetnAircraftFails)
{
  auto pair = passing();
  pair.producer.netnPublished.emplace(29);
  expectOnly(pair, "the producer published M' NETN aircraft");
}

/// @test
/// Verifies a visible NETN aircraft the consumer never saw fails.
TEST(Checker, aNetnAircraftNeverSeenFails)
{
  auto pair = passing();
  pair.consumer.netn.objectsSeen.emplace(9);
  expectOnly(pair, "netn: N' of M' NETN aircraft seen");
}

/// @test
/// Verifies a consumer that read no NETN row fails that check.
TEST(Checker, noNetnRowsFails)
{
  auto pair = passing();
  pair.consumer.netn.rowsRead.emplace(0);
  const auto report = check(pair.consumer, pair.producer);
  const auto* finding = report.find("netn: rows were read");
  ASSERT_NE(finding, nullptr);
  EXPECT_FALSE(finding->passed) << report.text();
}

/// @test
/// Verifies a NETN counter written as null reads as unrecorded and fails its check alone.
TEST(Checker, aNetnCounterAbsentFromTheJsonIsUnrecordedAndNotZero)
{
  auto pair = passing();
  pair.consumer.netn.status.rowsWrong.reset();
  const auto consumer = harness::fromJson(harness::toJson(pair.consumer));
  EXPECT_FALSE(consumer.netn.status.rowsWrong.has_value());
  expectOnly({consumer, pair.producer}, "netn: status read as published in every row");
}

/// @test
/// Verifies a wrong uniqueId fails.
TEST(Checker, aWrongUniqueIdFails)
{
  auto pair = passing();
  pair.consumer.netn.uniqueId.rowsWrong.emplace(1);
  expectOnly(pair, "netn: uniqueId read as published in every row");
}

/// @test
/// Verifies a wrong status fails.
TEST(Checker, aWrongStatusFails)
{
  auto pair = passing();
  pair.consumer.netn.status.rowsWrong.emplace(1);
  expectOnly(pair, "netn: status read as published in every row");
}

/// @test
/// Verifies a required attribute absent from one row fails.
TEST(Checker, aRequiredAttributeAbsentInOneRowFails)
{
  auto pair = passing();
  pair.consumer.netn.callsign.rowsPresent.emplace(1199);
  expectOnly(pair, "netn: callsign read as published in every row");
}

/// @test
/// Verifies a wrong sourceUnit fails.
TEST(Checker, aWrongSourceUnitFails)
{
  auto pair = passing();
  pair.consumer.netn.sourceUnit.rowsWrong.emplace(1);
  expectOnly(pair, "netn: sourceUnit read as published, present in some rows and absent in others");
}

/// @test
/// Verifies an optional attribute present in no row fails.
TEST(Checker, anOptionalNeverPresentFails)
{
  auto pair = passing();
  pair.consumer.netn.embeddedUnitList.rowsPresent.emplace(0);
  expectOnly(pair, "netn: embeddedUnitList read as published, present in some rows and absent in others");
}

/// @test
/// Verifies a wrong activity fails.
TEST(Checker, aWrongActivityFails)
{
  auto pair = passing();
  pair.consumer.netn.activity.rowsWrong.emplace(1);
  expectOnly(pair, "netn: activity read as published, present in some rows and absent in others");
}

/// @test
/// Verifies a wrong route fails.
TEST(Checker, aWrongRouteFails)
{
  auto pair = passing();
  pair.consumer.netn.route.rowsWrong.emplace(1);
  expectOnly(pair, "netn: route read as published, present in some rows and absent in others");
}

/// @test
/// Verifies a wrong destination fails.
TEST(Checker, aWrongDestinationFails)
{
  auto pair = passing();
  pair.consumer.netn.destination.rowsWrong.emplace(1);
  expectOnly(pair, "netn: destination read as published, present in some rows and absent in others");
}

/// @test
/// Verifies an optional attribute present in every row fails.
TEST(Checker, anOptionalAlwaysPresentFails)
{
  auto pair = passing();
  pair.consumer.netn.symbolId.rowsPresent.emplace(1200);
  expectOnly(pair, "netn: symbolId read as published, present in some rows and absent in others");
}

/// @test
/// Verifies a drone seen and never called fails.
TEST(Checker, aDroneSeenAndNotCalledFails)
{
  auto pair = passing();
  pair.consumer.calls.made.emplace(19);
  pair.consumer.calls.answeredCpp.emplace(19);
  expectOnly(pair, "a call on every drone seen");
}

/// @test
/// Verifies a call that failed or was never answered fails.
TEST(Checker, aCallFailedOrUnansweredFails)
{
  auto pair = passing();
  pair.consumer.calls.answeredCpp.emplace(19);
  pair.consumer.calls.failed.emplace(1);
  pair.consumer.calls.firstWrong = "Deadline: the call ran past its deadline";
  expectOnly(pair, "every call answered");
}

/// @test
/// Verifies an answer that is not the drone's own text fails.
TEST(Checker, anAnswerNotTheDronesOwnTextFails)
{
  auto pair = passing();
  pair.consumer.calls.answeredCpp.emplace(19);
  pair.consumer.calls.answeredWrong.emplace(1);
  expectOnly(pair, "every answer the drone's own text, from its owner's body");
}

/// @test
/// Verifies an answer carrying the other binding's mark fails.
TEST(Checker, anAnswerFromTheOtherBindingsBodyFails)
{
  auto pair = passing();
  pair.consumer.calls.answeredCpp.emplace(19);
  pair.consumer.calls.answeredCs.emplace(1);
  expectOnly(pair, "every answer the drone's own text, from its owner's body");
}

/// @test
/// Verifies a drone seen and never registered on fails.
TEST(Checker, aDroneSeenAndNotRegisteredOnFails)
{
  auto pair = passing();
  pair.consumer.events.registered.emplace(19);
  expectOnly(pair, "a registration on every drone seen");
}

/// @test
/// Verifies a raise the consumer missed fails.
TEST(Checker, aRaiseMissedFails)
{
  auto pair = passing();
  pair.consumer.events.gaps.emplace(20);
  pair.consumer.events.firstWrong = "on 1-0: 1-0#4 after #2";
  expectOnly(pair, "every raise delivered once, in order, with its arguments");
}

/// @test
/// Verifies a raise delivered twice fails.
TEST(Checker, aRaiseDeliveredTwiceFails)
{
  auto pair = passing();
  pair.consumer.events.duplicates.emplace(1);
  expectOnly(pair, "every raise delivered once, in order, with its arguments");
}

/// @test
/// Verifies a raise delivered out of order fails.
TEST(Checker, aRaiseOutOfOrderFails)
{
  auto pair = passing();
  pair.consumer.events.outOfOrder.emplace(1);
  expectOnly(pair, "every raise delivered once, in order, with its arguments");
}

/// @test
/// Verifies a waypoint that names another drone fails.
TEST(Checker, aWaypointNamingAnotherDroneFails)
{
  auto pair = passing();
  pair.consumer.events.wrongArguments.emplace(1);
  expectOnly(pair, "every raise delivered once, in order, with its arguments");
}

/// @test
/// Verifies a drone with fewer deliveries than the run's window allows fails.
TEST(Checker, aDroneWithFewerThanTwoDeliveriesFails)
{
  auto pair = passing();
  pair.consumer.events.fewestPerDrone.emplace(1);
  expectOnly(pair, "every raise delivered once, in order, with its arguments");
}

/// @test
/// Verifies a drone whose deliveries stopped two raises before another's fails.
TEST(Checker, aDroneWhoseDeliveriesStoppedFails)
{
  auto pair = passing();
  pair.consumer.events.lastSpread.emplace(2);
  expectOnly(pair, "every raise delivered once, in order, with its arguments");
}

/// @test
/// Verifies a run too short for two raises owes none, so a run with no delivery passes.
TEST(Checker, aRunTooShortForTwoRaisesAsksForNone)
{
  auto pair = passing();
  pair.consumer.setup.cyclesRequested = 10;  // one raise in the consumer's window, which may be in flight at its stop
  pair.producer.setup.cyclesRequested = 10;
  pair.consumer.cyclesRun.emplace(10);
  pair.producer.raisesPerDrone.emplace(1);
  pair.consumer.events.delivered.emplace(0);
  pair.consumer.events.fewestPerDrone.emplace(0);
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();
}

/// @test
/// Verifies a fleet that raised nothing fails: the deliveries owed come from the run's length, not the fleet's count.
TEST(Checker, aFleetThatNeverRaisesFails)
{
  auto pair = passing();
  pair.producer.raisesPerDrone.emplace(0);  // its own count says none were due; the run's length says twelve
  pair.consumer.events.delivered.emplace(0);
  pair.consumer.events.fewestPerDrone.emplace(0);
  expectOnly(pair, "every raise delivered once, in order, with its arguments");
}

/// @test
/// Verifies a change watch that never saw the accepted value fails.
TEST(Checker, aChangeWatchThatNeverSawTheAcceptedValueFails)
{
  auto pair = passing();
  pair.consumer.events.changeCarriedAccepted.emplace(0);
  expectOnly(pair, "the change watch saw the accepted value");
}

/// @test
/// Verifies a C# owner's answers pass with the C# mark and fail with the C++ one.
TEST(Checker, aCSharpOwnerIsCheckedByItsOwnMark)
{
  auto pair = passing();
  pair.producer.setup.binding = "cs";
  pair.consumer.calls.answeredCpp.emplace(0);
  pair.consumer.calls.answeredCs.emplace(20);
  const auto report = check(pair.consumer, pair.producer);
  EXPECT_TRUE(report.passed()) << report.text();

  pair.consumer.calls.answeredCpp.emplace(20);
  pair.consumer.calls.answeredCs.emplace(0);
  expectOnly(pair, "every answer the drone's own text, from its owner's body");
}
