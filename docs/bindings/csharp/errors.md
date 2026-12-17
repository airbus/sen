# Errors

--8<-- "includes/csharp-alpha.md"

An error reaches a C# program in one of these ways: an exception where you made the call, a task that fails, a
returned value that reports a refusal, or the kernel stopping. This page says which one to expect.

## An exception where you made the call

| Exception | What it means |
| --- | --- |
| `SenException` with `Kind` `State` | This cannot be done now. Examples: building an object outside a method of its component, before the run; using a model that was not linked before the kernel was created; in `Registered` of an object that the YAML file builds, reading the time, which it has from its first `Update` on. |
| `SenException` with `Kind` `Refused` | Sen refused it. Examples: a value outside the range of its type, or a model's assembly and its [glue library](your_own_model.md#glue) built from different STL files. |
| `SenException` with `Kind` `Detached` | The object or the subscription is gone, or the run is. Examples: reading an object that has left its subscription; building an object in `OnRunEnded`. |
| `SenException` with `Kind` `Internal` | Sen raised an error, or the library failed in a way it does not expect. When your own code threw first, your exception is the `InnerException`. |
| `WrongThreadException` | The call was made on the wrong thread. See [Threads and lifetime](threads.md). |
| `ObjectDisposedException` | What you used was already disposed: a subscription, a source, a snapshot, the kernel or its configuration, or an object of your own after it was released. A published object that you dispose keeps working until it is removed or its component stops. |

The exception's message says what went wrong and, when there is a fix, what to do.

## A call that fails

A call on an object returns a `Task`. If the call does not get its answer, the task fails with a
`CallFailedException`, and an `await` on it throws that exception. Its `Reason` says what happened:

| `Reason` | What happened |
| --- | --- |
| `BodyThrew` | The method threw on the owner's side, and the message is the text of that exception. |
| `ObjectGone` | The object no longer exists, was removed, or its process had gone when the call was made, in this process or another. A call fails this way too on an object that has left its subscription, on any object once its subscription is disposed or the run has ended, on a default value of the object type, and on a C# object whose deferred method had not answered when its owner stopped. |
| `CallerStopped` | Your component, the one that made the call, stopped before the answer came. For a call made by an object that the YAML file builds, the object was removed first, and the message says that it left its pipeline. |
| `Deadline` | The deadline you gave passed, whatever process the owner is in. The method still runs to its end. |
| `ConnectionLost` | The connection to the owner's process went before the answer arrived. |

A call that you make with no `Deadline` waits for its answer with no limit.

If you do not want the answer, call `Withhold(task)` on the `RunContext` that the component got in `OnRunStarting`, or
that the object got in its hook.
The task then ends as canceled and not as failed.

## A request that is refused

Asking an owner to set a property is a call that returns a `RequestOutcome`. A refusal is a value and not an
exception, as [Tutorial 4](asking_an_owner.md) shows:

```csharp
RequestOutcome outcome = await counter.SetNextLimitAsync(0, deadline);
if (outcome.Refused)
{
    Console.WriteLine(outcome.Message);   // invalid value for property limit
}
```

## A publication that is refused

`source.Add(obj)` returns before Sen has accepted or refused the publication. If Sen refuses it, Sen calls the
function you passed to `Add`, on the component's thread, before the next cycle. If you passed no function, the
refusal goes to the log.

```csharp
source.Add(counter, refusal => Console.WriteLine($"{refusal.Reason}: {refusal.Detail}"));
```

## When your own code throws

| Where it throws | What happens |
| --- | --- |
| `OnPreload`, `OnLoad`, `OnInit` | `Kernel.Start` throws a `SenException` with the message of your exception, and your exception, with its stack, as its `InnerException`. |
| `OnRunStarting` | `Kernel.Start` returns without throwing. The component is marked as failed, and the kernel stops every component with exit code 1. |
| `RunAsync`, before it first waits | As `OnRunStarting`. Sen logs `component '<name>' failed: RunAsync threw: <type>: <message>` at Error. A `RunAsync` that returns `null` fails the same way, with `RunAsync returned null: return Task.CompletedTask when there is nothing to await` as its text. |
| `OnCycle`, an event handler, or `Update` of an object that a component owns | The component is marked as failed, and none of its methods is called again. The kernel stops every component, and `Kernel.Join` returns 1. |
| `RunAsync`, after it first waits | As `OnCycle`, and Sen logs the same line as for `RunAsync` before it first waits. A body that ends canceled fails the same way. The code still waiting does not run, as [The cycle and the values you read](cycle.md#when-the-run-ends) says. |
| `RunAsync`, as the kernel stops | Sen logs `as <name>'s run ended, RunAsync threw: <type>: <message>` at Error. The exit code does not change. A body that ends canceled then logs nothing. |
| A callback registered on `Stopping` | Sen logs `work for <name> threw as its run ended: <type>: <message>` at Error. The other callbacks and the rest of the stop still run, and the exit code does not change. When the callback runs because the component fails, the failure keeps its own text. |
| `OnRunEnded` | Sen logs it. The exit code does not change. |
| A checked property's `<Name>AcceptsSet` | The value is refused. If the owner assigned it, the assignment throws. If another component asked for it, the request gets `Refused`. |
| The body of an object's method | The caller's call fails with `BodyThrew` and the text of your exception. The component continues. |
| The factory of a class exported with `config.Link<...>()` | The kernel's run fails with the message of the factory's exception. `Kernel.Start` throws it when a C# component of the kernel is still starting at that moment, as one in a group above the `build` entry's is. Otherwise `Kernel.Join` returns 1. |
| `Update` of an object that the YAML file builds, one of its event handlers, or a hook of an object it built | The process ends, as it does when a C++ object's `update` throws. When a hook of an object it built throws inside `source.Add` or `source.Remove`, that call throws instead: a `SenException` with `Kind` `Internal`, whose message holds the text of your exception. No object of that `Add` stays published, and every object of that `Remove` is removed all the same. |
| The code after an `await` in an object that the YAML file builds, run once more after its removal | Sen logs it with the object's name. The removal goes on. |

## Work that did not run

Work for a component's thread, such as the code after an `await`, does not run once the component's run is over, as
[The cycle and the values you read](cycle.md#when-the-run-ends) says. Sen logs it under the component's name:

| Line | Level | When |
| --- | --- | --- |
| `<n> piece(s) of work queued for <name> did not run: its run had ended` | Warn | Work was still queued after the stop's last rounds and `OnRunEnded`, or at the kernel's join, for a run that Sen ended in its own code. |
| `<n> piece(s) of work queued for <name> did not run: it failed` | Warn | Work was still queued after the component failed: at the kernel's join, for a failure during the run, or after `OnRunEnded`, when one of its objects threw in the `Unregistered` that the stop runs. |
| `work for <name>'s thread, such as the code after an await, arrived after its run ended and did not run; later work is dropped without another line` | Warn | Work arrived after the work left was counted, such as the code after an `await` of `Kernel.Stopped`. Sen logs this line once. Work that arrives after the program has disposed every kernel and configuration gets no line. |

## What ends the process

These end the whole process, with no exception to catch:

- A YAML document that Sen cannot parse.
- An exception from `Update` of an object that the YAML file builds, from one of its event handlers, or from a hook
  of an object it built, as above.
- On Linux, a model whose package was built without `PUBLIC_SYMBOLS`, at the moment a C# program builds an object of
  it. The message is a `symbol lookup error` that names a symbol of the package's generated code.
  `add_sen_cs_package` refuses such a package when CMake runs, if the package is built in the same build, so you see
  this error only with a package built somewhere else.
