# C\#

--8<-- "includes/csharp-alpha.md"

With the C# bindings, a .NET program takes part in a Sen system. The program hosts a Sen kernel, configured by a
YAML file of the kind that `sen run` reads. From C#, the program can:

- read the objects that other programs publish, whether those programs are written in C++ or in C#, and whether
  they run in this process or in another one;
- call their methods and listen to their events;
- ask their owners to change their properties;
- publish objects of its own, written in C#, from a C# component, or by naming their class in its YAML file.

A .NET program can also [read a recording](recordings.md) that Sen's recorder wrote, with no kernel running.

These pages do not explain Sen itself. [Getting started](../../getting_started/index.md) and the
[Manual](../../users_guide/index.md) do that, for every language.

## Where to start

- **You use Sen from C++** and want to add a C# program: [set up](setting_up.md), run
  [the first program](first_program.md), build [your own model](your_own_model.md), do
  [the first C# tutorial](reading_a_running_system.md), then keep [Coming from C++](coming_from_cpp.md) open as a
  reference.
- **You know .NET and are new to Sen**: read the [concepts](../../users_guide/main_concepts.md), and Sen's own
  [tutorials](../../tutorials/index.md) if you want to see the C++ side. A normal release of Sen does not include the
  C# bindings: [set up](setting_up.md) says which Sen to install or build. Then run
  [the first program](first_program.md), build [your own model](your_own_model.md), and follow
  [the C# tutorials](tutorials.md) in order.

## What runs

- The runtime, `Sen.dll`, is built for .NET 8 and for `netstandard2.0`. The `netstandard2.0` build is for Unity's
  Mono scripting backend. Unity's IL2CPP backend is not supported, as [Status](status.md#what-is-not-supported)
  says.
- The objects of a C# class are published by a C# component, or built from the YAML file of the C# program that
  exports the class. `sen run` cannot build a C# class.
- A thread of your own cannot give a component work to run on the component's thread. The component's own
  awaits are not affected, whatever they wait for.

[Status and limits](status.md) has the full list.
