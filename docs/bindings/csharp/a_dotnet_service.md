# Tutorial 8: Host Sen in a .NET service

--8<-- "includes/csharp-alpha.md"

In this tutorial you will host a Sen kernel in a .NET web application, as a background service. A component reads a
counter that a C++ program publishes in another process, and the web application answers `GET /counters` with what
it read. The example is `counter_service`.

## The C++ side

The C++ side publishes one counter, `myCounter`, on `examples.counters`, which counts by 5:

```yaml
--8<-- "bindings/cs/examples/counter_service/cpp_side.yaml"
```

## The web application

The program is an ASP.NET application, so its project file uses the Web SDK, `Microsoft.NET.Sdk.Web`. The rest is as in
[Your own model](your_own_model.md#the-programs-project): the installed `Sen.dll` and the model's project. It also
copies the YAML file beside the program:

```xml
--8<-- "bindings/cs/examples/counter_service/CounterService.csproj"
```

The kernel's YAML file loads ether, so that the kernel finds the counter of the other process:

```yaml
--8<-- "bindings/cs/examples/counter_service/csharp_side.yaml"
```

`Main` registers the service that hosts the kernel. It also registers the board, a small class that passes the
counters' values from Sen to the web requests:

```csharp
--8<-- "bindings/cs/examples/counter_service/Program.cs:main"
```

## The kernel as a hosted service

`SenService` is a `BackgroundService`, and the host passes its primary constructor the board and the application's
lifetime. It starts the kernel, waits until the kernel stops, and asks it to stop when the host stops:

```csharp
--8<-- "bindings/cs/examples/counter_service/Program.cs:service"
```

- `await Task.Yield()` comes first because the host runs `ExecuteAsync` up to its first `await` before it goes on with
  its own start. `kernel.Start()` returns when every component has started, so without it the web server would wait for
  all of them.
- `kernel.Stopped` is a `Task<int>` that ends with the kernel's exit code. Awaiting it does not block a thread.
  `kernel.Run()`, which the other tutorials call, would block until the kernel stops, and so would `kernel.Join()`.
  So the service calls `kernel.Start()` and awaits `Stopped`.
- The host cancels its stopping token on Ctrl+C, or on the SIGTERM that a service manager sends. A callback
  registered on the token asks the kernel to stop, with `kernel.RequestStop(0)`. So the program needs no Ctrl+C
  handler of its own.
- A kernel that stops with an exit code other than 0, for example because a component failed, stops the
  application too, with that code.

## Passing values from the component to the web requests

A component's data belongs to its thread, and a web request runs on another. So the component copies what it reads
into plain values each cycle, builds a new array of them, and puts the new array in place of the old one:

```csharp
--8<-- "bindings/cs/examples/counter_service/Program.cs:watcher"
```

```csharp
--8<-- "bindings/cs/examples/counter_service/Program.cs:reading"
```

```csharp
--8<-- "bindings/cs/examples/counter_service/Program.cs:board"
```

`CounterReading` is a record, whose values cannot change once it is built. An object's `Name` is a `string`, and so
is a copy of it. A string property of an object is a `Utf8Ref`, which is valid only for the cycle in which it is
read. Copy it with `ToString()` before it goes to another thread.

The web side reads the latest array and nothing else. An array is never changed after it is handed over, so a
request can read it while the component builds the next one. [Threads and lifetime](threads.md) says what another
thread may touch.

## Run it

From Sen's source folder, with `$SEN_BUILD_DIR/lib` on the library search path as [Running the
examples](tutorials.md#running-the-examples) says, start the C++ side in one terminal:

```shell
"$SEN_BUILD_DIR/bin/sen" run bindings/cs/examples/counter_service/cpp_side.yaml
```

In another terminal, set up the same way, start the service:

```shell
dotnet "$SEN_BUILD_DIR/bindings/cs/examples/counter_service/bin/CounterService/release/CounterService.dll"
```

ASP.NET listens on the address in `ASPNETCORE_URLS`. When that variable is not set, it listens on port 5000. In a third
terminal:

```shell
curl http://localhost:5000/counters
```

It answers `[]` until ether has found the other process, then `[{"name":"myCounter","value":20}]`, with a value that
grows by 5 every cycle. Stop the service with Ctrl+C. Among the lines it prints are these:

```text
--8<-- "bindings/cs/examples/counter_service/expected.txt"
```

## Next

That is the last tutorial. [Coming from C++](coming_from_cpp.md) maps what you know in C++ to C#, and the
[Examples](examples.md) page lists every example.
