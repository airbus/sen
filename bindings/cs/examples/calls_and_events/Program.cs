using System;
using System.IO;
using System.Threading.Tasks;
using CalculatorModel;
using Sen;

namespace CallsAndEvents;

// Tutorial 2: calls a C++ calculator in another process, listens to its event, and tells a call that answered from
// one that failed. Start the C++ side first, with `sen run cpp_side.yaml`.
internal static class Program
{
    private static int Main()
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "csharp_side.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        config.Link<CalculatorModel.Package>();
        config.Add(new CalculatorUser("client"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
}

// --8<-- [start:component]
internal sealed class CalculatorUser(string name)
    : Component(name, new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(50) })
{
    // A call to another process with no deadline would wait for its answer without a bound.
    private static readonly Deadline Patience = Deadline.Of(TimeSpan.FromSeconds(5));

    private Calculator.Subscription _calculators;
    private IDisposable _divisionByZero;
    private int _events;
    // --8<-- [end:component]

    // --8<-- [start:subscribe]
    protected override void OnRunStarting(RunContext context)
    {
        _calculators = Calculator.Subscribe(context, "SELECT calculator_model.Calculator FROM examples.calculators");
    }
    // --8<-- [end:subscribe]

    // The awaits live in the body, which Sen starts after OnRunStarting. A throw from it fails the component and
    // stops the kernel with exit code 1.
    // --8<-- [start:body]
    protected override async Task RunAsync(RunContext context)
    {
        Calculator calculator;
        while (!_calculators.TryGet("calc", out calculator))
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: found {calculator.Name}");
        // The handler runs on this component's thread, at the cycle the event arrives in.
        _divisionByZero = calculator.OnDivisionByZero(_ =>
        {
            _events++;
            Console.WriteLine($"{Name}: the calculator raised divisionByZero");
        });
        await UseAsync(calculator);
        // The event and the call's answer travel separately, so the event can arrive after the answer.
        while (_events == 0)
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: done");
        RequestStop(0);
    }
    // --8<-- [end:body]

    // --8<-- [start:ended]
    protected override void OnRunEnded()
    {
        // Ends the deliveries; a registration still held when the run ends goes with it.
        _divisionByZero?.Dispose();
    }
    // --8<-- [end:ended]

    // A call returns a Task: the await resumes on this component's thread with the answer, or throws when the call
    // did not answer.
    // --8<-- [start:use]
    private async Task UseAsync(Calculator calculator)
    {
        var sum = await calculator.AddAsync(3.0, 4.0, Patience);
        Console.WriteLine($"{Name}: add(3, 4) = {sum}");

        try
        {
            await calculator.DivideAsync(1.0, 0.0, Patience);
        }
        catch (CallFailedException failed)
        {
            // The C++ body threw: the reason says so, and the message is its exception's text.
            Console.WriteLine($"{Name}: divide(1, 0) failed: {failed.Reason}, {failed.Message}");
        }
    }
    // --8<-- [end:use]
}
