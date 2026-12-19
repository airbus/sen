# Reading a recording

--8<-- "includes/csharp-alpha.md"

Sen's [recorder](../../components/recording.md) writes what it watches into a recording, a folder of files. `Recording`
reads one from C# with no kernel running. The types come from the recording itself, so values are read by name and no
model is needed. It reads what Sen's Python module for recordings reads, [`sen_db_python`](../../users_guide/db_python_bindings.md),
under C# names.

To play a recording back onto a bus instead, so that your components read its objects as live ones, use Sen's
replayer, as the `replay` example does.

## Opening a recording

```csharp
using var recording = Recording.Open("recordings/airspace_recording");
Console.WriteLine($"{recording.Summary.ObjectCount} objects, from {recording.Summary.FirstTime}");
```

`Recording.Open` throws `DirectoryNotFoundException` when there is no folder at the path, and `SenException` of kind
`Refused` when the folder is not a recording. `Summary` holds what the recording's summary file says:

| Member | Type | Meaning |
| --- | --- | --- |
| `FirstTime`, `LastTime` | `TimeStamp` | the times of the first and last entries |
| `KeyframeCount` | `uint` | how many keyframes were written |
| `ObjectCount` | `uint` | how many objects were recorded |
| `TypeCount` | `uint` | how many types were written |
| `AnnotationCount` | `uint` | how many annotations were written |
| `IndexedObjectCount` | `uint` | how many objects were indexed |

Dispose the recording when you are done. That closes its files and every cursor still open on it.

## Walking the entries

`Entries()` gives every entry in the order it was recorded. Match each one against its kind:

```csharp
foreach (var entry in recording.Entries())
{
    switch (entry)
    {
        case CreationEntry creation:
            Console.WriteLine($"{entry.Time}: {creation.Snapshot.Name} appeared");
            break;
        case PropertyChangeEntry change:
            Console.WriteLine($"{entry.Time}: {change.Name} = {change.Value}");
            break;
        case EventEntry fired:
            Console.WriteLine($"{entry.Time}: {fired.Name}({string.Join(", ", fired.Args)})");
            break;
    }
}
```

Each kind is a class that derives from `RecordingEntry`:

| Kind | Members |
| --- | --- |
| `PropertyChangeEntry` | `ObjectId`, `Name`, the property's; `Value`, its new value |
| `EventEntry` | `ObjectId`, `Name`, the event's; `Args`, one value per argument in declaration order |
| `KeyframeEntry` | `Snapshots`, one per object present at the time |
| `CreationEntry` | `Snapshot`, the object as it appeared |
| `DeletionEntry` | `ObjectId` |
| `AnnotationEntry` | `Type`, the value's type name; `Value` |
| `EndEntry` | none: the end of what the cursor reads |

Every entry has its `Time`. An entry keeps what it holds after the walk moves on, so you can keep entries in a list.

`Entries()` runs a cursor for you. To control the walk yourself, open a `RecordingCursor` with `OpenCursor()`:

```csharp
using var cursor = recording.OpenCursor();
while (cursor.Advance())
{
    var entry = cursor.Entry;
}
```

Before the first `Advance` the cursor has no entry and `AtStart` is true. `Advance` answers false once the entry is the
`EndEntry`, and the cursor stays there; `AtEnd` is then true.

## Snapshots

An `ObjectSnapshot` is an object at one time: its `ObjectId`, `Name`, `Session`, `Bus` and `ClassName`, and its
properties, its parents' included. `PropertyNames` lists them, its parents' first. Read a value by the property's name:

```csharp
var speed = snapshot["speed"];
if (snapshot.TryGetValue("extra", out var extra))
{
    Console.WriteLine(extra);
}
```

The indexer throws `KeyNotFoundException` for a name the class does not have, and for a property the snapshot did not
record. `TryGetValue` answers false for both.

## Values read by name

A value is read the first time you ask for it, and kept.

| Sen type | C# value |
| --- | --- |
| `bool`, `u8`, `i16`, `u16`, `i32`, `u32`, `i64`, `u64`, `f32`, `f64` | `bool`, `byte`, `short`, `ushort`, `int`, `uint`, `long`, `ulong`, `float`, `double` |
| `string` | `string` |
| `TimeStamp`, `Duration` | `TimeStamp`, `Duration` |
| an enum | its enumerator's name, as a `string`; its number when no enumerator has that number |
| a quantity | its number |
| a sequence or an array | `IReadOnlyList<object>` |
| a struct | `IReadOnlyDictionary<string, object>` of its fields, its parents' included |
| a variant | `IReadOnlyDictionary<string, object>` with `"type"`, the qualified name of the alternative's type or the name of a basic type such as `f64`, and `"value"` |
| an optional | its value, or `null` when it has none |

So a struct field is read through the dictionary:

