# Threads and lifetime

--8<-- "includes/csharp-alpha.md"

Sen calls your code on threads that it creates. Sen's [page on threading](../../users_guide/threading.md) says which
thread runs your code and what you may call from each thread. The same rules hold in C#, with these differences:

- A throw from a C# component's code, or from an object that a component owns, stops the kernel instead of ending the
  process, as [Errors](errors.md) says. A throw from `Update` of an object that the YAML file builds, or from one of its
  event handlers, ends the process, as in C++.
- A registration ends when you dispose the `IDisposable` that registering returned, or when the run ends. It does
  not end when an object that it names is destroyed.

This page gives the C# names and says what C# adds.

## Which thread runs what

| What Sen calls | On which thread |
| --- | --- |
| `OnRunStarting`, `RunAsync`, `OnCycle`, `OnRunEnded` | the component's own thread |
| `Registered`, `Update`, `Unregistered` of an object, and the bodies of its methods | the thread of the component that owns the object |
| the same, for an object that the YAML file builds | the thread of the object's `build` entry |
| an event handler or a change handler | the thread of the component, or of the `build` entry, that registered it |
| the code after an `await` | the thread that made the `await`: a component's, or a `build` entry's |
| `OnPreload`, `OnLoad`, `OnInit`, `OnUnload`, `OnPostUnloadCleanup` | a thread of the kernel, the same for every component |
| `Dispose(bool)` of an object, where your class overrides it to release what it holds | the thread that calls `Dispose`, which may be any thread |

None of these is the thread that called `Kernel.Start`.

`OnPreload`, `OnLoad` and `OnInit` run before the component's thread starts. `OnUnload` and `OnPostUnloadCleanup`
run after it has ended. So the data of one component is never used by two threads at once, and it needs no lock.

## What another thread may do

A thread of your own, such as a UI thread or a thread-pool thread, may not read or change a subscription, one of its
objects or an object that a component owns. Each of these throws `WrongThreadException` when it is used from the
wrong thread. The check is made at every use, so the mistake shows the first time and not as a rare crash.

Another thread may do these things:

- Read a `Snapshot`. The component calls `subscription.Snapshot()` on its own thread and gets a copy of the rows. Any
  thread can read that copy until it is disposed.
- Call `Kernel.RequestStop`, or the `RequestStop` of a component or of its `RunContext`. Each only signals the
  kernel, and once the run has ended none does anything.
- Call `Kernel.Join` and dispose the kernel, if that thread is not one that Sen created.
- Dispose an object that a component owns.

A thread of your own has no way to give a component work to run on the component's thread: the
`SynchronizationContext` of its hooks is not part of the API. Instead, a thread of your own can
read a `Snapshot`, or leave values in a place that the component reads in its next cycle.
[Tutorial 8](a_dotnet_service.md) shows the opposite direction: there the component leaves values for web requests to
read.

