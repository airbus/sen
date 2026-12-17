# Tutorial 5: Deferred methods

--8<-- "includes/csharp-alpha.md"

In this tutorial you will call a method whose answer comes later, on a C++ calculator in another process. Then you
will publish a calculator written in C#, whose `fibonacci` also answers later, and a second component will call both
calculators at the same time. The example is `deferred_methods`.

When the body of a deferred method returns, the caller does not have the answer yet. The answer is sent when the
work is done, which can be several cycles later. The model's `codegen_settings.json` makes `fibonacci` deferred:

```json
--8<-- "examples/packages/calculator_model/stl/codegen_settings.json"
```

For the caller, a deferred method looks like any other method. Only its body is written differently.

## The C++ body

In C++, the body of a deferred method takes a `std::promise`. `calculator_cpp` keeps it, and its `update` answers one
waiting call each cycle:

```cpp
--8<-- "examples/packages/calculator_cpp/src/calculator_impl.cpp:fibonacci"
```

```cpp
--8<-- "examples/packages/calculator_cpp/src/calculator_impl.cpp:update"
```

The C++ side runs the calculator of [Tutorial 2](calls_and_events.md), from a YAML file like the one there.

## The C# body

In C#, the body of a deferred method returns a `Task`. Sen answers the caller when the task ends, with the task's
result, or with a failure if the task failed:

```csharp
--8<-- "bindings/cs/examples/deferred_methods/Program.cs:calculator"
```

`FibonacciImpl` starts the work on the thread pool with `Task.Run`. The component's thread does not wait for it,
and continues its cycles. `AddImpl` and `DivideImpl` answer immediately, as in C++. Their bodies return the answer. A
body that throws, as `DivideImpl` does for zero, makes the caller's call fail with the exception's message.

## Publishing the C# calculator

A component publishes an object of its own on a bus. `context.Source(bus)` opens the bus, and `Add` publishes the
object:

```csharp
--8<-- "bindings/cs/examples/deferred_methods/Program.cs:host"
```

The object belongs to the component that built it. Its methods' bodies run on that component's thread, like all of
the component's code. Publishing it on `examples.calculators` puts it beside the C++ calculator, where the other
process can see it too.

## Calling both at the same time

A second component's body, `RunAsync`, waits for both calculators, then calls `fibonacci` on both. It starts both
calls before it waits for either:

```csharp
--8<-- "bindings/cs/examples/deferred_methods/Program.cs:ask"
```

`Task.WhenAll` waits for both answers. While the answers travel, the caller's thread continues its cycles, and so do
the owners' threads.

## Run it

From Sen's source folder, with `$SEN_BUILD_DIR/lib` on the library search path as [Running the
examples](tutorials.md#running-the-examples) says, start the C++ side in one terminal:

```shell
"$SEN_BUILD_DIR/bin/sen" run bindings/cs/examples/deferred_methods/cpp_side.yaml
```

In another terminal, set up the same way, start the C# program:

```shell
dotnet "$SEN_BUILD_DIR/bindings/cs/examples/deferred_methods/bin/DeferredMethods/release/DeferredMethods.dll"
```

It prints:

```text
--8<-- "bindings/cs/examples/deferred_methods/expected.txt"
```

## Next

[Tutorial 6](an_hla_fom.md) reads an object of an HLA FOM, and uses dead reckoning to predict where it will be.
