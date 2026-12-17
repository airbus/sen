# A C# terrain server for a C++ client

The terrain server of Sen's request and response servers, written in C#. The kernel builds Sen's C++ terrain
client from the YAML file. The client finds every terrain server on `my.tutorial` and asks it for heights, so it
finds this one and calls it as it would call the C++ server. This server answers for a flat terrain 100 m high,
where the C++ one answers random values.

## What it prints

```text
terrain: published terrainServer on my.tutorial
terrainServer: heights asked for 0.0 N, 0.0 E; the terrain is 100.0 m high there
terrainServer: heights asked for 0.0 N, 0.0 E; the terrain is 100.0 m high there
terrainServer: heights asked for 0.0 N, 0.0 E; the terrain is 100.0 m high there
terrain: answered 3 requests, done
requesting hat/hot

  point:
    latitude:  0
    longitude: 0
    altitude:  100
  hat:          0
  hot:          100
  normalVector:
    azimuth:   0
    elevation: 90
  materialCode: 0
```

The last lines are the C++ client's, shown for its first request: it says when it asks and prints each answer
it gets. When the output is not a terminal, C++ keeps its lines until the process ends, so they come after the C#
ones.

## What to look at

- Nothing in the C++ client knows the server is written in C#. It subscribes to `TerrainServerInterface` on the
  bus and calls `requestHatHot`, and the call reaches `RequestHatHotImpl`.
- The arguments and the answer are FOM types. The reference is `Netn.GeoReferenceVariant`, a variant: `Kind`
  says which alternative it holds. The answer is a `TerrainServer.HatHot`, a struct whose constructor takes every
  field in order.
- NETN declares a type named `Path`, as `System.IO` does. The program names the NETN types with their namespace,
  `Netn.GeodeticPoint`, and not with a `using` directive.
- The package and its class have the same name, so the class is `TerrainServer.TerrainServer`, and the base an
  owner derives from is `TerrainServer.TerrainServer.Base`.
- `RequestLosImpl` throws. The caller's call then fails with `BodyThrew` and the exception's text, and the
  component goes on.
- With `asObject` set, the C++ server also publishes an object that it updates every cycle. This one ignores it.
- The `terrain_server` package has `PUBLIC_SYMBOLS`, because its C# [glue library][glue] is a separate library that uses
  the package's generated code.

[glue]: ../../../../docs/bindings/csharp/your_own_model.md#glue
