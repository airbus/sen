# Reading a recording with no kernel

Sen's recorder writes the objects of the buses it watches into a recording, a folder of files. This C# program reads
one with no kernel running, as Sen's Python module for recordings does. The types come from the recording, so the
program reads every value by name and uses no model.

- `record.yaml` makes the recording: the aircraft of Sen's aircraft example, flying north at 250 m/s, and Sen's
  recorder, which records its bus into `airspace_recording`, with its keyframes and objects indexed.
- `Program.cs` opens the recording and walks its entries once. It finds the aircraft's creation and reads its entity
  type and commanded speed from the snapshot, by name. It lists the properties that changed, compares the first and
  last recorded positions, and starts a cursor at the keyframe nearest the end.
- `RecordingReader.csproj` references the runtime only.

To run it, start `sen run record.yaml`, stop it with Ctrl+C after a few seconds, and run the program in the same
directory.
