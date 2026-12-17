// === HarnessWatcherDocument.cs =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Text.Json;

namespace Sen.Model.Tests
{
    // The consumer's run document, what watcher.cpp writes at its unregistered: the setup it was given and every
    // counter it kept, the producer's fields present and unrecorded.
    internal sealed partial class HarnessWatcher
    {
        // Written once the kernel has joined, so nothing else touches the counters.
        internal void WriteDocument(string path)
        {
            lock (gate_)
            {
                Answers();
                CallAnswers();
                long wall = Nanoseconds(Stopwatch.GetTimestamp() - started_);
                long[] samples = cycleSamples_.ToArray();
                Array.Sort(samples);
                RunDocumentJson.Write(path, delegate(Utf8JsonWriter json)
                {
                    json.WriteStartObject("setup");
                    json.WriteString("binding", "cs");
                    json.WriteString("role", "consumer");
                    json.WriteNumber("entitiesInWorld", setup_.EntitiesInWorld);
                    json.WriteNumber("entitiesVisible", setup_.EntitiesVisible);
                    json.WriteNumber("publishHz", setup_.PublishHz);
                    json.WriteNumber("readHz", setup_.ReadHz);
                    json.WriteNumber("cyclesRequested", setup_.Cycles);
                    RunDocumentJson.Real(json, "maxMissedFraction", setup_.MaxMissedFraction);
                    json.WriteNumber("netnInWorld", setup_.NetnInWorld);
                    json.WriteNumber("netnVisible", setup_.NetnVisible);
                    json.WriteNumber("processes", setup_.Processes);
                    // The C# tests do not run on a sanitizer build.
                    json.WriteBoolean("sanitized", false);
                    json.WriteEndObject();

                    RunDocumentJson.Count(json, "cyclesRun", cycle_);
                    RunDocumentJson.Count(json, "rowsRead", rowsRead_);
                    RunDocumentJson.Count(json, "rowsWithSpatialFP", rowsWithSpatialFP_);
                    RunDocumentJson.Count(json, "rowsWrongValue", rowsWrongValue_);
                    WriteProducers(json);
                    WriteNetn(json);
                    WriteRequests(json);
                    WriteCalls(json);
                    WriteEvents(json);
                    RunDocumentJson.Timing(json, "cycleNanos", samples);
                    RunDocumentJson.Nanos(json, "wallNanos", wall);
                    json.WriteString("loadAtStart", loadAtStart_);
                    json.WriteString("loadAtEnd", ReadLoadAverage());

                    // the producer's side, which a consumer does not record
                    RunDocumentJson.Count(json, "commits", null);
                    RunDocumentJson.Count(json, "objectsPublished", null);
                    RunDocumentJson.Count(json, "netnPublished", null);
                    RunDocumentJson.Count(json, "requestsSeenByOwner", null);
                    RunDocumentJson.Count(json, "requestsRefusedByOwnerHook", null);
                    RunDocumentJson.Count(json, "requestAppliedAt", null);
                    RunDocumentJson.Count(json, "raisesPerDrone", null);
                });
            }
        }

        private void WriteProducers(Utf8JsonWriter json)
        {
            json.WriteStartArray("producers");
            foreach (KeyValuePair<ulong, ProducerCounters> entry in producers_)
            {
                ulong expected = 0;
                ulong observed = 0;
                ulong missed = 0;
                ulong decreases = 0;
                ulong neverAdvanced = 0;
                foreach (ObjectSeen seen in objects_.Values)
                {
                    if (seen.Producer != entry.Key)
                    {
                        continue;
                    }
                    ulong span = seen.Last >= seen.First ? seen.Last - seen.First + 1 : 0;
                    expected += span;
                    observed += seen.Observed;
                    missed += span > seen.Observed ? span - seen.Observed : 0;
                    decreases += seen.Decreases;
                    neverAdvanced += seen.Observed <= 1 ? 1UL : 0UL;
                }
                ProducerCounters counters = entry.Value;
                json.WriteStartObject();
                json.WriteNumber("producerId", entry.Key);
                RunDocumentJson.Count(json, "objectsSeen", counters.Objects);
                RunDocumentJson.Count(json, "updatesExpected", expected);
                RunDocumentJson.Count(json, "updatesObserved", observed);
                RunDocumentJson.Count(json, "updatesMissed", missed);
                RunDocumentJson.Count(json, "sequenceDecreases", decreases);
                RunDocumentJson.Count(json, "objectsNeverAdvanced", neverAdvanced);
                RunDocumentJson.Count(json, "worstSequenceSpread", counters.WorstSequenceSpread);
                RunDocumentJson.Count(json, "drainsWithSequenceSpread", counters.DrainsWithSequenceSpread);
                RunDocumentJson.Nanos(json, "worstInstantSpreadNanos", counters.WorstInstantSpread);
                RunDocumentJson.Count(json, "drainsWithInstantSpread", counters.DrainsWithInstantSpread);
                RunDocumentJson.Count(json, "drainsMispaired", counters.DrainsMispaired);
                json.WriteEndObject();
            }
            json.WriteEndArray();
        }

