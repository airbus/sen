# Tutorial 2: Call methods and listen to events

--8<-- "includes/csharp-alpha.md"

In this tutorial you will call the methods of a C++ calculator in another process, listen to one of its events, and
see how a call that gets its answer differs from one that fails. The example is `calls_and_events`.

The calculator is of the class `calculator_model.Calculator`:

```rust
--8<-- "examples/packages/calculator_model/stl/calculator_model/calculator.stl"
```

## The C++ side

Sen's `calculator_cpp` package implements the class. Its `divide` raises `divisionByZero` and then throws when it
is asked to divide by zero:

```cpp
--8<-- "examples/packages/calculator_cpp/src/calculator_impl.cpp:divide"
```

`sen run` publishes one calculator, `calc`, on the bus `examples.calculators`, and loads ether:

```yaml
--8<-- "bindings/cs/examples/calls_and_events/cpp_side.yaml"
```

The C# side's YAML file loads ether, as in [Tutorial 1](reading_a_running_system.md).

## The component

```csharp
--8<-- "bindings/cs/examples/calls_and_events/Program.cs:component"
```

A call to another process can take a `Deadline`. Without one, a call that never gets an answer waits forever. This
component gives every call five seconds.

The component subscribes to the calculators, as Tutorial 1 subscribes to the counters:

```csharp
--8<-- "bindings/cs/examples/calls_and_events/Program.cs:subscribe"
```

## Calls are tasks

Each method of `Calculator` has a C# method that ends in `Async` and returns a `Task`: `AddAsync`, `DivideAsync`
and `FibonacciAsync`. `await` waits for the answer:

```csharp
--8<-- "bindings/cs/examples/calls_and_events/Program.cs:use"
```

- `await calculator.AddAsync(3.0, 4.0, Patience)` gives the method's answer, `7`.
- When the C++ body throws, the task fails with a `CallFailedException`. Its `Reason` is `BodyThrew`, and its message
  is the text of the C++ exception. Other reasons say, for example, that the deadline passed. [Errors](errors.md)
  lists them.
- After an `await`, the code continues on the component's thread, so it can read the component's fields without a
  lock.

## Awaiting in `RunAsync`

`OnCycle` returns `void`. If you mark it `async`, it returns at its first `await`, and the cycle ends before the
rest of `OnCycle` runs. So the component puts its awaits in its body, `RunAsync`, which returns a `Task`. Sen starts
the body right after `OnRunStarting`:

```csharp
--8<-- "bindings/cs/examples/calls_and_events/Program.cs:body"
```

`await context.NextCycle()` waits for the component's next cycle. The body waits until the calculator has arrived,
calls it, waits for the event, and asks the kernel to stop.

If the body throws, for example because a call's deadline passed, the component fails and the kernel stops with exit
code 1, as [Errors](errors.md#when-your-own-code-throws) says. Sen looks only at the body's own task, so await every
task that the body starts: a failure that no code reads is lost. [Threads and lifetime](threads.md#await) says more
about the body, its waits and the stop.

## Events

`calculator.OnDivisionByZero(handler)` registers a handler for the event, as `onDivisionByZero` does in C++. The
handler takes the event's arguments, a `Calculator.DivisionByZeroArgs`. `divisionByZero` has none, so the lambda in
the body names its parameter `_`. The handler runs on the component's thread, in the cycle in which the event
arrives. The call returns an `IDisposable`, which ends the registration when it is disposed:

```csharp
--8<-- "bindings/cs/examples/calls_and_events/Program.cs:ended"
```

The example disposes the registration in `OnRunEnded`, to show the call. A registration that the component still
holds ends with the run anyway, so the dispose is optional there. Dispose it earlier to stop the handler earlier.

## Run it

From Sen's source folder, with `$SEN_BUILD_DIR/lib` on the library search path as [Running the
examples](tutorials.md#running-the-examples) says, start the C++ side in one terminal:

```shell
"$SEN_BUILD_DIR/bin/sen" run bindings/cs/examples/calls_and_events/cpp_side.yaml
```

In another terminal, set up the same way, start the C# program:

```shell
dotnet "$SEN_BUILD_DIR/bindings/cs/examples/calls_and_events/bin/CallsAndEvents/release/CallsAndEvents.dll"
```

It prints these lines:

```text
--8<-- "bindings/cs/examples/calls_and_events/expected.txt"
```

and, somewhere before `done`, `client: the calculator raised divisionByZero`. The event and the call's answer
travel separately, so the event's line can come before or after the line of the failed call.

## Next

[Tutorial 3](a_csharp_class_from_yaml.md) writes a class in C# and has the YAML file build it.
