using System;
using System.IO;
using System.Threading.Tasks;
using CalculatorModel;
using Sen;

namespace DeferredMethods;

// Tutorial 5: awaits the deferred fibonacci of a C++ calculator in another process, and publishes a C# calculator
// whose fibonacci is deferred too. Start the C++ side first, with `sen run cpp_side.yaml`.
internal static class Program
{
    private static int Main()
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "csharp_side.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        config.Link<CalculatorModel.Package>();
        config.Add(new CalculatorHost("host"));
        config.Add(new FibonacciAsker("client"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
}

// C++: class CalculatorImpl: public calculator_model::CalculatorBase. The model's codegen_settings.json makes
// fibonacci deferred, so its body returns a Task, and Sen answers the caller when the task ends.
// --8<-- [start:calculator]
internal sealed class TaskCalculator(string name) : Calculator.Base(name)
{
    protected override double AddImpl(double a, double b)
    {
        Current = a + b;
        return a + b;
    }

    protected override double DivideImpl(double a, double b)
    {
        if (b == 0.0)
        {
            DivisionByZero();
            throw new DivideByZeroException("division by zero");
        }
        Current = a / b;
        return a / b;
    }

    // C++: void fibonacciImpl(uint32_t n, std::promise<uint64_t>&& promise) override. The work runs on the thread
    // pool, and the component's cycles go on meanwhile.
    protected override Task<ulong> FibonacciImpl(uint n) => Task.Run(() => Compute(n));

    private static ulong Compute(uint n)
    {
        ulong previous = 0, current = 1;
        for (uint i = 0; i < n; i++)
        {
            (previous, current) = (current, previous + current);
        }
        return previous;
    }
}
// --8<-- [end:calculator]

// Publishes the C# calculator on the bus the C++ one is on.
// --8<-- [start:host]
internal sealed class CalculatorHost(string name)
    : Component(name, new ComponentOptions { Group = 3, CycleTime = TimeSpan.FromMilliseconds(50) })
{
    private Source _bus;
    private TaskCalculator _calculator;

    protected override void OnRunStarting(RunContext context)
    {
        _calculator = new TaskCalculator("csharpCalc");
        _bus = context.Source("examples.calculators");
        _bus.Add(_calculator);
    }
}
// --8<-- [end:host]

// Calls fibonacci on both calculators. The call reads the same whichever language answers it.
internal sealed class FibonacciAsker(string name)
    : Component(name, new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(50) })
{
    private const uint N = 50;

    private static readonly Deadline Patience = Deadline.Of(TimeSpan.FromSeconds(5));

    private Calculator.Subscription _calculators;

    protected override void OnRunStarting(RunContext context)
    {
        _calculators = Calculator.Subscribe(context, "SELECT calculator_model.Calculator FROM examples.calculators");
    }

    // A throw from the body, such as a call whose deadline passed, fails the component and stops the kernel with
    // exit code 1.
    protected override async Task RunAsync(RunContext context)
    {
        Calculator cpp;
        Calculator csharp;
        while (!_calculators.TryGet("calc", out cpp) || !_calculators.TryGet("csharpCalc", out csharp))
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: found {cpp.Name} and {csharp.Name}");
        await AskAsync(cpp, csharp);
        Console.WriteLine($"{Name}: done");
        RequestStop(0);
    }

    // Both calls are in flight at once: a deferred method holds neither the caller's thread nor its owner's.
    // --8<-- [start:ask]
    private async Task AskAsync(Calculator cpp, Calculator csharp)
    {
        var fromCpp = cpp.FibonacciAsync(N, Patience);
        var fromCsharp = csharp.FibonacciAsync(N, Patience);
        var answers = await Task.WhenAll(fromCpp, fromCsharp);
        Console.WriteLine($"{Name}: {cpp.Name}.fibonacci({N}) = {answers[0]}");
        Console.WriteLine($"{Name}: {csharp.Name}.fibonacci({N}) = {answers[1]}");
    }
    // --8<-- [end:ask]
}
