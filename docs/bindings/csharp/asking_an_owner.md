# Tutorial 4: Ask an owner to change a property

--8<-- "includes/csharp-alpha.md"

In this tutorial you will ask the owner of a C++ counter, in another process, to stop the counter and to change its
limit. The owner refuses a limit below the counter's value, and the C# program reads the refusal as an answer, not as
an exception. The example is `ask_the_owner`.

## What can be asked

In the counter's STL, `running` and `limit` are marked `[writable]`: another component may ask to change them.
`value` is not, so only its owner sets it:

```rust
--8<-- "examples/packages/counter_model/stl/counter_model/counter.stl"
```

The model's `codegen_settings.json` makes `limit` a checked property. The owner's code accepts or refuses each new
value of a checked property, and `counter_cpp` refuses a limit below the counter's value:

```cpp
--8<-- "examples/packages/counter_cpp/src/counter_impl.cpp:check"
```

The C++ side publishes one counter, `counter1`, on `examples.counters`, with a limit of 1000:

```yaml
--8<-- "bindings/cs/examples/ask_the_owner/cpp_side.yaml"
```

## Asking

For each writable property, `Counter` has a method that asks for a new value: `SetNextRunningAsync` and
`SetNextLimitAsync`. Each returns a `Task<RequestOutcome>`:

```csharp
--8<-- "bindings/cs/examples/ask_the_owner/Program.cs:ask"
```

- `RequestOutcome.Accepted` means that the owner took the value as the property's next value. `Refused` means that
  it declined, and `Message` gives the reason. Its `ToString()` prints `Accepted`, or `Refused:` followed by the
  message.
- An accepted value is not there yet when the task ends. It arrives with the owner's next commit, as any other change
  does, so `AskAsync` waits until `counter.Running` reads `false` before it looks at the value.
- A refusal is an answer. The task fails, with a `CallFailedException`, only when the request itself did not get
  an answer, for example because its deadline passed.

The component's body waits until the counter has arrived, then awaits `AskAsync`, as
[Tutorial 2](calls_and_events.md#awaiting-in-runasync) awaits its calls:

```csharp
--8<-- "bindings/cs/examples/ask_the_owner/Program.cs:body"
```

## Run it

From Sen's source folder, with `$SEN_BUILD_DIR/lib` on the library search path as [Running the
examples](tutorials.md#running-the-examples) says, start the C++ side in one terminal:

```shell
"$SEN_BUILD_DIR/bin/sen" run bindings/cs/examples/ask_the_owner/cpp_side.yaml
```

In another terminal, set up the same way, start the C# program:

```shell
dotnet "$SEN_BUILD_DIR/bindings/cs/examples/ask_the_owner/bin/AskTheOwner/release/AskTheOwner.dll"
```

It prints:

```text
--8<-- "bindings/cs/examples/ask_the_owner/expected.txt"
```

The refusal's line ends with Sen's message, `Refused: invalid value for property limit`.

## Next

[Tutorial 5](deferred_methods.md) calls a method whose answer comes later, and writes one in C#.
