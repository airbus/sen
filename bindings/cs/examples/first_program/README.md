# The first C# program

The first program of the C# bindings, in one process: a C++ counter and a C# component that prints it.

- `Program.cs` holds its YAML as a string. The YAML builds one counter of `counter_cpp`'s C++ class on the bus
  `local.counters`. No `ether` is loaded, so the bus stays in this process.
- A component waits for the counter, prints its value until it reaches its limit, and stops the program.
- `FirstProgram.csproj` builds against the layout of an installed Sen: `SenDotnet` is a `lib/dotnet` folder, the
  install's or `<build>/dotnet` in Sen's build, and `SenModelProject` the project `add_sen_cs_package(PACKAGE
  counter_model ASSEMBLY CounterModel)` makes.

To run it, put the `lib` folder of Sen's build on the library search path and run the program. It needs no other
program running.

[The first program][page], in Sen's documentation, walks through this example's code.

[page]: ../../../../docs/bindings/csharp/first_program.md
