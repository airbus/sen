using System;
using System.Collections.Generic;
using System.Linq;
using Sen;

namespace RecordingReader;

// Reads a recording with no kernel running, by name: the types come from the recording, so no model is needed. Make
// the recording first, with `sen run record.yaml`: the program opens airspace_recording in the directory it runs in,
// or the recording its first argument names.
internal static class Program
{
    private const string Name = "reader";

    // --8<-- [start:main]
    private static int Main(string[] args)
    {
        using var recording = Recording.Open(args.Length > 0 ? args[0] : "airspace_recording");
        Console.WriteLine($"{Name}: opened {recording.Path}, objects recorded: {recording.Summary.ObjectCount}");

        // One walk over every entry: the aircraft as it appeared, and every property change.
        ObjectSnapshot aircraft = null;
        var changed = new SortedSet<string>(StringComparer.Ordinal);
        object firstSpatial = null;
        object lastSpatial = null;
        foreach (var entry in recording.Entries())
        {
            switch (entry)
            {
                case CreationEntry creation when creation.Snapshot.Name == "myAircraft":
                    aircraft = creation.Snapshot;
                    break;
                case PropertyChangeEntry change:
                    changed.Add(change.Name);
                    if (change.Name == "spatial")
                    {
                        firstSpatial ??= change.Value;
                        lastSpatial = change.Value;
                    }
                    break;
            }
        }

        // A struct reads as a dictionary of its fields.
        var type = Fields(aircraft["entityType"]);
        var speed = Fields(aircraft["speed"]);
        Console.WriteLine($"{Name}: {aircraft.Name} is of class {aircraft.ClassName}: "
                          + $"kind {type["entityKind"]}, domain {type["domain"]}");
        Console.WriteLine($"{Name}: it was told to fly north at {speed["north"]} m/s");
        Console.WriteLine($"{Name}: the properties that changed: {string.Join(", ", changed)}");

        // Going north from latitude 40, its Earth-centred z grows.
        var north = WorldZ(lastSpatial) > WorldZ(firstSpatial) ? "it went north" : "it did not go north";
        Console.WriteLine($"{Name}: between its first recorded position and its last, {north}");

        // A keyframe holds every object at its time; a cursor can start at any keyframe the recording indexed.
        var nearEnd = recording.FindNearestKeyframe(recording.Summary.LastTime).Value;
        using (var cursor = recording.OpenCursor(nearEnd))
        {
            cursor.Advance();
            var keyframe = (KeyframeEntry)cursor.Entry;
            var names = string.Join(", ", keyframe.Snapshots.Select(s => s.Name));
            Console.WriteLine($"{Name}: the keyframe nearest the end holds {names}");
        }

        Console.WriteLine($"{Name}: done");
        return 0;
    }
    // --8<-- [end:main]

    private static IReadOnlyDictionary<string, object> Fields(object value) =>
        (IReadOnlyDictionary<string, object>)value;

    // rpr's spatial is a variant: "type" names the alternative its writer chose, and "value" holds it.
    private static double WorldZ(object spatial) =>
        (double)Fields(Fields(Fields(spatial)["value"])["worldLocation"])["z"];
}
