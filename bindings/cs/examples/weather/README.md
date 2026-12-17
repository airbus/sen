# A C# client of the C++ weather server

The kernel builds the weather server of Sen's request and response servers from the YAML file, in C++. A C#
component finds it on `my.tutorial` and asks it for the weather in Madrid twice: once for an answer only, and once
with `asObject` set, which makes the server also publish an object for that place. The component then waits for
that object to reach its subscription.

## What it prints

```text
watcher: found weatherServer
watcher: the weather at 40.42 N 3.70 W is 12.3 C, humidity 57 %
watcher: asked again as an object, the answer names one
watcher: found weatherServer.object0, the object the answer named
```

The server answers random values, so the temperature and the humidity change from run to run.

## What to look at

- The argument and the answer are NETN types. The place is a `Netn.GeoReferenceVariant`, built with
  `FromGeodeticLocation`; the answer is a `Netn.WeatherCondition`, a struct.
- Many of the answer's fields are optional in the FOM. `Temperature` is a `Rpr.MaybeTemperatureDegreeCelsiusFloat32`:
  `HasValue` says whether the server filled it, and `Value` is the quantity, whose own `Value` is the number.
- The answer to the second call carries the id of the object the server published, in `EnvironmentObjectId`. The
  object is a `Netn.Weather`, and the component finds it in its subscription by `UniqueId`. It arrives a few cycles
  after the answer: the call's answer and the object's publication are separate messages.
- Two models are linked: `WeatherServer`, the server's package, and `HlaFom`, the FOM whose `Netn.Weather` objects
  the component reads.
- The package and its class have the same name, so the class is `WeatherServer.WeatherServer`. NETN declares a type
  named `Path`, as `System.IO` does, so the program names the NETN types with their namespace.
- The package needs `PUBLIC_SYMBOLS`, because the [glue library][glue] the calls go through is a separate library that
  uses the package's generated code.

[glue]: ../../../../docs/bindings/csharp/your_own_model.md#glue
