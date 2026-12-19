# Sen in a .NET service

Tutorial 8 of the C# bindings. A C++ program publishes a counter; a .NET web application, in another process, hosts
Sen's kernel as a background service. A C# component reads the counter each cycle and copies what it reads into plain
values, which `GET /counters` answers. The host's stop, on Ctrl+C or the SIGTERM a service manager sends, stops the
kernel.

- `cpp_side.yaml` runs the C++ side, a `counter_cpp` counter, under `sen run`.
- `Program.cs` adds `SenService`, a `BackgroundService` whose `ExecuteAsync` starts a kernel from `csharp_side.yaml`,
  which loads ether, and awaits `kernel.Stopped`, so the wait holds no thread. The host's stopping token asks the
  kernel to stop.
- A kernel that stops by itself, because a component failed, stops the application too, with its exit code.
- The component's data belongs to its thread, and a web request runs on another: the component builds a new array
  of `CounterReading` each cycle and hands it over whole through `CounterBoard`, and the web side reads only that.
- `CounterService.csproj` uses the web SDK, which runs on .NET 8.

To run it, start `sen run cpp_side.yaml`, then the service in another terminal, then
`curl http://localhost:5000/counters`. ASP.NET listens where `ASPNETCORE_URLS` says, port 5000 when it says nothing.
The service answers `[{"name":"myCounter","value":...}]` once ether has found the other process, and `[]` before.

[Tutorial 8: Host Sen in a .NET service][tutorial], in Sen's documentation, walks through this example's code.

[tutorial]: ../../../../docs/bindings/csharp/a_dotnet_service.md
