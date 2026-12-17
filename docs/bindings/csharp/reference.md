# Reference

--8<-- "includes/csharp-alpha.md"

## The C# API

There is no published API reference for the C# runtime. Every public type and member of `Sen.dll` and
`Sen.Util.dll` has documentation comments in the code. An installed Sen has them beside each assembly, as `Sen.xml`
and `Sen.Util.xml`, so your editor shows them as you type.

Every type of the runtime is in the namespace `Sen`. [The generated C# code](generated_code.md) says what the code
generated for a model contains.

## `add_sen_cs_package`

Generates the C# code of a model: the model's assembly, which a C# program references, and its [glue
library](your_own_model.md#glue), which connects the assembly to the model's package.

With `PACKAGE`, it generates the C# code of a package target that this project already defines, and reads the model's
files from the package's target:

```cmake
add_sen_cs_package(
  PACKAGE <target>
  [CODEGEN_SETTINGS <file>]
  [ASSEMBLY <name>]
  [NAMESPACES <package.prefix=CSharp.Namespace>...]
  [DEPS <targets...>]
)
```

With `TARGET`, it also builds the model's package, as `add_sen_package` does, with `PUBLIC_SYMBOLS` and with no
[schema](../../users_guide/cmake.md):

```cmake
add_sen_cs_package(
  TARGET <name>
  STL_FILES <files...> | HLA_FOM_DIRS <dirs...>
  [HLA_MAPPINGS_FILE <files...>]
  [HLA_EXTENSIONS_FILE <files...>]
  [BASE_PATH <path>]
  [CODEGEN_SETTINGS <file>]
  [MAINTAINER <name>]
  [DESCRIPTION <text>]
  [VERSION <version>]
  [ASSEMBLY <name>]
  [NAMESPACES <package.prefix=CSharp.Namespace>...]
  [DEPS <targets...>]
)
```

| Argument | What it is |
| --- | --- |
| `ASSEMBLY` | The assembly's name, and the namespace of its `Package` class, which `config.Link<...Package>()` names. By default, the package's name in .NET casing: `my_counter` gives `MyCounter`. The file is `<name>.CSharp.dll`, `MyCounter.CSharp.dll`, so that on Windows it is never taken for the package's native library, `my_counter.dll`. |
| `CODEGEN_SETTINGS` | With `PACKAGE`, the settings the package was generated with, for a package that does not record them. A package that `add_sen_package` made in the same build records them. |
| `NAMESPACES` | Packages placed under another namespace than their own, for a package whose own namespace would clash. |
| `VERSION` | The package's version, as `add_sen_package` takes it, and the assembly's version too. By default, the project's version. |
| `DEPS` | Other models this one uses, each a package made by `add_sen_package` or `add_sen_cs_package`. If one of them has no C# code, `add_sen_cs_package` generates it. |
| The others | As `add_sen_package` takes them, for the package that `TARGET` builds. |

The C# target is `<package>_cs`, and the glue library is `<package>_c`, in both forms. When the Sen in use has its C#
runtime, the C# target has these properties:

| Property | What it holds |
| --- | --- |
| `SEN_CS_PROJECT` | the path of the assembly's project file, which a program's project references |
| `SEN_CS_OUTPUTS` | the assemblies it builds, one for each target framework |
| `SEN_CS_ASSEMBLY` | the assembly's name |

When the Sen in use has no C# runtime, `add_sen_cs_package` writes the C# sources and builds the glue library, and the
C# target has neither `SEN_CS_PROJECT` nor `SEN_CS_OUTPUTS`.

`add_sen_cs_package` also finds `dotnet`, and puts its path in `DOTNET_EXEC`. It runs one `dotnet` command at a
time under every generator: Ninja through `sen_dotnet`, a job pool it defines, and any other generator by making each
assembly it builds wait for the one before. An installed Sen sets the global property
`SEN_CS_INSTALLED_RUNTIME` to its `lib/dotnet/` folder, which a program's project takes as `SenDotnet`.
[Your own model](your_own_model.md) shows a project that uses all of them.

The package needs `PUBLIC_SYMBOLS`, because the glue library uses the package's generated code. If `add_sen_package`
made the package in the same build without `PUBLIC_SYMBOLS`, CMake stops with an error.

`add_sen_cs_package` calls `sen_generate_cs`. Call `sen_generate_cs` yourself when you need more control over the
inputs; its arguments are documented where it is defined, in Sen's `cmake/util/sen_codegen_utils.cmake`.

## The build options

| Option | Default | What it does |
| --- | --- | --- |
| `SEN_BUILD_BINDINGS` | `ON`, `OFF` on Windows | Builds Sen's C library, `sen_c`, which the C# runtime loads. The C# bindings are built only when it is on. |
| `SEN_BUILD_CS_BINDINGS` | `OFF` | Builds the C# runtime. With `SEN_BUILD_TESTS`, its tests too, and with `SEN_BUILD_EXAMPLES`, the C# examples. With it on, CMake stops with an error if it does not find `dotnet`. A sanitizer build leaves the C# bindings out. |
