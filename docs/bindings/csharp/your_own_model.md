# Your own model

--8<-- "includes/csharp-alpha.md"

On this page you write a model of your own, a thermostat, and a C# program that publishes one. Then you watch the
thermostat from Sen's terminal, in another process, and call its method from there. The project builds against the Sen
you installed in [Setting up](setting_up.md). It is also Sen's example `thermostat`, in `bindings/cs/examples`.

## The project

The project holds the model, the program and a CMake file. Copy Sen's `bindings/cs/examples/thermostat` folder into
your project, or write its files from this page, and write `CMakeLists.txt` beside it:

```text
my_project/
├── CMakeLists.txt
└── thermostat/
    ├── heating.stl
    ├── Thermostat.csproj
    ├── Directory.Build.props
    └── Program.cs
```

The copied folder also has a `README.md`, which the build does not need.

## The model

A model is written in [STL](../../users_guide/stl.md), Sen's language for classes. This one is the package `heating`,
with one class:

```rust title="heating.stl"
--8<-- "bindings/cs/examples/thermostat/heating.stl"
```

- `temperature` and `target` are properties. Their owner sets them, and every process that reads the thermostat sees
  their values.
- `setTarget` is a method that another process can call. It takes a value and returns one: the new target minus the
  temperature.
- `targetReached` is an event. The owner sends it, and the processes that listen to it receive it.

