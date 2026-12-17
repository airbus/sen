# Ask the owner to change a property

Tutorial 4 of the C# bindings. A C++ program publishes a counter; this C# program, in another process, asks its owner
to stop it and to change its limit. The owner's check refuses a limit below the counter's value, and the C#
program reads that refusal as an answer, not as an exception.

- `cpp_side.yaml` runs the C++ side, a `counter_cpp` counter, under `sen run`.
- `Program.cs` hosts a kernel from `csharp_side.yaml` and adds a component whose requests are awaited in its body,
  `RunAsync`.

To run it, start `sen run cpp_side.yaml`, then the program in another terminal.

[Tutorial 4: Ask an owner to change a property][tutorial], in Sen's documentation, walks through this example's code.

[tutorial]: ../../../../docs/bindings/csharp/asking_an_owner.md
