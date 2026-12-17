# Setting up

--8<-- "includes/csharp-alpha.md"

There are two ways to get a Sen with the C# bindings:

- [Install a preview](#install-a-preview), to write a program of your own.
- [Build Sen with the C# bindings](#build-sen-with-the-c-bindings), to run Sen's examples and the tutorials as well,
  or to use a machine that is not `x86_64`.

## What you need

- Linux, or Windows on `x86_64`. On Windows the bindings are there to be tried, [with limits](status.md#windows).
- The .NET 8 SDK.
- CMake, Ninja and a C++17 compiler, which on Windows is Visual Studio 2022 or later with its C++ tools. C# code uses
  a model through a small C++ library that Sen generates for the model, so your project compiles C++ as well as C#.

## Install a preview

A preview is a release candidate of Sen built with the C# bindings. It is for trying them, not for production: its
version, such as `0.8.0-rc1-csharp`, names the candidate, and no later release has to be compatible with it. Its
archives need what [a release's](../../getting_started/install.md#quick-install-linux) need.

A preview is not on Sen's Releases page. Its files are on the page of the build that made them: open the run in
[the builds of `0.8.0-rc1-csharp`][preview-builds], and go to **Artifacts**. GitHub asks you to sign in, and deletes the
files 90 days after the build.

[preview-builds]: https://github.com/airbus/sen/actions/workflows/build_release.yaml?query=branch%3A0.8.0-rc1-csharp

=== "Linux"

    Download `release-gcc-Release` and unpack it. In the folder where you unpacked it, install the archive with Sen's
    installer, and activate it:

    ```shell
    curl -sSfO https://raw.githubusercontent.com/airbus/sen/main/resources/installer/install.sh
    sh install.sh --archive sen-0.8.0-rc1-csharp-*-release.tar.gz --skip-checksum
    . ~/.sen/current/activate
    sen --version
    ```

    `activate` sets `SEN_PREFIX` to the folder of the installed Sen, and puts its libraries and its CMake files on the
    search paths, so run it in every terminal you use.

=== "Windows"

    Download `release-msvc-Release` and unpack it, then unpack the archive in it whose name ends with `-release.zip`.
    In the commands, `<sen_path>` is the folder that has `bin` in it. Open the "x64 Native Tools Command Prompt" that
    Visual Studio installs, and run:

    ```bat
    set SEN_PREFIX=<sen_path>
    set CMAKE_PREFIX_PATH=%SEN_PREFIX%
    set PATH=%SEN_PREFIX%\bin;%PATH%
    sen --version
    ```

    Run the three `set` lines in every prompt you use.

The last command prints `0.8.0-rc1-csharp`.

These pages are there too, as `sen-docs-0.8.0-rc1-csharp`. Unpack it and open `index.html`.

Then go to [Your own model](your_own_model.md). [The first program](first_program.md) and the tutorials' examples run
from Sen's build folder, which a preview does not have.

## Build Sen with the C# bindings

The first build takes half an hour to an hour, because it compiles Sen's third-party libraries as well as Sen.
[Building Sen from source][build-time] says what it downloads; the C# runtime's build also restores NuGet packages
from nuget.org. Later builds compile only what changed.

[build-time]: ../../howto_guides/building_from_source.md#what-the-build-needs-from-the-network-and-how-long-it-takes

Install what [building Sen from source](../../howto_guides/building_from_source.md#prerequisites) needs. Then build Sen
as that page says, from the tag of the preview, and turn on the C# bindings when you configure it.
`with_examples` builds Sen's examples too, which [the tutorials](tutorials.md) run:

```shell
git clone --branch 0.8.0-rc1-csharp https://github.com/airbus/sen.git
cd sen
conan config install -tf profiles .conan/profiles/sen_gcc
conan install . --profile:all=sen_gcc -o "sen/*:with_examples=True" --build=missing
cmake --preset conan-gcc-release -DSEN_BUILD_CS_BINDINGS=ON
cmake --build --preset conan-gcc-release
cmake --install build/gcc/Release --prefix ~/sen-local
export SEN_BUILD_DIR="$PWD/build/gcc/Release"
export SEN_PREFIX=~/sen-local
```

If CMake does not find `dotnet`, it stops with an error that says so. The C# bindings also need the option
`SEN_BUILD_BINDINGS`, which is on by default on Linux and off on Windows.

The last two lines keep the full paths of Sen's build folder, in `SEN_BUILD_DIR`, and of the installed Sen, in
`SEN_PREFIX`. The pages that follow use both in their commands, so the commands work as written wherever you put Sen.
An exported variable lasts as long as its terminal. In a new terminal, export both again with the same full paths, or
add the two lines to your shell's startup file with `$PWD` replaced by the full path of Sen's source folder.

You can run [the first program](first_program.md).

## What the installed Sen holds

An installed Sen with the C# bindings has the folder `lib/dotnet/`. It has one folder for each .NET target framework,
`net8.0/` and `netstandard2.0/`, and each holds:

- `Sen.dll`, the runtime;
- `Sen.Util.dll`, Sen's dead reckoning library for C#;
- `Sen.Hla.dll`, the HLA types that the C# code of every HLA FOM model uses.

`Sen.dll` loads Sen's C library, which is `lib/libsen_c.so` on Linux and `bin\sen_c.dll` on Windows.