```csharp
var type = (IReadOnlyDictionary<string, object>)snapshot["entityType"];
Console.WriteLine($"kind {type["entityKind"]}");
```

## Types

`Types`, a `RecordedTypes`, lists the types the recording holds and describes each one.

| Member | Gives |
| --- | --- |
| `Count` | how many types the recording holds |
| `Names` | every qualified name, in the order of their bytes |
| `Contains(name)` | whether the recording holds that type |
| `Describe(name)` | the type's description, or `null` when the recording does not hold it |
| `DescribeAll()` | every type's description, keyed by qualified name |

A description is Sen's `CustomTypeSpec` read by name: a dictionary with `qualifiedName`, `name`, `description` and
`data`. `data["type"]` names the kind of type, such as `sen.kernel.ClassTypeSpec`, and `data["value"]` holds what that
kind describes. The [Python page](../../users_guide/db_python_bindings.md#type-registry) lists the fields of each kind.

## Indexes

A recording can index its keyframes and its objects, as the recorder's `indexKeyframes` and `indexObjects` settings ask.

| Member | Gives |
| --- | --- |
| `IndexedKeyframes` | the indexed keyframes in time order, each an `IndexedKeyframe` with its `Time` and `Offset` |
| `FindNearestKeyframe(time)` | the indexed keyframe nearest the time, before or after it, the later one on a tie; `null` when there is none |
| `OpenCursor(keyframe)` | a cursor whose first entry is that keyframe |
| `IndexedObjects` | the indexed objects, each an `IndexedObject` with its `ObjectId`, `IndexId`, `Name`, `Session`, `Bus` and `ClassName` |
| `OpenCursor(indexed)` | a cursor over that object's entries only |

When the index file cannot be read, each of them throws `SenException` of kind `Refused`,
every time.

## Annotations

Annotations have a walk of their own: `Annotations()` gives each `AnnotationEntry`, and `OpenAnnotationCursor()`
gives a cursor over them. An annotation's `Type` is the qualified name of a type of a package, or a basic type's
name such as `f64`.

## Threads and disposal

A recording may be read from any thread, and several threads may read one recording at once. A cursor is read from one
thread at a time.

An entry reads its values through its recording. Read them before you dispose the recording: after that, they throw
`ObjectDisposedException`, as the recording's cursors do.

## The example

The `recording` example reads the recording that Sen's recorder makes of the aircraft of Sen's aircraft example. It
finds the aircraft's creation, reads its entity type and its commanded speed by name, lists the properties that
changed, and starts a cursor at the keyframe nearest the end:

```csharp
--8<-- "bindings/cs/examples/recording/Program.cs:main"
```

## Run it

The recording must exist before the program reads it. Make it in a folder of your own, because `record.yaml` writes
the recording into the folder it runs in. From Sen's source folder, with `SEN_BUILD_DIR` and the library search path set
as [Running the examples](tutorials.md#running-the-examples) says:

```shell
SRC="$PWD"
mkdir -p /tmp/recording && cd /tmp/recording
"$SEN_BUILD_DIR/bin/sen" run "$SRC/bindings/cs/examples/recording/record.yaml"
```

Stop it with Ctrl+C after a few seconds, then run the program in the same folder:

```shell
dotnet "$SEN_BUILD_DIR/bindings/cs/examples/recording/bin/RecordingReader/release/RecordingReader.dll"
```

## Coming from Python

| `sen_db_python` | `Recording` |
| --- | --- |
| `sen.Input(path)` | `Recording.Open(path)` |
| `inp.summary` | `recording.Summary` |
| `inp.begin()`, `cursor.advance()`, `cursor.atEnd` | `recording.OpenCursor()`, `cursor.Advance()`, `cursor.AtEnd`, or `recording.Entries()` |
| `entry.payload` and `isinstance` | the entry itself, matched by kind |
| `snapshot.<property>` | `snapshot["property"]` |
| `inp.getTypes()`, `classNames`, `getTypeSpec(name)` | `recording.Types`, `Names`, `Describe(name)` |
| `inp.getObjectIndexDefinitions()`, `inp.makeCursor(d)` | `recording.IndexedObjects`, `recording.OpenCursor(d)` |
| `inp.getAllKeyframeIndexes()`, `inp.getKeyframeIndex(t)`, `inp.at(k)` | `recording.IndexedKeyframes`, `recording.FindNearestKeyframe(t)`, `recording.OpenCursor(k)` |
| `inp.annotationsBegin()` | `recording.OpenAnnotationCursor()`, or `recording.Annotations()` |
| a time as a `timedelta` since the epoch | a `TimeStamp`, or a `Duration` |

Python reads an enum as its number, except inside a value that holds a variant, where it reads the enumerator's name.
C# reads the enumerator's name everywhere.
