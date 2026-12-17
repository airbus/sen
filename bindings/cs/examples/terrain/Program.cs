using System;
using System.Globalization;
using System.IO;
using System.Threading.Tasks;
using Sen;

namespace TerrainInCSharp;

// The terrain server of Sen's request and response servers, written in C#. The kernel builds the C++ terrain
// client from the YAML file; it finds this server on the bus and calls it, as it would call the C++ one.
internal static class Program
{
    private static int Main()
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "terrain.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        config.Link<TerrainServer.Package>();
        config.Link<HlaFom.Package>();
        config.Add(new TerrainComponent("terrain"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
}

// C++: class TerrainServerImpl: public TerrainServerBase, in examples/packages/terrain_server. This one answers
// for a flat terrain 100 m high, where the C++ one answers random values.
internal sealed class FlatTerrainServer(string name, string targetBus)
    : TerrainServer.TerrainServer.Base(name, targetBus)
{
    private const double TerrainHeight = 100.0;

    internal int Answered { get; private set; }

    // A reference that is a geodetic location has no altitude, so the point is taken to be on the ground.
    protected override TerrainServer.HatHot RequestHatHotImpl(Netn.GeoReferenceVariant reference, bool asObject)
    {
        // NETN has a type named Path, as System.IO does, so its types are named with their namespace here.
        var at = reference.Kind == Netn.GeoReferenceVariant.Kinds.GeodeticLocation
                     ? reference.GeodeticLocation
                     : default;
        Answered++;
        Console.WriteLine($"{Name}: heights asked for {Text(at.Latitude.Value)} N, {Text(at.Longitude.Value)} E; "
                          + $"the terrain is {Text(TerrainHeight)} m high there");
        return new TerrainServer.HatHot(new Netn.GeodeticPoint(at.Latitude, at.Longitude, TerrainHeight), 0.0,
                                        TerrainHeight, new TerrainServer.AzimElev(0.0F, 90.0F), 0U);
    }

    // The caller's call fails with BodyThrew and this text; the component goes on.
    protected override TerrainServer.LoS RequestLosImpl(Netn.GeoReferenceVariant reference, TerrainServer.Range range,
                                                        bool noClouds, bool asObject) =>
        throw new NotSupportedException("this terrain server answers heights only");

    // Numbers as they print in every culture.
    private static string Text(double value) => value.ToString("F1", CultureInfo.InvariantCulture);
}

// Publishes the server, as the YAML's objects list does for the C++ one, and stops after three answers.
internal sealed class TerrainComponent(string name)
    : Component(name, new ComponentOptions { Group = 3, CycleTime = TimeSpan.FromMilliseconds(100) })
{
    private const int Enough = 3;

    private Source _bus;
    private FlatTerrainServer _server;

    protected override void OnRunStarting(RunContext context)
    {
        _bus = context.Source("my.tutorial");
        _server = new FlatTerrainServer("terrainServer", "my.tutorial");
        _bus.Add(_server);
        Console.WriteLine($"{Name}: published {_server.Name} on my.tutorial");
    }

    // The server's bodies run on this component's thread, so its count needs no lock.
    protected override async Task RunAsync(RunContext context)
    {
        while (_server.Answered < Enough)
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: answered {Enough} requests, done");
        RequestStop(0);
    }
}
