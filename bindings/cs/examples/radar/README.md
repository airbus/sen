# A C# radar, and a C# aircraft

A C++ program publishes the aircraft of Sen's aircraft example, which flies north at 250 m/s. This C# program, in
another process, publishes a second aircraft of the same class and a radar of its own model. The radar tracks both
aircraft. An operator, a C# component, steers the C# aircraft into the radar's range and out again.

- `cpp_side.yaml` runs the C++ side, the `aircrafts` package, under `sen run`.
- `sensors.stl` is the radar's model: where the radar stands, how far it sees, the bus it watches, the aircraft it
  tracks, and an event when an aircraft comes within range and another when it leaves.
- `csharp_side.yaml` builds the two C# objects, as `cpp_side.yaml` builds the C++ aircraft.
- `CSharpAircraft` implements `aircrafts.DummyAircraft`, the class that `DummyAircraftImpl` implements in C++. It
  moves with Sen.Util's dead reckoning and publishes its spatial property through `SpatialPublisher`, the C# form of
  Sen's `SettableDeadReckoner`.
- `RadarImpl` subscribes to `rpr.Aircraft`, so it sees every class that extends it, whichever process and language
  publishes it. Each cycle it asks each aircraft's dead reckoner where the aircraft is, and keeps those within range.
- `CoastRadar.csproj` references `Sen.Util.dll` beside `Sen.dll`, and the radar model's project, which brings the
  aircraft's model and the FOM's.

To run it, start `sen run cpp_side.yaml`, then the program in another terminal. The program stops once the radar has
lost the C# aircraft.
