# Calls and events

Tutorial 2 of the C# bindings. A C++ program publishes a calculator; this C# program, in another process, calls it,
listens to its `divisionByZero` event, and tells a call that answered from one that failed.

- `cpp_side.yaml` runs the C++ side, `calculator_cpp`'s calculator, under `sen run`.
- `Program.cs` hosts a kernel from `csharp_side.yaml`, which loads ether, and adds a component whose body,
  `RunAsync`, calls `add` and `divide`.
- `CallsAndEvents.csproj` builds against an installed Sen, as Tutorial 1's does, with `calculator_model`'s project.

To run it, start `sen run cpp_side.yaml`, then the program in another terminal.

[Tutorial 2: Call methods and listen to events][tutorial], in Sen's documentation, walks through this example's code.

[tutorial]: ../../../../docs/bindings/csharp/calls_and_events.md
