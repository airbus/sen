using System;
using System.Threading.Tasks;
using CounterModel;
using Sen;

// The first C# program: a C++ counter and a C# component that prints it, in one process.
const string Yaml = """
    build:
      - name: counters
        freqHz: 10
        group: 3
        imports: [counter_cpp]
        objects:
          - class: counter_cpp.CounterImpl
            name: ticks
            bus: local.counters
            step: 2
            running: true
            limit: 20
    """;

using var config = KernelConfig.FromYamlString(Yaml);
config.Link<CounterModel.Package>();
config.Add(new Printer());
using var kernel = Kernel.Create(config);
return kernel.Run();

internal sealed class Printer()
    : Component("printer", new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(100) })
{
    protected override async Task RunAsync(RunContext context)
    {
        var counters = Counter.Subscribe(context, "SELECT counter_model.Counter FROM local.counters");
        Counter ticks;
        while (!counters.TryGet("ticks", out ticks))
        {
            await context.NextCycle();
        }
        while (ticks.Value < ticks.Limit)
        {
            Console.WriteLine($"{ticks.Name} = {ticks.Value}");
            await context.Delay(TimeSpan.FromMilliseconds(300));
        }
        Console.WriteLine($"{ticks.Name} stopped at its limit, {ticks.Value}");
        context.RequestStop();
    }
}
