# A thermostat of your own model

A model of its own and a C# program that publishes an object of it, for another process to watch.

- `heating.stl` is the model: the package `heating`, with one class, `Thermostat`. `add_sen_cs_package(TARGET heating
  STL_FILES thermostat/heating.stl)` builds its package, its C# assembly and its glue.
- `Program.cs` publishes one thermostat, `livingRoom`, on the bus `examples.heating`, and loads `ether`, so other
  processes find it. It runs until Ctrl+C.
- `Thermostat.csproj` builds against the layout of an installed Sen: `SenDotnet` is a `lib/dotnet` folder, the
  install's or `<build>/dotnet` in Sen's build, and `SenModelProject` the project that `add_sen_cs_package` makes for
  the model.

To run it from Sen's build, put the build's `lib` folder on the library search path and run the program. To watch the
thermostat, run `sen term` in another terminal and open `examples.heating`.

The page "Your own model", in Sen's documentation, builds this folder as a project of your own and walks through it.
