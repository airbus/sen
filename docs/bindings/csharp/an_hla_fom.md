# Tutorial 6: Work with an HLA FOM

--8<-- "includes/csharp-alpha.md"

In this tutorial you will read an aircraft of the RPR FOM that a C++ program publishes in another process, and ask
the dead reckoner of `Sen.Util` where it will be in two seconds. The example is `rpr_aircraft`.

An HLA FOM (Federation Object Model) is a model written as XML files. Sen reads them and generates classes, as it
does for STL files. [Using HLA FOMs](../../users_guide/hla.md) explains how. Sen's `hla_fom` package holds the
standard RPR, NETN and Link 16 FOMs. RPR is the Real-time Platform Reference FOM, whose classes describe platforms
such as aircraft.

In Sen's build, the C# code of `hla_fom` is the assembly `HlaFom`, made for the examples. An installed Sen does not
include it: a project of your own makes the C# code of its FOM with `add_sen_cs_package`, as for any model, and gives it
the FOM's XML folders and its mappings file. Sen's `examples/packages/hla_fom` holds the RPR, NETN and Link 16 folders
and `base_mappings.xml`:

```cmake
add_sen_cs_package(
  TARGET hla_fom
  HLA_FOM_DIRS rpr netn link16
  HLA_MAPPINGS_FILE base_mappings.xml
  BASE_PATH <the folder that holds them>
)
```

## The C++ side

The C++ side is the aircraft of Sen's [Updates](../../snippets/examples/config/3_aircraft/readme.md) example. Its
class, `aircrafts.DummyAircraft`, extends `rpr.Aircraft`, a class of the RPR FOM, and it flies north at 250 m/s:

```yaml
--8<-- "bindings/cs/examples/rpr_aircraft/cpp_side.yaml"
```

## Reading it as an RPR aircraft

The C# program links only the FOM:

```csharp
--8<-- "bindings/cs/examples/rpr_aircraft/Program.cs:main"
```

It never names `aircrafts.DummyAircraft`. Its query asks for `rpr.Aircraft`, and a query for a class selects the
objects of every class that extends it. Sen gets the description of the aircraft's own class from the other
process, and the C# program reads the aircraft through the class it knows. Its properties are the FOM's:
`EntityType`, for example, comes from `rpr.BaseEntity`, which `rpr.Aircraft` extends.

## Dead reckoning

`Sen.Util` is Sen's dead reckoning library for C#, `Sen.Util.dll`, which an installed Sen includes. The program's
project references it beside `Sen.dll`:

```xml
--8<-- "bindings/cs/examples/rpr_aircraft/RprAircraft.csproj"
```

The component's body, `RunAsync`, waits for the aircraft and builds a reckoner for it. Then it asks the reckoner
where the aircraft is at the cycle's time, `context.Time`, and where it will be two seconds later:

```csharp
--8<-- "bindings/cs/examples/rpr_aircraft/Program.cs:body"
```

- `SpatialReckoner.Of(subscription, id)` builds the dead reckoner over the object's `spatial` property, as
  `sen::util::DeadReckoner` does in C++. The C++ aircraft publishes that property with Sen's [settable dead
  reckoner](../../users_guide/util_library.md#the-settable-dead-reckoner), so both sides use the same algorithm. The
  reckoner reads the property as it is built, so it can answer in the same cycle.
- `GeodeticAt(time)` returns the object's position at a given time. The time can be in the future.
- A reckoner is a plain object, not `IDisposable`. Build one for each object when it arrives, and drop it when the
  object leaves. After the object has left, the reckoner still works from the last value it read.
- `string.Create(CultureInfo.InvariantCulture, ...)` formats the numbers, so a machine set to another language
  prints the same text.

[Using the Dead Reckoning library](../../howto_guides/dead_reckoning.md) explains the algorithm.

## Run it

From Sen's source folder, with `$SEN_BUILD_DIR/lib` on the library search path as [Running the
examples](tutorials.md#running-the-examples) says, start the C++ side in one terminal:

```shell
"$SEN_BUILD_DIR/bin/sen" run bindings/cs/examples/rpr_aircraft/cpp_side.yaml
```

In another terminal, set up the same way, start the C# program:

```shell
dotnet "$SEN_BUILD_DIR/bindings/cs/examples/rpr_aircraft/bin/RprAircraft/release/RprAircraft.dll"
```

It prints:

```text
--8<-- "bindings/cs/examples/rpr_aircraft/expected.txt"
```

## Next

[Tutorial 7](objects_from_a_method.md) builds objects in a method's body. It also reads a class that extends another
class, and a property whose type is a variant.