The C# code generated for the model is in the namespace `Heating`: the package's name in the casing .NET uses. The
class is `Thermostat`, and its members are named in the same casing: `Temperature`, `TargetReached`, and
`SetTargetImpl`, the body you write for `setTarget`. [The generated C# code](generated_code.md) has the rules.

## `CMakeLists.txt`

This is the whole file:

```cmake
--8<-- ".conan/test_packages/package/package_functions/add_sen_cs_package_target/CMakeLists.txt:project"
--8<-- ".conan/test_packages/package/package_functions/add_sen_cs_package_target/CMakeLists.txt:program"
```

- `add_sen_cs_package` with `TARGET` builds the model's package, `heating`, from its STL file. It also generates the
  model's C# code and builds its assembly, `Heating.CSharp.dll`, with the target `heating_cs`, and the model's
  <span id="glue"></span>glue, `heating_c`, a small native library that connects the assembly to the package. Your C#
  code never names the glue. The CMake below makes the program depend on it.
- `add_sen_cs_package` also finds `dotnet`, and puts its path in `DOTNET_EXEC`. It runs one `dotnet` command at a
  time, since two that start together can fail the first time NuGet runs: under Ninja through `sen_dotnet`, a job
  pool it defines, and under any other generator by making each assembly it builds wait for the one before. The
  program's build uses `DOTNET_EXEC` and the pool, so it comes after `add_sen_cs_package`.
- The program is built with `dotnet`. CMake passes the project file two properties: `SenDotnet`, the
  `lib/dotnet/` folder of the Sen you use, and `SenModelProject`, the path of the model's project file.

For a model that already has a package, give `add_sen_cs_package` the package's target with `PACKAGE` instead. The
[Reference](reference.md#add_sen_cs_package) lists the arguments.

## The program's project

The program's project file references the installed `Sen.dll` and the model's project:

```xml
--8<-- "bindings/cs/examples/thermostat/Thermostat.csproj"
```

The `Directory.Build.props` beside it turns on `UseArtifactsOutput`:

```xml
--8<-- "bindings/cs/examples/thermostat/Directory.Build.props"
```

With it, `dotnet` writes its output to the folder that `ArtifactsPath` names. The CMake above passes a folder in your
build folder. A `dotnet build` that you run by hand, without `-p:ArtifactsPath=...`, writes it to an `artifacts/`
folder beside the props file, in your source folder. It also needs the two properties that the CMake above passes:

```shell
dotnet build my_project/thermostat/Thermostat.csproj -c Release \
  -p:SenDotnet="$SEN_PREFIX/lib/dotnet" -p:SenModelProject="$PWD/my_project/build/heating_cs/Heating.csproj"
```

The model's project is the one that `add_sen_cs_package` writes for the target `heating_cs`.

## The program

```csharp
--8<-- "bindings/cs/examples/thermostat/Program.cs"
```

- The YAML loads [ether](../../components/ether.md), Sen's network component, so other processes find the buses of
  this one. It is in group 10, as in Sen's examples, so it starts after the program's component.
- `config.Link<Heating.Package>()` gives the kernel the types of the model.
- `Owner` is the component that owns the thermostat. In `OnRunStarting` it builds the thermostat, `livingRoom`, and
  publishes it on the bus `examples.heating`. It keeps the bus and the thermostat in fields for as long as it runs.
- `ThermostatImpl` derives from `Thermostat.Base`, the class generated for an owner. Its constructor sets the first
  values of the properties.
- `SetTargetImpl` is the body of `setTarget`. It runs on the owner's thread when another process calls the method.
- `Update` runs on every cycle of the owner, twice a second. It moves the temperature half a degree towards the
  target. When the temperature reaches the target, `TargetReached` sends the event.
- The values that the code sets are published at the end of the cycle.
  [The generated C# code](generated_code.md#the-object-you-write) says more about the class you write.

## Configure and build

Run these from the folder that holds `my_project`.

=== "With a preview"

    In a terminal where Sen is activated, or a Windows prompt set up as [Setting up](setting_up.md) says:

    ```shell
    cmake -S my_project -B my_project/build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build my_project/build
    ```

=== "With a Sen you built"

    With `SEN_BUILD_DIR` and `SEN_PREFIX` exported as in Setting up:

    ```shell
    cmake -S my_project -B my_project/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$SEN_BUILD_DIR/generators/conan_toolchain.cmake" \
      -DCMAKE_PREFIX_PATH="$SEN_PREFIX"
    cmake --build my_project/build
    ```

    The toolchain file of Sen's build gives your project the settings Sen was built with, such as the C++ standard.

## Run it

The program loads these native libraries:

- Sen's C library and ether, from Sen's `lib/` folder, or `bin\` on Windows;
- the model's package and its glue, from your build's library folder. That folder is `build/lib`, unless your project
  sets `CMAKE_LIBRARY_OUTPUT_DIRECTORY`. On Windows it is `build\bin`, and the variable is
  `CMAKE_RUNTIME_OUTPUT_DIRECTORY`.

Run the program in one terminal, from the same folder:

=== "Linux"

    ```shell
    export LD_LIBRARY_PATH="$SEN_PREFIX/lib:$PWD/my_project/build/lib:$LD_LIBRARY_PATH"
    dotnet my_project/build/thermostat/bin/Thermostat/release/Thermostat.dll
    ```

=== "Windows"

    ```bat
    set PATH=%CD%\my_project\build\bin;%PATH%
    dotnet my_project\build\thermostat\bin\Thermostat\release\Thermostat.dll
    ```

It prints one line, and runs until you press Ctrl+C:

```text
livingRoom is on examples.heating. Press Ctrl+C to stop.
```

## Watch it from Sen's terminal

In another terminal, with Sen activated or `SEN_PREFIX` exported again, start [Sen's terminal](../../components/term.md):

```shell
export LD_LIBRARY_PATH="$SEN_PREFIX/lib:$LD_LIBRARY_PATH"
"$SEN_PREFIX/bin/sen" term
```

In another Windows prompt, set up as before, `sen term` is enough.

`sen term` loads ether too, so it finds the program's bus. It has no code of the model: Sen sends the thermostat's type
with the thermostat. Type each command at the prompt, `sen:/❯`; the terminal keeps it in its output, with what it
printed. Open the bus, go to it, and print the thermostat:

```text
❯ open examples.heating
[term] [info]  + source examples.heating opened
[term] [info]  + examples.heating.livingRoom  [Thermostat, Remote]
❯ cd examples.heating
❯ livingRoom.print
  temperature: 20
  target: 20
```

Listen to the event, and call `setTarget`. When the answer comes, the call's line starts with a check mark, and the
answer is below it:

```text
❯ listen livingRoom.targetReached
  Listening to 'livingRoom.targetReached'.
✓ livingRoom.setTarget 22
  2
  • examples.heating.livingRoom → targetReached
     temperature: 22
```

The call answers 2, the new target minus the temperature. About two seconds later the temperature reaches 22, the
event arrives, and the program prints `livingRoom reached 22` in its terminal. `exit` leaves Sen's terminal, and Ctrl+C
stops the program.

## Next

[The tutorials](tutorials.md) show the rest of what a C# program can do: read and call objects of other processes,
build objects from YAML, answer a method later.
