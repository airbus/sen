# The cycle and the values you read

--8<-- "includes/csharp-alpha.md"

A component runs in cycles, as Sen's [execution model](../../users_guide/execution_model.md) describes. Each cycle
drains what arrived, runs the component's code, and commits what it changed; [the mental
model](../../users_guide/mental_model.md) explains these words. This page says what your C# code reads in a cycle,
and for how long.

## A property is its value at the start of the cycle

`counter.Value` reads the value the object had when the current cycle started, as `getValue()` does in C++. It does
not change while `OnCycle` runs, however often you read it.

A property of an object of your own is different: reading it gives the next value, the one that the next commit
publishes. You cannot read the value of the last commit.

## The same object in every cycle

You can keep an object in a field. It stays the same object from cycle to cycle, and its properties always give the
values of the current cycle. When the object leaves the subscription, its `IsAlive` becomes false, and reading it
throws a `SenException`.

When the run ends, every object of a subscription becomes not alive, and in `OnRunEnded` it still reads its last
values.

## What arrived and what left

A subscription's `Added` and `Removed` list the ids of the objects that arrived and left in this cycle. `TryGet(id,
out obj)` finds an object that arrived. An object that left can no longer be read, so keep what you need from an
object when it arrives.

## `Rows`, for speed

A subscription also gives the same values as one packed array, `Rows`, with one plain struct for each object. Reading
it allocates no memory and does no lookups. Use it when a loop walks thousands of objects in every cycle.
`Objects[i]` is the object whose values are in `Rows[i]`. A row is valid for one cycle, and its position changes when
objects arrive or leave.

## Strings

A string property of an object you read is a `Utf8Ref`, a view of the text where Sen holds it, so reading it allocates
nothing. Treat the view as valid until the end of the cycle, and an event's argument as valid only inside its handler.
Call `ToString()` to keep the text.

## Objects of another process

Across processes, Sen does not keep these orders, in C++ as in C#:

- Objects that another process publishes can come from different commits of it in the same cycle: Sen delivers each
  object's update on its own, and a cycle reads what has arrived. Do not assume that two objects read in one cycle
  were published together.
- A property of an object published by another process can read an older value than it did a cycle before: an older
  update can land after a newer one.

## Where the code after an `await` runs

In each cycle of a component, its code runs in this order:

1. Its subscriptions move to the values of this cycle.
2. Each `NextCycle` made before this cycle completes, and so does each `Delay` made before this cycle whose time has
   come.
3. The work queued for the component's thread runs: the code after each `await` whose task has completed since the
   last cycle, those of step 2 included. All of it runs here, so many awaits that complete together make the cycle
   longer.
4. `OnCycle` runs.

So the code after an `await` reads the values that the `OnCycle` after it reads. When `OnCycle` completes a
`TaskCompletionSource` that `RunAsync` awaits, the code after that `await` runs at once, inside `OnCycle`, unless the
source was created with `TaskCreationOptions.RunContinuationsAsynchronously`.

A wait made in a cycle ends in a later cycle, whichever code made it: `OnCycle`, an event handler, or the code after
an `await`. A `NextCycle` made before the first cycle, in `OnRunStarting` or in `RunAsync` before it first waits,
completes in the first cycle, and so does a `Delay` made there whose time has come by then.

An object that the YAML file builds goes through the same steps before each of its `Update`s, with `Update` in place
of `OnCycle`. A `NextCycle` that it calls before its first `Update`, in its `Registered` or in a handler or a method
body that runs before then, completes in the cycle of that first `Update`, before the `Update` runs.

## When the run ends

When the kernel stops, a call that the component still waits for fails with `CallerStopped`, and each object that the
component publishes leaves its source and gets its `Unregistered`. Then, on the component's thread:

1. `Stopping` is canceled, and the callbacks registered on it run.
2. Each `NextCycle` and `Delay` still waiting ends canceled.
3. The work queued for the component's thread runs, in rounds: each round runs what the round before it queued, and the
   rounds end at the first one that finds nothing queued, or after a few. The code after the calls and the waits
   that ended runs here, so a `catch` or `finally` around them runs before `OnRunEnded`. An `await` in it of a task
   that is still running when the rounds end does not resume.
4. `OnRunEnded` runs.
5. What the component still holds is released. Work still queued is dropped, and Sen logs a line that counts it. Work
   queued later is dropped too. [Errors](errors.md#work-that-did-not-run) shows the lines that Sen logs.

These steps run whenever the kernel stops, also when another component has failed. They run too when an object of the
component throws in the `Unregistered` that the stop runs: `Stopping` is canceled and the waits end canceled as that
failure is reported, and steps 3 to 5 follow, so a `catch` or `finally` around those waits still runs before
`OnRunEnded`.

When this component fails during its run, the steps do not run. As it fails, `Stopping` is canceled and the waits end
canceled, but the work queued for the component does not run: the code after those waits, a `catch` or `finally`
around them included, is dropped, and `OnRunEnded` is not called. The work left is counted when the kernel's run ends.

A run that Sen ends in its own code, with no hook to end it, has `Stopping` canceled at the kernel's join, on the
thread that joins, and the code after its waits does not run.

## Another thread

None of this is readable from another thread. A component that must give values to another thread can take a
`Snapshot`, as [Threads and lifetime](threads.md#what-another-thread-may-do) says. Or it can copy what it needs into
plain values, as [Tutorial 8](a_dotnet_service.md) does.
