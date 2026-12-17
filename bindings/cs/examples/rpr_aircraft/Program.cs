using System;
using System.Globalization;
using System.IO;
using System.Threading.Tasks;
using Rpr;
using Sen;
using Sen.Util;

namespace RprAircraft;

// Tutorial 6: reads an aircraft of the RPR FOM that a C++ program publishes in another process, and asks Sen.Util's
// dead reckoner where it will be. Start the C++ side first, with `sen run cpp_side.yaml`.
internal static class Program
{
    // --8<-- [start:main]
    private static int Main()
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "csharp_side.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        // The FOM only: the aircraft's own class, aircrafts.DummyAircraft, extends rpr.Aircraft, and a query for
        // rpr.Aircraft selects it without its package.
        config.Link<HlaFom.Package>();
        config.Add(new Watcher("watcher"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
    // --8<-- [end:main]
}

internal sealed class Watcher(string name)
    : Component(name, new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(50) })
{
    // A degree of latitude, in metres, near 40 degrees north.
    private const double MetresPerDegree = 111034.0;

    private Aircraft.Subscription _aircraft;

    protected override void OnRunStarting(RunContext context)
    {
        _aircraft = Aircraft.Subscribe(context, "SELECT rpr.Aircraft FROM examples.aircraft");
    }

    // --8<-- [start:body]
    protected override async Task RunAsync(RunContext context)
    {
        Aircraft aircraft;
        while (!_aircraft.TryGet("myAircraft", out aircraft))
        {
            await context.NextCycle();  // the aircraft arrives once ether has found the other process
        }
        // EntityType comes from rpr.BaseEntity, which rpr.Aircraft extends.
        var entityType = aircraft.EntityType;
        Console.WriteLine($"{Name}: found {aircraft.Name}, entity kind {entityType.EntityKind}, "
                          + $"domain {entityType.Domain}");

        // C++: sen::util::DeadReckoner over the same spatial property, which the C++ aircraft publishes. It reads the
        // property as it is built, so it answers in this cycle, at this cycle's time.
        var reckoner = SpatialReckoner.Of(_aircraft, aircraft.Id);
        var now = reckoner.GeodeticAt(context.Time);
        var later = reckoner.GeodeticAt(context.Time + TimeSpan.FromSeconds(2));
        // Whole degrees and kilometres: the aircraft has flown on since the C++ side started, and the reckoner's
        // straight line climbs off the curved earth, a few metres in the first half minute.
        var at = now.WorldLocation;
        Console.WriteLine(string.Create(
            CultureInfo.InvariantCulture,
            $"{Name}: now at {at.Latitude:F0} N, {at.Longitude:F0} E, {at.Altitude / 1000.0:F0} km"));

        var north = (later.WorldLocation.Latitude - at.Latitude) * MetresPerDegree;
        Console.WriteLine(string.Create(
            CultureInfo.InvariantCulture,
            $"{Name}: in 2 s the dead reckoner puts it {Math.Round(north / 10.0) * 10.0:F0} m further north"));
        Console.WriteLine($"{Name}: done");
        RequestStop(0);
    }
    // --8<-- [end:body]
}
