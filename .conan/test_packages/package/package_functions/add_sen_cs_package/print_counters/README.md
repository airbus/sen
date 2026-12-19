# Print what a running system publishes

Tutorial 1 of the C# bindings. A C++ program publishes two counters; this C# program, in another process, finds them
over ether and prints their values.

- `cpp_side.yaml` runs the C++ side, `counter_cpp`'s counters, under `sen run`.
- `Program.cs` hosts a kernel from `csharp_side.yaml`, which loads ether, and adds a component that subscribes to
  `counter_model.Counter` and prints.
- `PrintCounters.csproj` builds against the layout of an installed Sen: `SenDotnet` is a `lib/dotnet` folder, the
  install's or `<build>/dotnet` in Sen's build, and `SenModelProject` the project `add_sen_cs_package(PACKAGE
  counter_model ASSEMBLY CounterModel)` makes.

To run it, start `sen run cpp_side.yaml`, then the program in another terminal, with Sen's `lib` folder and your
build's on the library search path.

Tutorial 1, "Print what a running system publishes", in Sen's documentation, walks through this example's code.
