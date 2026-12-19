using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.AspNetCore.Builder;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using CounterModel;
using Sen;

namespace CounterService;

// Tutorial 8: a .NET web application that hosts Sen's kernel as a background service. A C# component reads the
// counter a C++ program publishes in another process, and GET /counters answers what it read. Start the C++ side
// first, with `sen run cpp_side.yaml`.
internal static class Program
{
    // --8<-- [start:main]
    private static int Main(string[] args)
    {
        var builder = WebApplication.CreateBuilder(args);
        builder.Services.AddSingleton<CounterBoard>();
        builder.Services.AddHostedService<SenService>();
        var app = builder.Build();

        app.MapGet("/counters", (CounterBoard board) => board.Latest);
        app.Run();
        return Environment.ExitCode;
    }
    // --8<-- [end:main]
}

// What the web side reads: plain values, copied on the component's thread.
// --8<-- [start:reading]
public sealed record CounterReading(string Name, int Value);
// --8<-- [end:reading]

// The hand-over between the component's thread and the web's: one array, replaced whole and never changed.
// --8<-- [start:board]
public sealed class CounterBoard
{
    private CounterReading[] _latest = [];

    public CounterReading[] Latest => Volatile.Read(ref _latest);

    internal void Publish(CounterReading[] readings) => Volatile.Write(ref _latest, readings);
}
// --8<-- [end:board]

// The kernel as a hosted service: it starts with the host, and the host's stop asks it to stop.
// --8<-- [start:service]
internal sealed class SenService(CounterBoard board, IHostApplicationLifetime lifetime) : BackgroundService
{
    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        // The host's own start waits for everything before the first await, and the kernel's start takes time.
        await Task.Yield();

        var yaml = Path.Combine(AppContext.BaseDirectory, "csharp_side.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        config.Link<CounterModel.Package>();
        config.Add(new CounterWatcher("watcher", board));
        using var kernel = Kernel.Create(config);
        kernel.Start();
        Console.WriteLine("service: the kernel started");
        int exitCode;
        using (stoppingToken.Register(() =>
        {
            Console.WriteLine("service: the host is stopping, so the kernel is asked to stop");
            kernel.RequestStop(0);
        }))
        {
            // Stopped is a Task, so the wait holds no thread.
            exitCode = await kernel.Stopped;
        }
        Console.WriteLine($"service: the kernel stopped with {exitCode}");

        // A kernel that stopped by itself, a component having failed, ends the application too.
        if (exitCode != 0)
        {
            Environment.ExitCode = exitCode;
            lifetime.StopApplication();
        }
    }
}
// --8<-- [end:service]

// Copies what it reads into plain values each cycle and hands them to the board.
// --8<-- [start:watcher]
internal sealed class CounterWatcher(string name, CounterBoard board)
    : Component(name, new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(100) })
{
    private Counter.Subscription _counters;

    protected override void OnRunStarting(RunContext context)
    {
        _counters = Counter.Subscribe(context, "SELECT counter_model.Counter FROM examples.counters");
    }

    protected override void OnCycle(Cycle cycle)
    {
        var readings = new CounterReading[_counters.Count];
        for (var i = 0; i < readings.Length; i++)
        {
            var counter = _counters.Objects[i];
            readings[i] = new CounterReading(counter.Name, counter.Value);
        }
        board.Publish(readings);
    }
}
// --8<-- [end:watcher]
