# The first program

--8<-- "includes/csharp-alpha.md"

This program builds a counter, an object of a C++ class, and prints it from C#, in one process. Its YAML is a string
in the code, so the program is one C# file. It is the example `first_program`, in Sen's `bindings/cs/examples`, and it
runs from the Sen you built in [Setting up](setting_up.md#build-sen-with-the-c-bindings).

## Run it

Put the build's `lib/` folder on the library search path, and run the program:

```shell
export LD_LIBRARY_PATH="$SEN_BUILD_DIR/lib:$LD_LIBRARY_PATH"
dotnet "$SEN_BUILD_DIR/bindings/cs/examples/first_program/bin/FirstProgram/release/FirstProgram.dll"
```

`SEN_BUILD_DIR` is the full path of Sen's build folder, which [Setting up](setting_up.md) exports. In a new terminal,
export it again as Setting up says. The program prints the counter's value until the counter reaches its limit, then
stops:

```text
ticks = 2
ticks = 6
ticks = 12
ticks = 18
ticks stopped at its limit, 20
```

Which values come before the last line, and how many, change from one run to the next.

## The code

This is the whole program:

```csharp
--8<-- "bindings/cs/examples/first_program/Program.cs"
```

### The configuration

The YAML is of the kind `sen run` reads. Its `build` entry makes a component, `counters`, that runs ten times a
second and builds one object:

- `imports: [counter_cpp]` loads `counter_cpp`, one of Sen's example packages. It holds `counter_cpp.CounterImpl`, a
  C++ class of the model `counter_model`.
- The object is a counter named `ticks`, which counts by 2 up to 20.
- The counter is published on the bus `local.counters`. A bus is named `<session>.<bus>`, as
  [Sen's concepts](../../users_guide/main_concepts.md#buses) explain. The program loads no
  [ether](../../components/ether.md), Sen's network component, so its buses stay in this process.
  [Tutorial 1](reading_a_running_system.md) loads ether to read the counters of another process.
- `group: 3` sets when the component starts. The kernel starts its components in ascending group order, each group
  fully up before the next, and stops them in the reverse order. [Configuration](../../users_guide/configuration.md)
  says more about groups.

### Hosting the kernel

The statements after the YAML host the kernel:

- `KernelConfig.FromYamlString` reads the configuration from the string. `KernelConfig.FromYamlFile` reads one from a
  file.
- `config.Link<CounterModel.Package>()` gives the kernel the types of `counter_model`, from the model's C# assembly.
  Call it once for every model your C# code uses, before `Kernel.Create`. `CounterModel.Package` and `Counter` are
  generated from the model's STL, in Sen's `examples/packages/counter_model`.
- `config.Add` adds the C# component. It runs in the same kernel as the YAML's components.
- `kernel.Run()` starts the components, waits until the kernel stops and returns its exit code, which the program
  returns. Until then, Ctrl+C asks the kernel to stop.

### The component

`Printer` extends `Sen.Component`. Its options put it in group 4, so it starts once the counter's component is up, and
give it a cycle every 100 milliseconds.

`RunAsync` is the component's body. Sen starts it when the component's run starts, on the component's thread, and the
code after each `await` runs on that thread too:

- `Counter.Subscribe` opens a subscription with a query in [Sen's query language](../../users_guide/sql.md). It holds
  a `Counter` for each counter that the query selects.
- The counter reaches the subscription in a later cycle, so the first loop waits for it a cycle at a time, with
  `context.NextCycle()`.
- `ticks.Value` and `ticks.Limit` are the counter's properties as they were when the cycle started. They change while
  the body waits, not in the code between two awaits. [The cycle and the values you read](cycle.md) says more.
- `context.Delay` waits 300 milliseconds on Sen's clock. The counter counts ten times a second, so the printer shows
  about every third value.
- `context.RequestStop()` asks the kernel to stop, with exit code 0, and `kernel.Run()` returns.

## Next

[Your own model](your_own_model.md) builds a model and a program of your own, and watches them from another
process. [Tutorial 1](reading_a_running_system.md) reads counters that a C++ program publishes in another process, and
[the tutorials](tutorials.md) list the others.
