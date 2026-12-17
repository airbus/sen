using System;
using Heating;
using Sen;

// A thermostat of the model in heating.stl, which other processes find over ether.
const string Yaml = """
    load:
      - name: ether
        group: 10
    """;

using var config = KernelConfig.FromYamlString(Yaml);
config.Link<Heating.Package>();
config.Add(new Owner());
using var kernel = Kernel.Create(config);
return kernel.Run();

internal sealed class Owner()
    : Component("owner", new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(500) })
{
    private Source _bus;
    private ThermostatImpl _livingRoom;

    protected override void OnRunStarting(RunContext context)
    {
        _livingRoom = new ThermostatImpl("livingRoom");
        _bus = context.Source("examples.heating");
        _bus.Add(_livingRoom);
        Console.WriteLine($"{_livingRoom.Name} is on examples.heating. Press Ctrl+C to stop.");
    }
}

internal sealed class ThermostatImpl : Thermostat.Base
{
    public ThermostatImpl(string name)
        : base(name)
    {
        Temperature = 20;
        Target = 20;
    }

    protected override float SetTargetImpl(float target)
    {
        Target = target;
        return target - Temperature;
    }

    protected override void Update(RunContext context)
    {
        var gap = Target - Temperature;
        if (gap == 0)
        {
            return;
        }
        if (Math.Abs(gap) > 0.5f)
        {
            Temperature += Math.Sign(gap) * 0.5f;
            return;
        }
        Temperature = Target;
        TargetReached(Temperature);
        Console.WriteLine($"{Name} reached {Temperature}");
    }
}
