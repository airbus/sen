using System;
using System.IO;
using System.Threading.Tasks;
using CounterModel;
using Sen;

namespace AskTheOwner;

// Tutorial 4: asks the owner of a C++ counter, in another process, to change two of its properties. The owner may
// refuse, and a refusal is an answer, not an exception. Start the C++ side first, with `sen run cpp_side.yaml`.
internal static class Program
{
    private static int Main()
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "csharp_side.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        config.Link<CounterModel.Package>();
        config.Add(new CounterAsker("asker"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
}

internal sealed class CounterAsker(string name)
    : Component(name, new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(100) })
{
    private static readonly Deadline Patience = Deadline.Of(TimeSpan.FromSeconds(5));

    private Counter.Subscription _counters;

    protected override void OnRunStarting(RunContext context)
    {
        _counters = Counter.Subscribe(context, "SELECT counter_model.Counter FROM examples.counters");
    }

    // The body, which Sen starts after OnRunStarting. A throw from it fails the component and stops the kernel
    // with exit code 1.
    // --8<-- [start:body]
    protected override async Task RunAsync(RunContext context)
    {
        Counter counter;
        while (!_counters.TryGet("counter1", out counter))
        {
            await context.NextCycle();
        }
        await AskAsync(context, counter);
        Console.WriteLine($"{Name}: done");
        RequestStop(0);
    }
    // --8<-- [end:body]

    // A writable property is changed by asking its owner, which answers with a RequestOutcome. The new value
    // arrives with the owner's next commit, like any other change.
    // --8<-- [start:ask]
    private async Task AskAsync(RunContext context, Counter counter)
    {
        var stop = await counter.SetNextRunningAsync(false, Patience);
        Console.WriteLine($"{Name}: running = false: {stop}");
        while (counter.Running)
        {
            await context.NextCycle();
        }
        var stoppedAt = counter.Value;
        await context.Delay(TimeSpan.FromMilliseconds(500));
        var after = counter.Value == stoppedAt ? "the counter has stopped" : "the counter still runs";
        Console.WriteLine($"{Name}: {after}");

        // The owner's check refuses a limit below the current value.
        var low = await counter.SetNextLimitAsync(0, Patience);
        Console.WriteLine($"{Name}: limit = 0: {low}");

        var high = await counter.SetNextLimitAsync(stoppedAt + 100, Patience);
        Console.WriteLine($"{Name}: limit = value + 100: {high}");
    }
    // --8<-- [end:ask]
}
