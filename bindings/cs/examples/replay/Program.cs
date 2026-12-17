using System;
using System.IO;
using System.Threading.Tasks;
using Rpr;
using Sen;
using Sen.Components.Replayer;
using Sen.Util;

namespace ReplayReader;

// Replays a recording with Sen's replayer, and reads the replayed aircraft as it would read a live one. Make the
// recording first, with `sen run record.yaml`: the program opens airspace_recording in the directory it runs in, or
// the recording its first argument names.
internal static class Program
{
    private static int Main(string[] args)
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "replay.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        // The replayer, loaded as a component, gives the kernel its classes only with its objects. Linking its model
        // gives them before the kernel starts, so a subscription can name them.
        config.Link<ReplayerModel.Package>();
        // The replayed aircraft are read as rpr.Aircraft, a class of the FOM.
        config.Link<HlaFom.Package>();
        config.Add(new Reader(args.Length > 0 ? args[0] : "airspace_recording"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
}

// Drives the replayer through its classes, and reads what the replay publishes.
internal sealed class Reader(string recording)
    : Component("reader", new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(100) })
{
    private static readonly Deadline Patience = Deadline.Of(TimeSpan.FromSeconds(5));

    private Replayer.Subscription _replayers;
    private Replay.Subscription _replays;
    private Aircraft.Subscription _aircraft;

    protected override void OnRunStarting(RunContext context)
    {
        // The replayer's own objects are on local.replay; a replayed object is on the bus it was recorded on.
        _replayers = Replayer.Subscribe(context, "SELECT sen.components.replayer.Replayer FROM local.replay");
        _replays = Replay.Subscribe(context, "SELECT sen.components.replayer.Replay FROM local.replay");
        _aircraft = Aircraft.Subscribe(context, "SELECT rpr.Aircraft FROM examples.airspace");
    }

    protected override async Task RunAsync(RunContext context)
    {
        Replayer replayer;
        while (!_replayers.TryGet("replayer", out replayer))
        {
            await context.NextCycle();
        }

        // open publishes a Replay object of the name given, stopped at the start of the recording.
        await replayer.OpenAsync("airspace", recording, Patience);
        Replay replay;
        while (!_replays.TryGet("airspace", out replay))
        {
            await context.NextCycle();
        }
        var info = replay.ArchiveInfo;
        Console.WriteLine($"{Name}: opened {replay.ArchivePath}, objects recorded: {info.ObjectCount}");

        await replay.PlayAsync(Patience);
        Console.WriteLine($"{Name}: playing");
        var aircraft = await Find(context, "myAircraft");
        var reckoner = SpatialReckoner.Of(_aircraft, aircraft.Id);
        var velocity = reckoner.GeodeticAt(context.Time).VelocityVector;
        var type = aircraft.EntityType;
        Console.WriteLine($"{Name}: {aircraft.Name} is replayed: kind {type.EntityKind}, domain {type.Domain}, "
                          + $"on heading {Heading(velocity)} at {Speed(velocity)} m/s");

        // At the end of the recording the replay pauses.
        while (replay.Status != ReplayStatus.Paused)
        {
            await context.NextCycle();
        }
        var atTheEnd = reckoner.GeodeticAt(context.Time).WorldLocation;
        Console.WriteLine($"{Name}: the recording has ended, and the replay paused");

        // seek goes to the keyframe at or before the time and replays from there to it. The keyframe publishes again
        // an object that had left by the end, as a new object, so the aircraft is looked up again.
        var halfWay = info.FirstTime + new Duration((info.LastTime - info.FirstTime).Nanoseconds / 2);
        await replay.SeekAsync(halfWay, Patience);
        while (replay.PlaybackTime != halfWay)
        {
            await context.NextCycle();
        }
        await context.NextCycle();
        aircraft = await Find(context, "myAircraft");
        var atHalfWay = SpatialReckoner.Of(_aircraft, aircraft.Id).GeodeticAt(context.Time).WorldLocation;
        var where = atHalfWay.Latitude < atTheEnd.Latitude ? "further south" : "no further south";
        Console.WriteLine($"{Name}: half-way through the recording, {aircraft.Name} is {where}");

        // stop removes the replayed objects, and goes back to the start.
        await replay.StopAsync(Patience);
        while (_aircraft.TryGet("myAircraft", out _))
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: stopped, and myAircraft has left the bus");

        await replayer.CloseAsync("airspace", Patience);
        Console.WriteLine($"{Name}: done");
        RequestStop(0);
    }

    private async Task<Aircraft> Find(RunContext context, string name)
    {
        Aircraft found;
        while (!_aircraft.TryGet(name, out found))
        {
            await context.NextCycle();
        }
        return found;
    }

    // Degrees clockwise from north, of a velocity in north, east and down.
    private static long Heading(Velocity velocity) =>
        ((long)Math.Round(Math.Atan2(velocity.Y, velocity.X) * 180.0 / Math.PI) + 360) % 360;

    private static long Speed(Velocity velocity) =>
        (long)Math.Round(Math.Sqrt(velocity.X * velocity.X + velocity.Y * velocity.Y + velocity.Z * velocity.Z));
}
