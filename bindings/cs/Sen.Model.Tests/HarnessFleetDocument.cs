// === HarnessFleetDocument.cs =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System.Text.Json;

namespace Sen.Model.Tests
{
    // The producer's run document, what fleet.cpp writes at its unregistered: the setup it knows, its commits, what it
    // published and its drones' hook counts, every other field present and unrecorded. Written once the kernel joined.
    internal static class HarnessFleetDocument
    {
        private static readonly string[] Attributes =
        {
            "uniqueId", "status", "sourceUnit", "embeddedUnitList", "callsign", "activity", "route", "destination",
            "symbolId"
        };

        internal static void Write(string path, HarnessFleet fleet)
        {
            HarnessFleetSetup setup = fleet.Setup;
            RunDocumentJson.Write(path, delegate(Utf8JsonWriter json)
            {
                json.WriteStartObject("setup");
                json.WriteString("binding", "cs");
                json.WriteString("role", "producer");
                json.WriteNumber("entitiesInWorld", setup.Count);
                json.WriteNumber("entitiesVisible", setup.Visible);
                json.WriteNumber("publishHz", setup.PublishHz);
                json.WriteNumber("readHz", 0UL);
                json.WriteNumber("cyclesRequested", 0UL);
                RunDocumentJson.Real(json, "maxMissedFraction", 0.0);
                json.WriteNumber("netnInWorld", setup.NetnCount);
                json.WriteNumber("netnVisible", setup.NetnVisible);
                json.WriteNumber("processes", 0UL);
                // The C# tests do not run on a sanitizer build.
                json.WriteBoolean("sanitized", false);
                json.WriteEndObject();

                RunDocumentJson.Count(json, "cyclesRun", null);
                RunDocumentJson.Count(json, "rowsRead", null);
                RunDocumentJson.Count(json, "rowsWithSpatialFP", null);
                RunDocumentJson.Count(json, "rowsWrongValue", null);
                json.WriteStartArray("producers");
                json.WriteEndArray();

                json.WriteStartObject("netn");
                RunDocumentJson.Count(json, "objectsSeen", null);
                RunDocumentJson.Count(json, "rowsRead", null);
                foreach (string attribute in Attributes)
                {
                    json.WriteStartObject(attribute);
                    RunDocumentJson.Count(json, "rowsPresent", null);
                    RunDocumentJson.Count(json, "rowsWrong", null);
                    json.WriteEndObject();
                }
                json.WriteEndObject();

                json.WriteStartObject("requests");
                foreach (string count in new[] { "made", "accepted", "acceptedVisibleAfterCycles", "acceptedFirstRead",
                                                 "otherLastRead", "refusedByRange", "refusedByOwner",
                                                 "refusedOtherwise", "failed" })
                {
                    RunDocumentJson.Count(json, count, null);
                }
                json.WriteString("firstRefusalText", string.Empty);
                json.WriteEndObject();

                json.WriteStartObject("calls");
                foreach (string count in new[] { "made", "answeredCpp", "answeredCs", "answeredWrong", "failed" })
                {
                    RunDocumentJson.Count(json, count, null);
                }
                json.WriteString("firstWrong", string.Empty);
                json.WriteEndObject();

                json.WriteStartObject("events");
                foreach (string count in new[] { "registered", "delivered", "gaps", "duplicates", "outOfOrder",
                                                 "wrongArguments", "fewestPerDrone", "lastSpread", "changesSeen",
                                                 "changeCarriedAccepted" })
                {
                    RunDocumentJson.Count(json, count, null);
                }
                json.WriteString("firstWrong", string.Empty);
                json.WriteEndObject();

                RunDocumentJson.Timing(json, "cycleNanos", new long[0]);
                RunDocumentJson.Nanos(json, "wallNanos", null);
                json.WriteString("loadAtStart", string.Empty);
                json.WriteString("loadAtEnd", string.Empty);

                RunDocumentJson.Count(json, "commits", fleet.Commits);
                RunDocumentJson.Count(json, "objectsPublished", fleet.DronesPublished);
                RunDocumentJson.Count(json, "netnPublished", fleet.NetnPublished);
                RunDocumentJson.Count(json, "requestsSeenByOwner", fleet.RequestsSeen);
                RunDocumentJson.Count(json, "requestsRefusedByOwnerHook", fleet.RequestsRefused);
                RunDocumentJson.Count(json, "requestAppliedAt", fleet.RequestAppliedAt);
                RunDocumentJson.Count(json, "raisesPerDrone", fleet.RaisesPerDrone);
            });
        }
    }
}
