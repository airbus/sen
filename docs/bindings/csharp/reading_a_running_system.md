# Tutorial 1: Print what a running system publishes

--8<-- "includes/csharp-alpha.md"

In this tutorial you will print the values of two counters that a C++ program publishes. The C# program runs in
another process and finds the counters over [ether](../../components/ether.md), Sen's network component. The example
is `print_counters`, in Sen's `bindings/cs/examples`.

The counters are of the class `counter_model.Counter`:

```rust
--8<-- "examples/packages/counter_model/stl/counter_model/counter.stl"
```

## The C++ side

On the C++ side, `sen run` runs Sen's `counter_cpp` package, as this file says. It publishes two counters on the bus
`examples.counters`, one that counts by 1 and one that counts by 5, and it loads ether so that other processes can
see them:

```yaml
--8<-- "bindings/cs/examples/print_counters/cpp_side.yaml"
```

Nothing in it is about C#. A C# program can read the objects of a C++ system with no change to the C++ side.

## The C# side's configuration

The C# program hosts a kernel of its own, configured by a YAML file like any other. This one only loads ether:

```yaml
--8<-- "bindings/cs/examples/print_counters/csharp_side.yaml"
```

## Hosting the kernel

The program's `using` lines name the runtime's namespace, `Sen`, and the model's, `CounterModel`. Every type of the
runtime is in `Sen`, and the model's types are in the namespace of its package's name in .NET casing:

```csharp
--8<-- "bindings/cs/examples/print_counters/Program.cs:usings"
```

`Main` builds the kernel's configuration from the YAML file, adds the model and a component, and runs the kernel:

```csharp
--8<-- "bindings/cs/examples/print_counters/Program.cs:main"
```

- `config.Link<CounterModel.Package>()` gives the kernel the types of `counter_model`, from its C# assembly. Call it
  once for every model your C# code uses, before `Kernel.Create`.
- `config.Add` adds a component written in C#. The YAML file's components and the ones you add run together.
- `kernel.Run()` starts the components, waits until the kernel stops and returns its exit code, as `sen run` does.
  Until it returns, Ctrl+C asks the kernel to stop instead of ending the program.
- `using var` disposes the kernel and the configuration when `Main` returns.

## The component

A component is a class that extends `Sen.Component`. Its primary constructor hands `Component` the component's name
and its options, the same options that a component in the YAML file takes:

```csharp
--8<-- "bindings/cs/examples/print_counters/Program.cs:component"
```

The component runs on a thread of its own, once every 100 milliseconds, as its `CycleTime` says. The option `Group`
sets the order in which the components of one kernel start and stop, as `group` does in a YAML file: the lowest group
starts first and stops last. This component is in group 4.

When the run starts, the component opens a subscription with a query in [Sen's query
language](../../users_guide/sql.md):

```csharp
--8<-- "bindings/cs/examples/print_counters/Program.cs:subscribe"
```

`Counter.Subscribe` is generated from the STL. It returns a subscription, which holds one `Counter` value for each
counter that the query selects. The counters arrive once ether has found the other process.

In every cycle, `OnCycle` looks for both counters by name. Once it has both, it prints them, then their values as they
change:

```csharp
--8<-- "bindings/cs/examples/print_counters/Program.cs:cycle"
```

```csharp
--8<-- "bindings/cs/examples/print_counters/Program.cs:print"
```

- `counter.Value` and `counter.Step` are the counter's properties, as they were when this cycle started. They do not
  change while `OnCycle` runs.
- A `Counter` stays the same object from cycle to cycle, so a component can keep one.
- `RequestStop(0)` asks the kernel to stop, with exit code 0. The kernel stops later, and the component's cycles
  go on until it does. The `_stopping` flag keeps the component from printing again in those cycles.

[The cycle and the values you read](cycle.md) says more about what your code reads in a cycle.

## Run it

From Sen's source folder, with `$SEN_BUILD_DIR/lib` on the library search path as [Running the
examples](tutorials.md#running-the-examples) says, start the C++ side in one terminal:

```shell
"$SEN_BUILD_DIR/bin/sen" run bindings/cs/examples/print_counters/cpp_side.yaml
```

In another terminal, set up the same way, start the C# program:

```shell
dotnet "$SEN_BUILD_DIR/bindings/cs/examples/print_counters/bin/PrintCounters/release/PrintCounters.dll"
```

It prints the two counters once it has found both, then their values as they change, and stops after five values of
each. These lines are always among them:

```text
--8<-- "bindings/cs/examples/print_counters/expected.txt"
```

Stop the C++ side with Ctrl+C.

## Next

[Tutorial 2](calls_and_events.md) calls a C++ object's methods and listens to its events.
