# Tutorials

--8<-- "includes/csharp-alpha.md"

Each tutorial builds one of the examples in Sen's `bindings/cs/examples`, and shows its code. Run [the first
program](first_program.md) before them: it is an example too, and it needs no other program running. The code on these
pages is the code of the examples. Most tutorials run a C++ program under `sen run` beside the C# program, because a C#
program usually joins a system that is already running.

Most examples use the models `counter_model`, `calculator_model` and `school_model`, from Sen's `examples/packages`.
Each has a C++ implementation there. Tutorial 6 uses the RPR FOM, one of the HLA FOMs in Sen's `hla_fom` package.

1. [Print what a running system publishes](reading_a_running_system.md)
2. [Call methods and listen to events](calls_and_events.md)
3. [Build a C# class from YAML](a_csharp_class_from_yaml.md)
4. [Ask an owner to change a property](asking_an_owner.md)
5. [Deferred methods](deferred_methods.md)
6. [Work with an HLA FOM](an_hla_fom.md)
7. [Objects built from a method](objects_from_a_method.md)
8. [Host Sen in a .NET service](a_dotnet_service.md)

## Groups and buses

The examples make the same choices of groups and bus names:

- A component's group sets when it starts and stops among the components of its kernel. The kernel starts the lowest
  group first, each group fully up before the next, and stops the groups in the reverse order. Groups do not order the
  components of two processes. Most examples put their `build` entry in group 3 and their C# component in group 4.
  Ether is in group 10, as in Sen's own examples, so it starts after the other components and stops before them.
  [Configuration](../../users_guide/configuration.md#componentconfig) says more about groups.
- A bus is named `<session>.<bus>`. The examples that work with another process use a bus of the session `examples`,
  such as `examples.counters`, and ether carries it between the processes. The first program,
  `built_from_yaml`, `terrain` and `weather` load no ether, so their buses stay in the process: `local.counters` for
  the first two, and `my.tutorial`, the bus of Sen's request and response servers, for the other two.

## Running the examples

Sen builds the examples when both the C# bindings and Sen's examples are turned on. [Setting up](setting_up.md)
shows the commands.

The tutorials' commands use `SEN_BUILD_DIR`, the full path of Sen's build folder, which Setting up exports. Each
example program is at `$SEN_BUILD_DIR/bindings/cs/examples/<example>/bin/<Project>/release/<Project>.dll`. The programs
and `sen run` find the native libraries on the library search path.

Run the commands from Sen's source folder: the YAML files they name are there. In every terminal you use, go to that
folder, export `SEN_BUILD_DIR`, and put the build's `lib/` folder on the library search path:

```shell
export SEN_BUILD_DIR="$PWD/build/gcc/Release"
export LD_LIBRARY_PATH="$SEN_BUILD_DIR/lib:$LD_LIBRARY_PATH"
```

Each tutorial gives the commands that run it. When there is a C++ side, start it first, in one terminal, then start
the C# program in another.
