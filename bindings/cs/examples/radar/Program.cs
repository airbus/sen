using System;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using Aircrafts;
using Rpr;
using Sen;
using Sen.Util;
using Sensors;

namespace CoastRadar;

// A radar in C#, which tracks every aircraft on its bus, and an aircraft in C#, the class of Sen's aircraft example
// implemented as DummyAircraftImpl implements it in C++. An operator steers the C# aircraft into the radar's range and
// out again. Start the C++ side first, with `sen run cpp_side.yaml`.
internal static class Program
{
    private static int Main()
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "csharp_side.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        // csharp_side.yaml builds both objects: aircrafts.CSharpAircraft and sensors.RadarImpl.
        config.Link<Aircrafts.Package>()
              .DummyAircraft.Export<CSharpAircraft>((name, statics) => new CSharpAircraft(name, statics));
        config.Link<Sensors.Package>()
              .Radar.Export<RadarImpl>((name, statics) => new RadarImpl(name, statics));
        // The radar reads rpr.Aircraft, a class of the FOM.
        config.Link<HlaFom.Package>();
        config.Add(new Operator("operator"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
}

// C++: class DummyAircraftImpl: public DummyAircraftBase<>, in Sen's aircrafts package. The same STL class,
// aircrafts.DummyAircraft, implemented in C#. entityType, entityIdentifier and alternateEntityType are its static
// properties, from rpr.BaseEntity.
internal sealed class CSharpAircraft(string name, DummyAircraft.Statics statics)
    : DummyAircraft.Base(name, statics.EntityType, statics.EntityIdentifier, statics.AlternateEntityType)
{
    // C++: DeadReckonerBase extrapolates with drRvw.
    private const SpatialAlgorithm Algorithm = SpatialAlgorithm.DrRVW;

    private SpatialPublisher _publisher;
    private Situation _situation;
    private NedSpeedStruct _applied;
    private bool _started;

    // C++: void registered(sen::kernel::RegistrationApi& api) override
    protected override void Registered(RunContext context)
    {
        // C++: SettableDeadReckoner, which publishes the spatial property.
        _publisher = new SpatialPublisher(this, new DrThreshold(0.0, 0.0f, ReferenceSystem.World));
    }

    // C++: void update(sen::kernel::RunApi& runApi) override
    protected override void Update(RunContext context)
    {
        var currentTime = context.Time;
        var speed = Speed;

        // seed the dead reckoning on the first update
        if (!_started)
        {
            _started = true;
            _applied = speed;

            // C++ starts its aircraft at 40 N, 0 E. This one starts east of the radar, lower.
            var initialSituation = new GeodeticSituation
            {
                TimeStamp = currentTime,
                WorldLocation = new GeodeticWorldLocation(40.2, 0.58, 5000.0),
                VelocityVector = ToVelocity(speed),
            };
            UpdateGeodeticSituation(initialSituation);
        }
        // C++ watches its own property with onSpeedChanged. Here the update compares it with the speed it applied.
        else if (!SameSpeed(speed, _applied))
        {
            _applied = speed;

            var situation = GeodeticSituationAt(currentTime);
            situation.VelocityVector = ToVelocity(speed);
            UpdateGeodeticSituation(situation);
        }

        // move the entity at the specified speed, and publish its spatial
        _publisher.SetSpatial(GeodeticSituationAt(currentTime));
    }

    // C++: _deadReckoner.updateGeodeticSituation(situation), which keeps it in the earth-centred frame.
    private void UpdateGeodeticSituation(in GeodeticSituation value) =>
        _situation = Reckon.ToSituation(value, ReferenceSystem.World);

    // C++: _deadReckoner.geodeticSituation(time), the kept situation extrapolated to the time.
    private GeodeticSituation GeodeticSituationAt(TimeStamp time) =>
        Reckon.ToGeodeticSituation(Algorithm, Reckon.Extrapolate(Algorithm, _situation, time));

    // North, east and down, as the geodetic situation takes its velocity.
    private static Velocity ToVelocity(NedSpeedStruct speed) =>
        new((float)speed.North.Value, (float)speed.East.Value, (float)speed.Down.Value);

    private static bool SameSpeed(NedSpeedStruct a, NedSpeedStruct b) =>
        a.North.Value == b.North.Value && a.East.Value == b.East.Value && a.Down.Value == b.Down.Value;
}

// The radar of sensors.stl. It reads aircraft through rpr.Aircraft, so it sees every class that extends it, from
// any process and any language: the C++ aircraft and the C# one.
internal sealed class RadarImpl(string name, Radar.Statics statics)
    : Radar.Base(name, statics.Site, statics.Range, statics.Airspace)
{
    private readonly Dictionary<ObjectId, SpatialReckoner> _reckoners = new();
    private readonly List<Track> _tracks = [];
    private HashSet<string> _inRange = [];
    private HashSet<string> _wasInRange = [];
    private Aircraft.Subscription _aircraft;
    private Location _site;

    protected override void Registered(RunContext context)
    {
        _aircraft = Aircraft.Subscribe(context, $"SELECT rpr.Aircraft FROM {Airspace}");
        // Where the radar stands, in the earth-centred frame the aircraft's spatial uses.
        var site = new GeodeticSituation
        {
            WorldLocation = new GeodeticWorldLocation(Site.Latitude.Value, Site.Longitude.Value, Site.Altitude.Value),
        };
        _site = Reckon.ToSituation(site, ReferenceSystem.World).WorldLocation;
    }

    protected override void Unregistered(RunContext context) => _aircraft.Dispose();

    // Looks once each cycle, with each aircraft's dead reckoner, at this cycle's time.
    protected override void Update(RunContext context)
    {
        foreach (var gone in _aircraft.Removed)
        {
            _reckoners.Remove(gone);
        }

        _tracks.Clear();
        (_wasInRange, _inRange) = (_inRange, _wasInRange);
        _inRange.Clear();
        foreach (var aircraft in _aircraft.Objects)
        {
            var reckoner = ReckonerOf(aircraft.Id);
            var (range, bearing) = RangeAndBearing(reckoner.At(context.Time).WorldLocation);
            if (range > Range.Value)
            {
                continue;
            }
            var altitude = reckoner.GeodeticAt(context.Time).WorldLocation.Altitude;
            _tracks.Add(new Track(aircraft.Name, range, bearing, altitude));
            _inRange.Add(aircraft.Name);
            if (!_wasInRange.Contains(aircraft.Name))
            {
                ContactGained(aircraft.Name, range, bearing);
            }
        }
        // An aircraft no longer in range, or no longer on the bus.
        foreach (var name in _wasInRange)
        {
            if (!_inRange.Contains(name))
            {
                ContactLost(name);
            }
        }

        _tracks.Sort((a, b) => a.Range.Value.CompareTo(b.Range.Value));
        Tracks = new Tracks(_tracks.ToArray());
    }

    // One dead reckoner per aircraft, kept until the aircraft leaves the bus.
    private SpatialReckoner ReckonerOf(ObjectId id)
    {
        if (!_reckoners.TryGetValue(id, out var reckoner))
        {
            reckoner = SpatialReckoner.Of(_aircraft, id);
            _reckoners.Add(id, reckoner);
        }
        return reckoner;
    }

    // The range in metres and the bearing in degrees, clockwise from north, of an earth-centred location as seen from
    // the site: the difference turned into the site's east and north.
    private (double Range, double Bearing) RangeAndBearing(Location at)
    {
        var (dx, dy, dz) = (at.X - _site.X, at.Y - _site.Y, at.Z - _site.Z);
        var latitude = Site.Latitude.Value * Math.PI / 180.0;
        var longitude = Site.Longitude.Value * Math.PI / 180.0;
        var east = -Math.Sin(longitude) * dx + Math.Cos(longitude) * dy;
        var north = -Math.Sin(latitude) * Math.Cos(longitude) * dx - Math.Sin(latitude) * Math.Sin(longitude) * dy
                    + Math.Cos(latitude) * dz;
        var bearing = Math.Atan2(east, north) * 180.0 / Math.PI;
        return (Math.Sqrt(dx * dx + dy * dy + dz * dz), bearing < 0.0 ? bearing + 360.0 : bearing);
    }
}

// Watches the radar, and steers the C# aircraft into its range and out again.
internal sealed class Operator(string name)
    : Component(name, new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(100) })
{
    private static readonly Deadline Patience = Deadline.Of(TimeSpan.FromSeconds(5));

    // Level flight at 250 m/s, west and then east.
    private static readonly NedSpeedStruct West = new(0.0, -250.0, 0.0);
    private static readonly NedSpeedStruct East = new(0.0, 250.0, 0.0);

    private Radar.Subscription _radars;
    private DummyAircraft.Subscription _aircraft;
    private bool _gained;
    private bool _lost;

    protected override void OnRunStarting(RunContext context)
    {
        _radars = Radar.Subscribe(context, "SELECT sensors.Radar FROM examples.airspace");
        _aircraft = DummyAircraft.Subscribe(context, "SELECT aircrafts.DummyAircraft FROM examples.airspace");
    }

    protected override async Task RunAsync(RunContext context)
    {
        Radar radar;
        DummyAircraft csharp;
        // myAircraft is the C++ one, which arrives once ether has found the other process.
        while (!_radars.TryGet("coastRadar", out radar) || !_aircraft.TryGet("csharpAircraft", out csharp)
               || !IsTracked(radar, "myAircraft"))
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: {radar.Name} tracks myAircraft");

        // The handlers run on this component's thread, at the cycle the event arrives in.
        using var gained = radar.OnContactGained(contact =>
        {
            var at = $"{Kilometres(contact.Range)} km, bearing {Degrees(contact.Bearing)}";
            Console.WriteLine($"{Name}: {radar.Name} gained {contact.Name} at {at}");
            _gained |= contact.Name == csharp.Name;
        });
        using var lost = radar.OnContactLost(contact =>
        {
            Console.WriteLine($"{Name}: {radar.Name} lost {contact.Name}");
            _lost |= contact.Name == csharp.Name;
        });

        var west = await csharp.SetNextSpeedAsync(West, Patience);
        Console.WriteLine($"{Name}: {csharp.Name} turns west, towards {radar.Name}: {west}");
        while (!_gained)
        {
            await context.NextCycle();
        }

        await context.Delay(TimeSpan.FromSeconds(2));
        var east = await csharp.SetNextSpeedAsync(East, Patience);
        Console.WriteLine($"{Name}: {csharp.Name} turns back east: {east}");
        while (!_lost)
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: done");
        RequestStop(0);
    }

    private static bool IsTracked(Radar radar, string name)
    {
        var tracks = radar.Tracks;
        for (var i = 0; i < tracks.Count; i++)
        {
            if (tracks[i].Name == name)
            {
                return true;
            }
        }
        return false;
    }

    private static long Kilometres(Distance distance) => (long)Math.Round(distance.Value / 1000.0);

    private static long Degrees(Angle angle) => (long)Math.Round(angle.Value);
}
