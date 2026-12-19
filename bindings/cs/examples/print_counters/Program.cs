// --8<-- [start:usings]
using System;
using System.Collections.Generic;
using System.IO;
using CounterModel;
using Sen;
// --8<-- [end:usings]

namespace PrintCounters;

// Tutorial 1: prints the counters a C++ program publishes in another process. Start that side first, with
// `sen run cpp_side.yaml`; ether carries the counters between the two.
internal static class Program
{
    // --8<-- [start:main]
    private static int Main()
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "csharp_side.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        // The model's types reach the kernel before it starts; a class it lacks is refused.
        config.Link<CounterModel.Package>();
        config.Add(new CounterPrinter("printer"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
    // --8<-- [end:main]
}

// Reads the counters every cycle: prints each one as it is found and its values as they change, and stops once it
// has printed five values of each.
// --8<-- [start:component]
internal sealed class CounterPrinter(string name)
    : Component(name, new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(100) })
{
    private const int ValuesToPrint = 5;

    private readonly Dictionary<string, int> _last = new();
    private readonly Dictionary<string, int> _printed = new();
    private Counter.Subscription _counters;
    private bool _stopping;
    // --8<-- [end:component]

    // --8<-- [start:subscribe]
    protected override void OnRunStarting(RunContext context)
    {
        _counters = Counter.Subscribe(context, "SELECT counter_model.Counter FROM examples.counters");
    }
    // --8<-- [end:subscribe]

    // --8<-- [start:cycle]
    protected override void OnCycle(Cycle cycle)
    {
        if (_stopping || !_counters.TryGet("fast", out var fast) || !_counters.TryGet("slow", out var slow))
        {
            return;  // the counters arrive once ether has found the other process
        }
        if (_last.Count == 0)
        {
            Console.WriteLine($"{Name}: found fast, step {fast.Step}");
            Console.WriteLine($"{Name}: found slow, step {slow.Step}");
        }
        Print(fast);
        Print(slow);
        if (_printed["fast"] >= ValuesToPrint && _printed["slow"] >= ValuesToPrint)
        {
            Console.WriteLine($"{Name}: printed {ValuesToPrint} values of each counter");
            _stopping = true;
            RequestStop(0);
        }
    }
    // --8<-- [end:cycle]

    // --8<-- [start:print]
    private void Print(Counter counter)
    {
        if (_last.TryGetValue(counter.Name, out var last) && last == counter.Value)
        {
            return;
        }
        _last[counter.Name] = counter.Value;
        var printed = _printed.GetValueOrDefault(counter.Name);
        if (printed < ValuesToPrint)
        {
            Console.WriteLine($"{Name}: {counter.Name} = {counter.Value}");
        }
        _printed[counter.Name] = printed + 1;
    }
    // --8<-- [end:print]
}
