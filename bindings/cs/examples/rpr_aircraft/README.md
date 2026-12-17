# An HLA FOM and dead reckoning

Tutorial 6 of the C# bindings. A C++ program publishes the aircraft of Sen's aircraft example: its class extends
`rpr.Aircraft`, a class of the RPR FOM, and it flies north at 250 m/s. This C# program, in another process, reads it
as an `rpr.Aircraft` and asks the dead reckoner of `Sen.Util` where it will be in two seconds.

- `cpp_side.yaml` runs the C++ side, the `aircrafts` package, under `sen run`.
- `Program.cs` links only `HlaFom`, the RPR, NETN and Link 16 FOM in C#. The aircraft's own class is not linked: a
  query for `rpr.Aircraft` selects every object whose class extends it, and its properties are the FOM's.
- `SpatialReckoner.Of(subscription, id)` builds the dead reckoner over the object's `spatial` property, as
  `sen::util::DeadReckoner` does in C++, and `GeodeticAt(time)` answers where the object is at a time, which can be in
  the future.
- `RprAircraft.csproj` references `Sen.Util.dll` beside `Sen.dll`, and the FOM's project.

To run it, start `sen run cpp_side.yaml`, then the program in another terminal.

[Tutorial 6: Work with an HLA FOM][tutorial], in Sen's documentation, walks through this example's code.

[tutorial]: ../../../../docs/bindings/csharp/an_hla_fom.md
