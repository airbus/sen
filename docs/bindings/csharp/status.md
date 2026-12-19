# Status and limits

--8<-- "includes/csharp-alpha.md"

This page lists what the C# bindings cover and what they do not.

## What is covered

Every part has tests, which run with Sen's own tests when the C# bindings are built. The example column shows each
part in use.

| What | Example |
| --- | --- |
| Hosting a kernel from a YAML file or string, adding components, starting and stopping | every example |
| Reading objects through a query, what arrived and what left, `Rows` | [`print_counters`](reading_a_running_system.md) |
| Calls, their failures and their deadlines | [`calls_and_events`](calls_and_events.md) |
| Events and change handlers | [`calls_and_events`](calls_and_events.md), [`classrooms`](objects_from_a_method.md) |
| Requests to change a property, and refusals | [`ask_the_owner`](asking_an_owner.md) |
| Objects of your own: publishing, `Update`, method bodies | [`thermostat`](your_own_model.md), [`deferred_methods`](deferred_methods.md), [`classrooms`](objects_from_a_method.md) |
| Deferred methods | [`deferred_methods`](deferred_methods.md) |
| A component's body, `RunAsync`, with `NextCycle`, `Delay` and `Stopping` | [`first_program`](first_program.md) |
| C# classes exported with `config.Link<...>()` and built from the YAML file | [`built_from_yaml`](a_csharp_class_from_yaml.md) |
| HLA FOM models and the shared `Sen.Hla` | [`rpr_aircraft`](an_hla_fom.md), `terrain`, `weather`, `radar` |
| Dead reckoning with `Sen.Util` | [`rpr_aircraft`](an_hla_fom.md), `radar` |
| Sen's replayer driven from C#, and the objects it replays | `replay` |
| [Reading a recording](recordings.md) with no kernel, by name | `recording` |
| The thread rules, `WrongThreadException` | |
| Errors from your own code | |

## What is not supported