        private void WriteNetn(Utf8JsonWriter json)
        {
            json.WriteStartObject("netn");
            RunDocumentJson.Count(json, "objectsSeen", netnObjects_);
            RunDocumentJson.Count(json, "rowsRead", netnRows_);
            uniqueId_.Write(json, "uniqueId");
            status_.Write(json, "status");
            sourceUnit_.Write(json, "sourceUnit");
            embeddedUnitList_.Write(json, "embeddedUnitList");
            callsign_.Write(json, "callsign");
            activity_.Write(json, "activity");
            route_.Write(json, "route");
            destination_.Write(json, "destination");
            symbolId_.Write(json, "symbolId");
            json.WriteEndObject();
        }

        private void WriteRequests(Utf8JsonWriter json)
        {
            json.WriteStartObject("requests");
            RunDocumentJson.Count(json, "made", (ulong)asked_.Count);
            RunDocumentJson.Count(json, "accepted", accepted_);
            RunDocumentJson.Count(json, "acceptedVisibleAfterCycles",
                                  visibleAt_.HasValue ? visibleAt_.Value - requestCycle_ : (ulong?)null);
            RunDocumentJson.Count(json, "acceptedFirstRead", acceptedFirstRead_);
            RunDocumentJson.Count(json, "otherLastRead", otherLastRead_);
            RunDocumentJson.Count(json, "refusedByRange", refusedByRange_);
            RunDocumentJson.Count(json, "refusedByOwner", refusedByOwner_);
            RunDocumentJson.Count(json, "refusedOtherwise", refusedOtherwise_);
            RunDocumentJson.Count(json, "failed", failed_);
            json.WriteString("firstRefusalText", firstRefusalText_);
            json.WriteEndObject();
        }

        // A call whose task has not ended when the document is written is counted with the failures.
        private void WriteCalls(Utf8JsonWriter json)
        {
            ulong made = (ulong)calls_.Count;
            ulong answered = answeredCpp_ + answeredCs_ + answeredWrong_ + callsFailed_;
            json.WriteStartObject("calls");
            RunDocumentJson.Count(json, "made", made);
            RunDocumentJson.Count(json, "answeredCpp", answeredCpp_);
            RunDocumentJson.Count(json, "answeredCs", answeredCs_);
            RunDocumentJson.Count(json, "answeredWrong", answeredWrong_);
            RunDocumentJson.Count(json, "failed", callsFailed_ + (made > answered ? made - answered : 0UL));
            json.WriteString("firstWrong", firstWrong_);
            json.WriteEndObject();
        }

        private void WriteEvents(Utf8JsonWriter json)
        {
            json.WriteStartObject("events");
            RunDocumentJson.Count(json, "registered", eventsRegistered_);
            RunDocumentJson.Count(json, "delivered", delivered_);
            RunDocumentJson.Count(json, "gaps", gaps_);
            RunDocumentJson.Count(json, "duplicates", duplicates_);
            RunDocumentJson.Count(json, "outOfOrder", outOfOrder_);
            RunDocumentJson.Count(json, "wrongArguments", wrongArguments_);
            ulong fewest = registeredIds_.Count == 0 ? 0UL : ulong.MaxValue;
            ulong lowest = ulong.MaxValue;
            ulong highest = 0UL;
            foreach (ObjectId id in registeredIds_)
            {
                ArrivalsSeen seen;
                if (!arrivals_.TryGetValue(id, out seen))
                {
                    seen = new ArrivalsSeen();
                }
                fewest = Math.Min(fewest, seen.Count);
                lowest = Math.Min(lowest, seen.Last);
                highest = Math.Max(highest, seen.Last);
            }
            RunDocumentJson.Count(json, "fewestPerDrone", fewest);
            RunDocumentJson.Count(json, "lastSpread", registeredIds_.Count == 0 ? 0UL : highest - lowest);
            RunDocumentJson.Count(json, "changesSeen", changesSeen_);
            RunDocumentJson.Count(json, "changeCarriedAccepted", changeCarriedAccepted_ ? 1UL : 0UL);
            json.WriteString("firstWrong", firstEventWrong_);
            json.WriteEndObject();
        }
    }
}
