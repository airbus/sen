# Examples

--8<-- "includes/csharp-alpha.md"

Every example is a program in Sen's `bindings/cs/examples`. The first
rows are [the first program](first_program.md) and [your own model](your_own_model.md), and the
[tutorials](tutorials.md) follow in order. Each row says which models the example uses and which of Sen's C++ examples
does the same thing. The models are in Sen's `examples/packages`, except `heating`, which is in the folder of
`thermostat`, `sensors`, which is in the folder of `radar`, and `replayer`, which is Sen's replayer component.

| Example | What it shows | Models | C++ example |
| --- | --- | --- | --- |
| [`first_program`](first_program.md) | a C++ counter and a C# component that prints it, in one process, with the YAML in the code | `counter_model`, `counter_cpp` | [Counter](../../snippets/examples/config/0_counter/readme.md) |
| [`thermostat`](your_own_model.md) | a model of its own, and a C# object that `sen term` reads and calls from another process | `heating` | |
| [`print_counters`](reading_a_running_system.md) | reading the objects a C++ program publishes in another process | `counter_model`, `counter_cpp` | [Counter](../../snippets/examples/config/0_counter/readme.md) |
| [`calls_and_events`](calls_and_events.md) | calling methods, a call that fails, events | `calculator_model`, `calculator_cpp` | [Simple package](../../snippets/examples/config/1_calculators/readme.md) |
| [`built_from_yaml`](a_csharp_class_from_yaml.md) | a C# class that the YAML file builds, beside a C++ one | `counter_model`, `counter_cpp` | [Counter](../../snippets/examples/config/0_counter/readme.md) |
| [`ask_the_owner`](asking_an_owner.md) | asking an owner to change a property, and its refusal | `counter_model`, `counter_cpp` | [Checked properties](../../snippets/examples/config/13_timer/readme.md) |
| [`deferred_methods`](deferred_methods.md) | awaiting a deferred method, and a deferred body as a `Task` | `calculator_model`, `calculator_cpp` | [Deferred methods](../../snippets/examples/config/12_fibonacci/readme.md) |
| [`rpr_aircraft`](an_hla_fom.md) | a class of the RPR FOM, and dead reckoning with `Sen.Util` | `hla_fom`, `aircrafts` | [Updates](../../snippets/examples/config/3_aircraft/readme.md) |
| [`classrooms`](objects_from_a_method.md) | objects built and published from a method body; inheritance; a variant | `school_model`, `school_cpp` | [Distributing work](../../snippets/examples/config/4_school/readme.md), [Inheritance](../../snippets/examples/config/2_inheritance/readme.md) |
| [`counter_service`](a_dotnet_service.md) | the kernel as a hosted service of a .NET web application | `counter_model`, `counter_cpp` | |
| `terrain` | a C# object that a C++ component calls; FOM types as arguments and answers | `terrain_server`, `hla_fom` | [Request/response servers](../../snippets/examples/config/9_hla_servers/readme.md) |
| `weather` | calling a C++ server with FOM types; an object published on request | `weather_server`, `hla_fom` | [Request/response servers](../../snippets/examples/config/9_hla_servers/readme.md) |
| `radar` | a C# aircraft of the class a C++ example implements, publishing its spatial property; a radar of its own model that tracks every `rpr.Aircraft` and raises events | `sensors`, `aircrafts`, `hla_fom` | [Updates](../../snippets/examples/config/3_aircraft/readme.md) |
| `replay` | driving Sen's replayer: opening a recording, playing it, seeking in it and stopping it; reading the replayed aircraft as a live one | `replayer`, `hla_fom`, `aircrafts` | [Recorder](../../snippets/examples/config/6_recorder/readme.md), [Replayer](../../snippets/examples/config/7_replayer/readme.md) |
| [`recording`](recordings.md) | reading a recording with no kernel: its entries, its snapshots and their values by name, its indexes | none in C#; the recorded aircraft is `aircrafts`'s | [Recorder](../../snippets/examples/config/6_recorder/readme.md) |

`terrain` and `weather` use the packages of Sen's request and response servers. `terrain`, `weather`, `radar` and
`replay` have no tutorial. Each has a `README.md` in its folder.

To run an example, see [Running the examples](tutorials.md#running-the-examples).
