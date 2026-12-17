using System;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Sen;

namespace WeatherClient;

// The kernel builds the C++ weather server of Sen's request and response servers from the YAML file. A C#
// component asks it for the weather at a place, first as a plain answer and then as an object the server publishes.
internal static class Program
{
    private static int Main()
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "weather.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        config.Link<WeatherServer.Package>();
        config.Link<HlaFom.Package>();
        config.Add(new WeatherWatcher("watcher"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
}

internal sealed class WeatherWatcher(string name)
    : Component(name, new ComponentOptions { Group = 5, CycleTime = TimeSpan.FromMilliseconds(50) })
{
    // Long enough for a machine under load; a server that never answers still ends the program.
    private static readonly Deadline Patience = Deadline.Of(TimeSpan.FromSeconds(10));

    // Madrid, as a NETN geodetic location in degrees.
    private static readonly Netn.GeoReferenceVariant Madrid =
        Netn.GeoReferenceVariant.FromGeodeticLocation(new Netn.GeodeticLocation(40.42, -3.70));

    private WeatherServer.WeatherServer.Subscription _servers;
    private Netn.Weather.Subscription _weathers;

    protected override void OnRunStarting(RunContext context)
    {
        // C++: api.selectAllFrom<WeatherServerInterface>("my.tutorial"), and the same for the objects it publishes.
        _servers = WeatherServer.WeatherServer.Subscribe(context,
                                                         "SELECT weather_server.WeatherServer FROM my.tutorial");
        _weathers = Netn.Weather.Subscribe(context, "SELECT netn.Weather FROM my.tutorial");
    }

    // A throw from the body, such as a call whose deadline passed, fails the component and stops the kernel with
    // exit code 1.
    protected override async Task RunAsync(RunContext context)
    {
        WeatherServer.WeatherServer server;
        while (!_servers.TryGet("weatherServer", out server))
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: found {server.Name}");
        var named = await AskAsync(server);

        // The object the second answer names reaches this subscription a few cycles after the answer.
        for (var cycles = 0; cycles < 200; cycles++)  // ten seconds of 50 ms cycles, a call's patience
        {
            foreach (var weather in _weathers.Objects)
            {
                if (weather.UniqueId.ToArray().SequenceEqual(named.ToArray()))
                {
                    Console.WriteLine($"{Name}: found {weather.Name}, the object the answer named");
                    RequestStop(0);
                    return;
                }
            }
            await context.NextCycle();
        }
        throw new TimeoutException("the object the answer named never arrived");
    }

    // C++: server->reqWeather(ref, asObject, {this, callback}), whose answer is a NETN WeatherCondition.
    private async Task<Netn.UUID> AskAsync(WeatherServer.WeatherServer server)
    {
        var now = await server.ReqWeatherAsync(Madrid, false, Patience);
        Console.WriteLine($"{Name}: the weather at 40.42 N 3.70 W is {Describe(now)}");

        // Asked as an object, the server also publishes an object for the place, and the answer carries its id.
        var watched = await server.ReqWeatherAsync(Madrid, true, Patience);
        if (!watched.EnvironmentObjectId.HasValue)
        {
            throw new InvalidOperationException("the answer named no object");
        }
        Console.WriteLine($"{Name}: asked again as an object, the answer names one");
        return watched.EnvironmentObjectId.Value;
    }

    // The C++ server answers random values, within the ranges a real one would answer.
    private static string Describe(Netn.WeatherCondition weather)
    {
        var temperature = weather.Temperature.HasValue
            ? string.Create(CultureInfo.InvariantCulture, $"{weather.Temperature.Value.Value:F1} C")
            : "no temperature";
        return string.Create(CultureInfo.InvariantCulture, $"{temperature}, humidity {weather.Humidity.Value:F0} %");
    }
}
