# The C# bindings

With the C# bindings, a .NET program takes part in a Sen system. Their documentation is on Sen's site, under
Manual > Bindings > C#: start at [the C# page](../../docs/bindings/csharp/index.md). This page is for those who work
on the bindings themselves.

## What is in this folder

| Folder | Content |
| --- | --- |
| `Sen/` | The runtime, `Sen.dll`. Built for `netstandard2.0` and for `net8.0`. |
| `Sen.Util/` | Sen's dead reckoning library for C#, `Sen.Util.dll`. |
| `examples/` | The examples, each a program and a test. The site's tutorials show their code. |
| `Sen.Tests/`, `Sen.Model.Tests/` | The tests of the runtime and of the generated code. |
| `Sen.Harness.Host/` | A program that the model tests start. |
| `Sen.Mono.Scenario/` | A test that runs the `netstandard2.0` runtime under Mono, when Mono is installed. |

The native side is in `bindings/c/`. It builds `sen_c`, the library that `Sen.dll` loads. The code generator for a
model's C# code is in `libs/gen/src/cs/`, and the one for its glue library is in `libs/gen/src/glue/`. Their CMake
functions, `add_sen_cs_package` and `sen_generate_cs`, are in `cmake/util/`.

## Building and testing

Sen builds the C# bindings when it is configured with `-DSEN_BUILD_CS_BINDINGS=ON`, which needs the .NET 8 SDK and
`SEN_BUILD_BINDINGS`. If CMake does not find `dotnet`, it stops with an error. The runtime is then a target of Sen's
build, and so are its tests with `SEN_BUILD_TESTS` and the examples with `SEN_BUILD_EXAMPLES`. Their tests are part
of Sen's test suite. `ctest -R sen_cs_` runs them.

- Each example's test runs the example, and also its `sen run` side when it has one. Then it compares what the
  example prints with the example's `expected.txt`.
- `sen_cs_example_copies_match` checks that the copies of `print_counters` and `counter_model` in Sen's Conan test
  package are the same as their originals. The test package builds them against an installed Sen.
- A sanitizer build does not build the C# bindings.

The site's pages quote the examples' code through markers such as `// --8<-- [start:main]`. The site builds in strict
mode, so renaming or removing a marker breaks the build.
