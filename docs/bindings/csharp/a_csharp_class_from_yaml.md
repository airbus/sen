# Tutorial 3: Build a C# class from YAML

--8<-- "includes/csharp-alpha.md"

In this tutorial you will write the counter class of [Tutorial 1](reading_a_running_system.md) in C#, and have the
`build` section of the YAML file build one beside a C++ counter. A C# component then reads both, and sees no
difference between them. The example is `built_from_yaml`.

Only a kernel that a C# program hosts can build a C# class: the class exists only in the program that exports it.
`sen run` does not load C# code, so this example runs as one C# program, with no `sen run`.

## The YAML file

The `build` section has one entry, which builds two counters. The first is `counter_cpp`'s C++ class. The second is
the C# class that this program exports:

```yaml
--8<-- "bindings/cs/examples/built_from_yaml/counters.yaml"
```

An entry names a C++ class by its package and its name, as `SEN_EXPORT_CLASS` exports it: `counter_cpp.CounterImpl`.
It names a C# class by the model's package and the C# class's name: `counter_model.CounterImpl`. The entry's values
are the same for both. `step` is a static property, which the object gets when it is built. `running` and `limit`
give the starting values of those two properties.

Give a C# class a name that no C++ class of the model's package has. When a package holds both the model and its C++
classes, as Sen's `my_counter` tutorial package does, `Export` refuses a C# class named like one of those C++ classes,
with a `SenException` that names the class.

## Exporting the class

`Main` exports the C# class when it links the model, before the kernel is created:

```csharp
--8<-- "bindings/cs/examples/built_from_yaml/Program.cs:main"
```

`config.Link<CounterModel.Package>()` returns the model's package. The package has a property for each class of the
model, named after the class. `Counter.Export<CounterImpl>(factory)` exports `CounterImpl` as an implementation of
`Counter`. A model's class can have several C# implementations, each exported under its own name.

The kernel calls the factory for each entry that names the class, with the entry's name and its static properties,
`statics`. The factory builds the object and returns it. If the factory throws, the kernel stops with the message
of its exception: `kernel.Run()` either throws it or returns 1. [Errors](errors.md) says which.

## The class

`CounterImpl` extends `Counter.Base`, the class generated from the STL, as a C++ implementation extends
`CounterBase`:

```csharp
--8<-- "bindings/cs/examples/built_from_yaml/Program.cs:counter"
```

- The primary constructor hands `Counter.Base` the object's name and its static property `step`, which the factory
  in `Main` reads from `statics`.
- `Update` is C++'s `update`. The kernel calls it every cycle, on the thread of the `build` entry.
- A property of your own object reads its next value, the one that the next commit publishes. Setting it, as in
  `Value = next`, sets that next value, as `setNextValue` does in C++.
- `ReachedTen(next)` raises the event `reachedTen`.
- `ResetImpl` is the body of the method `reset`, called when another component calls it.
- `LimitAcceptsSet` is the check on `limit`, which the model's code generation settings, in
  `codegen_settings.json`, ask for. It can refuse a value, as [Tutorial 4](asking_an_owner.md) shows.
- If `Update` throws, or one of its event handlers does, the process ends, as it does when a C++ object's `update`
  throws.

Here is the C++ class's `update`, for comparison:

```cpp
--8<-- "examples/packages/counter_cpp/src/counter_impl.cpp:update"
```

### What else an object that the YAML file builds can do

It can do what an object that a component owns can do. In its hooks, its event handlers and its method bodies, and in
the code after an `await`, all on the thread of the `build` entry, it can open subscriptions, take a source, build
objects of its own and publish them, call other objects and ask them to change a property, and register for their events
and property changes. The `RunContext` that its hooks get gives it the kernel's settings and, from its first `Update`
on, the time.

Where it differs from C++:

- It builds an object of its own in a hook, such as `Registered`, and not in its constructor.
- The objects it builds are removed with it, right after its `Unregistered`. In C++ they stay until the object is
  destroyed.
- When the pipeline removes it, `Stopping` on its `RunContext` is canceled first, and each `NextCycle` and `Delay`
  that it still waits for ends canceled. The code after them runs then, before its `Unregistered`. Its `Unregistered`
  sees everything it holds, still live. Then what it holds is released: a call still waiting for its answer fails
  with `CallerStopped`, and the code after an `await` runs once more, so its `catch` and `finally` run. Dispose what
  you take, as in a component; what you forget is released for you.

## Reading both counters

The printer is a C# component, as in Tutorial 1. Its body, `RunAsync`, as in
[Tutorial 2](calls_and_events.md#awaiting-in-runasync), waits until it finds both counters on the bus
`local.counters`, which is never shared with other processes, and then until both have reached their limit:

```csharp
--8<-- "bindings/cs/examples/built_from_yaml/Program.cs:body"
```

## Run it

With `$SEN_BUILD_DIR/lib` on the library search path, as [Running the examples](tutorials.md#running-the-examples) says:

```shell
dotnet "$SEN_BUILD_DIR/bindings/cs/examples/built_from_yaml/bin/BuiltFromYaml/release/BuiltFromYaml.dll"
```

It prints:

```text
--8<-- "bindings/cs/examples/built_from_yaml/expected.txt"
```

## Next

[Tutorial 4](asking_an_owner.md) asks a counter's owner to change one of its properties.
