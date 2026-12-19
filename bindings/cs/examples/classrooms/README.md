# Objects from a method, inheritance and variants

Tutorial 7 of the C# bindings. A C++ program publishes a classroom; this C# program, in another process, publishes a
classroom of its own. Each one's `addStudents` builds students and publishes them. A client calls both, finds the
students through a query for `Person`, the class `Student` extends, starts a task for one student of each and
follows its `activity`, a variant, until the student rests again.

- `cpp_side.yaml` runs the C++ side, `school_cpp`'s classroom, under `sen run`.
- `Program.cs` exports the C# classroom, hosts a kernel from `csharp_side.yaml`, whose `build` entry builds it as
  `cpp_side.yaml` builds the C++ one, and adds the client, whose calls are awaited in its body, `RunAsync`.

To run it, start `sen run cpp_side.yaml`, then the program in another terminal.

[Tutorial 7: Objects built from a method][tutorial], in Sen's documentation, walks through this example's code.

[tutorial]: ../../../../docs/bindings/csharp/objects_from_a_method.md
