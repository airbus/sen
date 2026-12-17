using System;
using System.IO;
using System.Threading.Tasks;
using CounterModel;
using Sen;

namespace BuiltFromYaml;

// Tutorial 3: a C# class that a pipeline builds from YAML, as it builds a C++ one. counters.yaml names both, and a
// component prints the two counters as it would any others.
internal static class Program
{
    // --8<-- [start:main]
    private static int Main()
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "counters.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        // C++: SEN_EXPORT_CLASS(CounterImpl). The YAML names it counter_model.CounterImpl: the model's package and
        // this class's name. The pipeline calls the factory with the entry's name and static properties.
        config.Link<CounterModel.Package>()
              .Counter.Export<CounterImpl>((name, statics) => new CounterImpl(name, statics.Step));
        config.Add(new CounterPrinter("printer"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
    // --8<-- [end:main]
}

// C++: class CounterImpl: public counter_model::CounterBase, as counter_cpp writes it. The YAML's running and
// limit are its first values; its hooks run on the pipeline's thread.
// --8<-- [start:counter]
internal sealed class CounterImpl(string name, int step) : Counter.Base(name, step)
{
    // C++: void update(sen::kernel::RunApi& runApi) override
    protected override void Update(RunContext context)
    {
        if (!Running || Value >= Limit)
        {
            return;
        }
        var next = Math.Min(Value + Step, Limit);
        Value = next;
        if (next % 10 == 0)
        {
            ReachedTen(next);
        }
    }

    protected override void ResetImpl() => Value = 0;

    protected override bool LimitAcceptsSet(int limit) => limit >= Value;
}
// --8<-- [end:counter]

// Reads both counters, which look the same from here, and stops once both have stopped at their limit.
internal sealed class CounterPrinter(string name)
    : Component(name, new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(100) })
{
    private Counter.Subscription _counters;

    protected override void OnRunStarting(RunContext context)
    {
        _counters = Counter.Subscribe(context, "SELECT counter_model.Counter FROM local.counters");
    }

    // --8<-- [start:body]
    protected override async Task RunAsync(RunContext context)
    {
        Counter cpp;
        Counter csharp;
        while (!_counters.TryGet("cppCounter", out cpp) || !_counters.TryGet("csharpCounter", out csharp))
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: found {cpp.Name}, step {cpp.Step}");
        Console.WriteLine($"{Name}: found {csharp.Name}, step {csharp.Step}");
        while (cpp.Value < cpp.Limit || csharp.Value < csharp.Limit)
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: {cpp.Name} stopped at its limit, {cpp.Value}");
        Console.WriteLine($"{Name}: {csharp.Name} stopped at its limit, {csharp.Value}");
        RequestStop(0);
    }
    // --8<-- [end:body]
}
