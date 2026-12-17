# A C# class built from YAML

Tutorial 3 of the C# bindings. One pipeline builds two counters from `counters.yaml`: one of `counter_cpp`'s C++ class
and one of a C# class this program exports. A component then prints both, and nothing it reads tells them apart.

- `counters.yaml` names `counter_cpp.CounterImpl` and `counter_model.CounterImpl`, the second being the model's
  package and the C# class's name.
- `Program.cs` exports `CounterImpl` at Link, before the kernel is created, with the function that builds it from the
  entry's name and static properties; the YAML's other values are its first ones.
- An object a pipeline builds can call, subscribe and publish as a component's object can, on the pipeline's
  thread.

To run it, start the program, with Sen's `lib` folder and your build's on the library search path.

[Tutorial 3: Build a C# class from YAML][tutorial], in Sen's documentation, walks through this example's code.

[tutorial]: ../../../../docs/bindings/csharp/a_csharp_class_from_yaml.md
