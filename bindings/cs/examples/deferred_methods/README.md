# Deferred methods

Tutorial 5 of the C# bindings. A C++ program publishes a calculator whose `fibonacci` answers at its next cycle; this
C# program, in another process, publishes a calculator of its own whose `fibonacci` answers when a task on the thread
pool ends, and calls both.

- `cpp_side.yaml` runs the C++ side, `calculator_cpp`'s calculator, under `sen run`.
- `Program.cs` hosts a kernel from `csharp_side.yaml`, adds a component that publishes the C# calculator, and adds a
  component whose body, `RunAsync`, awaits both calls at once.
- `calculator_model`'s `codegen_settings.json` is what makes `fibonacci` deferred, in C++ and in C#.

To run it, start `sen run cpp_side.yaml`, then the program in another terminal.

[Tutorial 5: Deferred methods][tutorial], in Sen's documentation, walks through this example's code.

[tutorial]: ../../../../docs/bindings/csharp/deferred_methods.md
