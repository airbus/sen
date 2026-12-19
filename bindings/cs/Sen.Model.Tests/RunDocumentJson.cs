// === RunDocumentJson.cs ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Globalization;
using System.IO;
using System.Text.Json;

namespace Sen.Model.Tests
{
    // The harness's RunDocument written as Sen writes it: every field of harness.stl present, an unrecorded counter as
    // null. The checker program reads it with Sen's own reader and fails a document whose keys or types differ.
    internal static class RunDocumentJson
    {
        internal static void Write(string path, Action<Utf8JsonWriter> body)
        {
            using (FileStream file = File.Create(path))
            using (Utf8JsonWriter json = new Utf8JsonWriter(file, new JsonWriterOptions { Indented = true }))
            {
                json.WriteStartObject();
                body(json);
                json.WriteEndObject();
            }
        }

        internal static void Count(Utf8JsonWriter json, string name, ulong? value)
        {
            Integer(json, name, value);
        }

        internal static void Nanos(Utf8JsonWriter json, string name, long? value)
        {
            Integer(json, name, value);
        }

        // An f64 keeps its decimal point, since Sen reads 0 as an integer and writes 0.0.
        internal static void Real(Utf8JsonWriter json, string name, double value)
        {
            string text = value.ToString("R", CultureInfo.InvariantCulture);
            if (text.IndexOfAny(new[] { '.', 'E', 'e' }) < 0)
            {
                text += ".0";
            }
            json.WritePropertyName(name);
            json.WriteRawValue(text);
        }

        internal static void Timing(Utf8JsonWriter json, string name, long[] sorted)
        {
            json.WriteStartObject(name);
            bool any = sorted.Length > 0;
            Count(json, "count", any ? (ulong)sorted.Length : (ulong?)null);
            Nanos(json, "min", any ? sorted[0] : (long?)null);
            Nanos(json, "median", any ? sorted[sorted.Length / 2] : (long?)null);
            Nanos(json, "worst", any ? sorted[sorted.Length - 1] : (long?)null);
            json.WriteEndObject();
        }

        // A decimal holds every ulong and long exactly and is written with no point, so one writer serves both.
        private static void Integer(Utf8JsonWriter json, string name, decimal? value)
        {
            if (value.HasValue)
            {
                json.WriteNumber(name, value.Value);
            }
            else
            {
                json.WriteNull(name);
            }
        }
    }
}