- **macOS.** The bindings are not built or tested there.
- **Releases and Conan packages.** The C# bindings are off by default, and none of these includes them. A
  [preview](setting_up.md#install-a-preview) does.
- **Giving a component work from a thread of your own.** The component's own awaits are not affected, whatever they
  wait for. See [Threads and lifetime](threads.md#what-another-thread-may-do).
- **C# classes in a YAML file run by `sen run`.** Only a C# program that exports a C# class can build it from its YAML
  file. `sen run` does not load C# code.
- **Unity's IL2CPP backend.** The runtime hands the C library callbacks that IL2CPP cannot compile, so a build that
  uses IL2CPP, as iOS, WebGL and consoles do, fails at the first component or call. The `netstandard2.0` build is for
  Unity's Mono scripting backend, which the Unity Editor uses, and no Unity project is tested. A rebuilt Sen library
  needs the Editor restarted, as [Troubleshooting](troubleshooting.md#loaded-until-the-process-ends) says.
- **Reading a recorded object as a generated class's `Row`.** A recording is read by name only, as
  [Reading a recording](recordings.md) says.

## Known limits

What ends the process, with no exception to catch, is listed on [Errors](errors.md#what-ends-the-process).

### Windows

- A program can miss `[bestEffort]` property changes of another process, on the same machine too: 1% to 3% of them, in a
  test with Sen's default network settings. Objects of its own process are not affected. Declare a property or an event
  `[confirmed]` where missing a change is not acceptable: it then travels over TCP, as
  [Main concepts](../../users_guide/main_concepts.md) says.
- The commands on these pages are for a Linux shell, except where a page shows both.

### Reading

- Reading a property of your own object gives the next value; you cannot read the value of the last commit. See
  [The cycle and the values you read](cycle.md).
- A subscription reads the latest value of each property. If the owner commits twice between two of your cycles, you
  see only the second value.
- A component that the YAML file loads, as the `replay` example loads Sen's replayer, gives the kernel its classes
  only when it publishes their first objects. A subscription that names one of them before then is refused. Link the
  class's model, as the example links the replayer's, and the kernel has the classes before it starts.
- Across processes, Sen does not keep the order of commits or of one object's updates; see
  [The cycle and the values you read](cycle.md#objects-of-another-process).
- When the process that publishes an object has another version of a type, Sen converts each value to your version,
  as [Compatibility conversions](../../users_guide/compatibility_conversions.md) describes. Under the default
  `relaxed` setting, a conversion that can lose data, such as a clamped number, is only logged.
- Sen frees the memory of an object that a C# subscription has read only after the kernel has ended. The C# object
  that stands for it stops working earlier, when the kernel's run ends.
- Another process that has not loaded the package of an object's class sees the object as the closest class it
  knows, without the members it does not know, or as a generic object. Load the package in that process's YAML file.

### Queries

- In a `WHERE`, a comparison on a property whose type is a sequence, an optional or a timestamp is false for every
  object, whatever it compares. `NOT` around the comparison makes it true for every object.
- A `WHERE` condition names a variant alternative by its type's name, so when two alternatives have types of the same
  name, it reaches only the first.

### Calls

- A call to an object of this process that is still waiting to run when the object's component stops gets no
  answer. It ends only at its deadline or when your component stops; see [Errors](errors.md#a-call-that-fails).
- A deadline shorter than two cycles of the owner's component can pass before the owner runs the call.
- A call can get no answer when the owner's queue, or the caller's, has a bound and is full; see
  [Queues](../../users_guide/configuration.md#queues). With the default `dropNewest`, Sen drops only the call or the
  answer of a `[bestEffort]` method. With `dropOldest`, it can drop any call or answer. Give a call a deadline when
  either queue has a bound.
- When the task of a deferred method ends on another thread, the answer is sent in the owner's next cycle.
- If your component stops before one of its deferred methods has answered, a caller in another process, or a caller
  in this process that does not use the model's generated code, gets no answer, as with a C++ owner; see
  [Errors](errors.md#a-call-that-fails).

### Events

- A handler registered by an object that the YAML file builds can miss an event or a property change when its `build`
  entry's `inQueue` has a bound and is full; see [Queues](../../users_guide/configuration.md#queues). With the default
  `dropNewest`, Sen drops only one that is not `[confirmed]`. With `dropOldest`, it drops the oldest work in the queue,
  whatever it is: a `[confirmed]` event or change, a call, or a call's answer. Sen logs a line for each drop. The queue
  of a C# component has no bound.
- Registering or disposing a handler on an object of another component can race Sen's delivery of that event, with
  undefined results, as in C++.

### Publishing

- An object cannot add itself to a source, or remove itself, in its own `Registered`, `Update`, `Unregistered`,
  `PreDrain` or `PreCommit`. That throws a `SenException` with `Kind` `State`. It can add or remove other objects
  there, except those of the `Add` or `Remove` that runs the hook. In the `Unregistered` that runs when its component
  stops, or when the object that the YAML file builds and that published it is removed, every `Add` and `Remove`
  throws the same way.
- When Sen refuses an `Add` because another component of this process, or an object that the YAML file builds,
  already publishes one of its names on the bus, no object of that `Add` stays published. The objects whose names were
  free get `Registered` and then `Unregistered`.
- A publication that another process rejects does not reach your code: the function passed to `Add` is not called, and
  Sen may log it. When that process rejects it because it already uses the name for an object published no later than
  yours, Sen takes your object off the bus. The object gets no `Unregistered`: it stays in its source, and its `Update`
  keeps running, until it is removed.
- A `[static_no_config]` property of an object published with `Add` can be set only until `Add` returns, `Registered`
  included. Setting it later throws a `SenException` with `Kind` `State`. On an object that the YAML file builds, it
  can be set only until its `Registered` returns, and a later set throws the same way.
- A property set or an event raised by code that handles a `CallerStopped` failure is never committed.
- Two objects can have the same `ObjectId`, and nothing detects it.
- Sen refuses a dynamic property whose type is unbounded unless it is `[confirmed]`, as
  [Main concepts](../../users_guide/main_concepts.md) says. The check misses an attribute imported from an HLA FOM, and
  a struct whose unbounded field comes from its parent struct. Updates of such a property can travel best-effort and
  be lost.

### Components

- A component's priority, CPU affinity and stack size cannot be set: `ComponentOptions` has no such settings.

### Models

- The build information of a model linked with `config.Link<...>()` is missing from what the kernel reports, in the
  shell and in [crash reports](../../users_guide/crash_reports.md).

## What alpha does not promise

See [Alpha](../index.md#alpha): the API, the CMake functions and the generated names can change.