This does not limit the component's own awaits. The code after an `await` made on the component's thread runs on that
thread whatever the task is, as [`await`](#await) says, also when a thread of your own completes the task.

A component's own thread cannot call `Kernel.Join` or `Kernel.Run`, or dispose the kernel. Each throws
`WrongThreadException`, because the thread would wait for itself. For the same reason, it must not block on
`Kernel.Stopped`: the wait never ends, because the kernel cannot stop while one of its components blocks. An `await`
of `Stopped` in a component's code does not block, and it never resumes: `Stopped` ends after the component's run is
over, and the code after the `await` is dropped. [Errors](errors.md#work-that-did-not-run) shows the warning that Sen
logs for such work.

## `await`

A call on an object returns a `Task`. The code after an `await` made on the component's thread runs on that thread,
whatever the task is: a call, `NextCycle`, `Delay`, `Task.Delay`, `Task.Run` or a read from a file. It runs at the
latest in the next cycle, before `OnCycle`, so it can use the component's data with no lock.
[The cycle and the values you read](cycle.md#where-the-code-after-an-await-runs) says where it runs in a cycle. In an
object that the YAML file builds, it runs on the thread of the `build` entry, before the object's next `Update`, after
that cycle's rows are read.

`ConfigureAwait(false)` gives up the component's thread: when the task has not completed at the `await`, the code
after it runs on another thread, where reading a subscription, one of its objects or an object that the component
owns throws `WrongThreadException`.

On the component's thread, do not call `Wait()` on a task that has not completed, and do not read its `Result`, when
the task needs that thread to complete: a call's task, one from `NextCycle` or `Delay`, or an `async` method of yours
that awaits on that thread. The thread would wait for itself, so the wait never ends.

### The component's body

Code that waits goes in the component's body, `RunAsync`, which returns a `Task`; `OnCycle` is never `async`, as
[Tutorial 2](calls_and_events.md#awaiting-in-runasync) shows. Sen starts the body on the component's thread right
after `OnRunStarting` returns, in the same hook, with the `RunContext` that `OnRunStarting` got. When the body's task
ends, the component goes on cycling until the kernel stops, so a body that has done the program's work calls
`RequestStop`. A body that throws fails the component, as [Errors](errors.md#when-your-own-code-throws) says.

The `RunContext` gives the body what it waits on:

- `NextCycle()` returns a task that completes in the component's next cycle, with that cycle's `Cycle`.
- `Delay(duration)` returns a task that completes in the first cycle whose time is at least the current cycle's time
  plus `duration`, and never in the current cycle. It waits on Sen's clock, virtual time included; `Task.Delay` waits
  on the clock on the wall. A negative `duration` throws `ArgumentOutOfRangeException`.
- `Stopping` is a `CancellationToken` that is canceled as the run ends: at a stop before `OnRunEnded`, and when the
  component fails, where the failure is reported. A callback registered on it runs on the thread that cancels it,
  which is the component's own thread except in the case at the kernel's join that
  [The cycle and the values you read](cycle.md#when-the-run-ends) describes. Pass the token to work that must end
  with the run, such as `Task.Delay` or a request to a web service. Any thread can read it.

Any code on the component's thread can call `NextCycle` and `Delay`; another thread gets a `WrongThreadException`.
Once the run has ended, both return a canceled task at once, from any thread. So a loop around them that catches
every exception checks `Stopping`, or it spins for ever on the component's thread:

```csharp
protected override async Task RunAsync(RunContext context)
{
    while (!context.Stopping.IsCancellationRequested)
    {
        try
        {
            await context.Delay(TimeSpan.FromSeconds(1));
            Poll();   // your own work, which can throw
        }
        catch (Exception failure) when (failure is not OperationCanceledException)
        {
            Log(LogLevel.Warn, failure.Message);
        }
    }
}
```

An object that the YAML file builds gets `NextCycle`, `Delay` and `Stopping` on the `RunContext` of its hooks too. It
can call `NextCycle` from its `Registered` on, and `Delay` from its first `Update` on, as it can read the time. Its
`Stopping` is canceled on the thread of its `build` entry when its pipeline removes it, as
[Tutorial 3](a_csharp_class_from_yaml.md#what-else-an-object-that-the-yaml-file-builds-can-do) says. For an object
that is never removed, it is canceled at the kernel's join, on the thread that joins, and the code after its waits
does not run.

## Lifetime

A subscription, an event registration, a source and an object of your own are `IDisposable`. Anything that a component
still holds when its run ends is released then, so disposing only releases it earlier. Anything that an object the YAML
file builds still holds is released when its pipeline removes it, right after its `Unregistered`.

- Disposing an object of your own releases your reference to it, as dropping a `shared_ptr` does in C++. The object
  stays on its bus until `source.Remove(obj)` removes it, or until its component stops.
- An object of another component, read through a subscription, can be read while it is in the subscription.
  [The cycle and the values you read](cycle.md#the-same-object-in-every-cycle) says what happens when it leaves.
- The C# object that stands for an object that the YAML file builds stops working when its pipeline removes it, or
  when the kernel's run ends if it was never registered. Work given to it after that does not run, and Sen logs that
  the object has left its pipeline.
