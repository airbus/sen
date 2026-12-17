# Replaying a recording from a C# program

Sen's recorder writes the objects of the buses it watches into a recording. Sen's replayer publishes them again, from
the recording, as objects any program reads. This C# program drives the replayer through its classes, as a C++ program
would: it opens a recording, plays it to the end, seeks back half-way and stops it. It reads the replayed aircraft as it
would read a live one.

- `record.yaml` makes the recording: the aircraft of Sen's aircraft example, flying north at 250 m/s, and Sen's
  recorder, which records its bus into `airspace_recording`.
- `replay.yaml` loads Sen's replayer, which publishes an object named `replayer` on `local.replay`. Its `open` method
  publishes a `Replay` object there, with `play`, `pause`, `seek` and `stop`, and the recording's summary, the status
  and the playback time as properties.
- The replayer's C# is generated from Sen's `replayer.stl` and the `sen/db/basic_types.stl` it imports. Sen's build
  generates it with `sen_generate_cs`, with `PACKAGE replayer`, so that the program links the replayer's
  [glue library][glue].
- `Reader` subscribes to the replayer's classes and to `rpr.Aircraft`, which the replayed aircraft extends. A replayed
  object is published on the bus it was recorded on.
- `ReplayReader.csproj` references the replayer's model and the FOM's.

To run it, start `sen run record.yaml`, stop it with Ctrl+C after a few seconds, and run the program in the same
directory.

[glue]: ../../../../docs/bindings/csharp/your_own_model.md#glue
