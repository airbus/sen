# Coming from C++

--8<-- "includes/csharp-alpha.md"

This page maps what you write in C++ to what you write in C#. The concepts are Sen's and do not change. The tables use
the `counter_model` and `calculator_model` classes of the [tutorials](tutorials.md).

## Who hosts the kernel

In C++ you write a package, name its classes in a YAML file and start it with `sen run`. The `sen` program hosts the
kernel.

In C# your own program hosts the kernel. It reads the same YAML file, adds its components in code and starts the
kernel itself:

```csharp
--8<-- "bindings/cs/examples/print_counters/Program.cs:main"
```

The YAML file still loads Sen's components and builds C++ objects from packages, as it does for `sen run`. It can
also build C# objects, from classes that the program exports, as [Tutorial 3](a_csharp_class_from_yaml.md) shows. A
YAML file that names a C# class runs in that program, not in `sen run`: `sen run` does not load C# code.

## Names

A package becomes a namespace in the casing .NET uses: `counter_model` becomes `CounterModel`. A class keeps its
name, and a member keeps its name with its first letter in upper case: `reachedTen` becomes `ReachedTen`. [The
generated C# code](generated_code.md#names) has the full rule.

## The model

| C++ | C# |
| --- | --- |
| `add_sen_package(TARGET counter_model ...)` | the same, with `PUBLIC_SYMBOLS`, and `add_sen_cs_package(PACKAGE counter_model ...)` beside it |
| `CounterInterface`, the object a consumer holds | `Counter`, a struct |
| `CounterBase`, which an owner derives from | `Counter.Base` |
| `SEN_EXPORT_CLASS(CounterImpl)` | `config.Link<CounterModel.Package>().Counter.Export<CounterImpl>(factory)` |

## A component's hooks

| C++ `sen::kernel::Component` | C# `Sen.Component` |
| --- | --- |
| `preload`, `load`, `init` | `OnPreload`, `OnLoad`, `OnInit` |
| `init` answering `done()` or `delay(time)` | `OnInit` answering `InitResult.Done` or `InitResult.Delay(time)` |
| `run`, before `execLoop` | `OnRunStarting` |
| the function `execLoop` calls each cycle | `OnCycle` |
| work that spans cycles, kept as state between calls of that function | `RunAsync`, the component's body: it starts right after `OnRunStarting`, and `await context.NextCycle()` waits for the next cycle |
| `run`, after the loop | `OnRunEnded` |
| `unload`, `postUnloadCleanup` | `OnUnload`, `OnPostUnloadCleanup` |
| the component's group and cycle time, in the YAML file | `ComponentOptions.Group` and `ComponentOptions.CycleTime` |
| the component's logger | `Log(LogLevel.Info, text)` |
| `api.requestKernelStop(exitCode)` | `RequestStop(exitCode)` |
| what `api` reads of the kernel, such as `getAppName()` | the `RunContext` that `OnRunStarting` and `RunAsync` are handed, such as `context.ApplicationName` |

## Reading objects

| C++ | C# |
| --- | --- |
| `api.selectAllFrom<CounterInterface>(bus)` | `Counter.Subscribe(context, "SELECT counter_model.Counter FROM examples.counters")` |
| `counters->list.getObjects()` | `counters.Objects` |
| `counter->getName()`, `counter->getValue()` | `counter.Name`, `counter.Value` |
| `counter->onValueChanged({this, callback})` | `counter.OnValueChanged(handler)`, which returns an `IDisposable` |

## Calls and events

| C++ | C# |
| --- | --- |
| `calculator->add(a, b, {this, callback})` | `await calculator.AddAsync(a, b, deadline)` |
| the callback's error | a `CallFailedException`, from the `await` |
| `counter->setNextLimit(v)` on another component's object | `await counter.SetNextLimitAsync(v, deadline)`, which returns a `RequestOutcome` |
| `calculator->onDivisionByZero({this, callback})`, which returns a `ConnectionGuard` | `calculator.OnDivisionByZero(handler)`, which returns an `IDisposable` |

## Objects of your own

| C++ | C# |
| --- | --- |
| `setNextValue(v)`, `getNextValue()` | `Value = v`, `Value` |
| `update(sen::kernel::RunApi&)` | `Update(RunContext)` |
| `registered(sen::kernel::RegistrationApi&)` | `Registered(RunContext)` |
| `unregistered(sen::kernel::RegistrationApi&)` | `Unregistered(RunContext)` |
| `api.getTime()`, `api.getAppName()` | `context.Time`, `context.ApplicationName`. In `Registered` of an object that the YAML file builds, the time is refused, as `RegistrationApi` lacks it. |
| `resetImpl()` | `ResetImpl()` |
| a deferred method's `std::promise` | a `Task` that the body returns |
| `limitAcceptsSet(limit)` | `LimitAcceptsSet(limit)` |
| `reachedTen(value)`, which raises the event | `ReachedTen(value)` |
| `source->add(object)`, `source->remove(object)` | `source.Add(obj)`, `source.Remove(obj)` |

## Errors and threads

- An exception in a C# component's code, or in `Update` of an object that a component owns, or in one of their event
  handlers, stops the kernel with exit code 1, instead of ending the process. In `Update` of an object that the YAML
  file builds, or in one of its event handlers, it ends the process, as in C++. The body of a method that throws makes
  the caller's call fail, as in C++. [Errors](errors.md) has the full list.
- An object that the YAML file builds builds its own objects in a hook, not in its constructor. They are removed with
  it, right after its `Unregistered`; in C++ they stay until the object is destroyed. When its pipeline removes it, a
  call it still waits for fails with `CallerStopped`, and what it did not dispose is released. Its pipeline stopping
  and its pipeline removing it are the same moment for it.
- Each component has its own thread, as in C++, and C# checks it: reading a subscription from another thread throws
  `WrongThreadException`. [Threads and lifetime](threads.md) says what another thread may touch.
- `OnCycle` is never `async`: code that waits goes in `RunAsync`. [Tutorial 2](calls_and_events.md#awaiting-in-runasync)
  shows a body that awaits calls.

## Ctrl+C

`sen run` turns Ctrl+C and SIGTERM into a stop. In a program that hosts the kernel, `kernel.Run()`, which the program
at the top of this page calls, starts the kernel, waits for it to stop and returns the exit code. Until then, Ctrl+C
asks the kernel to stop with exit code 0 instead of ending the process. With the .NET 8 build of `Sen.dll`, SIGTERM
does the same: a container or a service manager sends it to stop a program.

A Ctrl+C pressed while the components are still starting is kept, and the kernel stops as soon as it can. Call `Start`
and then `Join` instead when the program handles the signals itself. A program that must not block calls `Start`
and awaits or polls `Stopped`, as the next section says. Without a handler, .NET ends
the process on Ctrl+C before the kernel stops. A program hosted as a .NET service gets both signals from its host, as
[Tutorial 8](a_dotnet_service.md) shows.

## A program that must not block

`kernel.Join()` waits for the kernel to stop and returns its exit code. A game or a desktop application cannot wait
on its main thread. `kernel.Stopped` is a `Task<int>` that ends with the same exit code: check `IsCompleted` each
frame, wait with a time limit, or `await` it. Disposing a kernel that still runs asks it to stop and waits until it
has. To end without blocking, call `kernel.RequestStop`, then `await` `Stopped` or check it each frame, then dispose
the kernel.

A process can create a second kernel after it has disposed the first one, but not while the first one exists.
