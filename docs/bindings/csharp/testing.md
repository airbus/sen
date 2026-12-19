# Testing a component

--8<-- "includes/csharp-alpha.md"

A component is tested inside a kernel of its own:

1. Build a configuration and add the component.
2. Run the kernel until the component says it is done.
3. Stop the kernel.
4. Check what the component recorded.

Every wait the test makes has a time limit, so a test that goes wrong fails instead of hanging.

```csharp
[Test]
public void TheWatcherSeesTheCounterReachFifty()
{
    var patience = TimeSpan.FromSeconds(20);
    var watcher = new Watcher("watcher");
    var yaml = Path.Combine(AppContext.BaseDirectory, "counters.yaml");
    using var config = KernelConfig.FromYamlFile(yaml);
    config.Link<CounterModel.Package>();
    config.Add(watcher);
    var kernel = Kernel.Create(config);
    var stuck = false;
    try
    {
        kernel.Start();
        var done = watcher.Done.Wait(patience);
        kernel.RequestStop(0);
        stuck = !kernel.Stopped.Wait(patience);
        Assert.That(stuck, Is.False, "the kernel did not stop");
        Assert.That(kernel.Stopped.Result, Is.EqualTo(0), "a component failed; the log says why");
        Assert.That(done, Is.True, "the watcher did not finish");
    }
    finally
    {
        if (!stuck)
        {
            kernel.Dispose();
        }
    }
    Assert.That(watcher.Reached, Is.GreaterThanOrEqualTo(50));
}
```

`counters.yaml` builds the C++ counter the component reads, with Sen's `counter_cpp`:

```yaml
build:
  - name: counters
    freqHz: 10
    imports: [counter_cpp]
    objects:
      - class: counter_cpp.CounterImpl
        name: myCounter
        bus: local.counters
        step: 5
        running: true
        limit: 1000
```

The component under test tells the test when it is done:

```csharp
internal sealed class Watcher(string name)
    : Component(name, new ComponentOptions { CycleTime = TimeSpan.FromMilliseconds(50) })
{
    private Counter.Subscription _counters;

    internal ManualResetEventSlim Done { get; } = new(false);

    // Written on the component's thread. The test reads it once the kernel has stopped.
    internal int Reached { get; private set; }

    protected override void OnRunStarting(RunContext context)
    {
        _counters = Counter.Subscribe(context, "SELECT counter_model.Counter FROM local.counters");
    }

    protected override void OnCycle(Cycle cycle)
    {
        if (!Done.IsSet && _counters.TryGet("myCounter", out var counter) && counter.Value >= 50)
        {
            Reached = counter.Value;
            Done.Set();
        }
    }
}
```

## What to keep

- **Put a time limit on every wait.** The component sets an event when it has seen what the test waits for, and the
  test waits on it with a time limit. `kernel.Stopped.Wait(patience)` limits the wait for the stop in the same way,
  which is why the test calls `Start` and not `Run`, whose wait has no limit. A test that sleeps for a fixed time
  wastes time on a fast machine and fails on a slow one.
- **Check the exit code.** A throw from a component's run (`OnRunStarting`, `RunAsync` before the kernel stops,
  `OnCycle`, an event handler, or `Update` of an object the component owns) stops the kernel with exit code 1, and
  the exception's text goes to the log. Assert that `Stopped` ended with 0: without that assert, such a failure does
  not fail the test. If the kernel has already stopped by itself, `RequestStop` does nothing, so the test can always
  call it. [Errors](errors.md) says what the other throws do.
- **Read the component's state after the stop.** The component's fields belong to its thread. Once `Stopped` has
  ended, that thread has finished and the test can read them. While the kernel runs, read them under a lock that the
  component takes too.
- **Dispose the kernel, except when it is stuck.** A kernel whose start threw must still be disposed, which is why
  the sample disposes in `finally`. Disposing a kernel that still runs waits for it to stop, with no limit. So when
  `Stopped.Wait` returns false, the sample does not dispose the kernel, and the failed assert reports the stuck
  kernel. The process still holds that kernel, so every later test in the same process fails to create one.
- **Run one kernel at a time.** A process can hold only one kernel at a time. Tests that each create one must not
  run in parallel.
- **Know that `Start` waits for every component to start.** If a component's `OnInit` never returns `Done`, `Start`
  never returns. The test's own time limits do not help, because the test is stuck inside `Start`.
- **Build the C++ side from the YAML file**, as the examples do. A test of a component that reads a C++ object builds
  that object in the configuration and links the model's package.
- **Make the native libraries findable** by the test process, as for any program. See
  [Where the native libraries are found](troubleshooting.md#where-the-native-libraries-are-found).

## The test project

A test project references the installed `Sen.dll` and the model's project, as a program does. See
[Your own model](your_own_model.md#the-programs-project). It also references the NUnit packages
`Microsoft.NET.Test.Sdk`, `NUnit` and `NUnit3TestAdapter`. Copy the YAML file beside the
test assembly:

```xml
<None Include="counters.yaml" CopyToOutputDirectory="PreserveNewest" />
```

Also put a time limit on the whole test run, because nothing inside a test limits `Kernel.Start`. `dotnet test
--blame-hang-timeout` sets one.
