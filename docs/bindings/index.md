# Bindings

A binding lets a program in a language other than C++ take part in a Sen system. Objects, models, queries and the
configuration file are the same in every language. A model is a set of STL files or an HLA FOM. The rest of this
manual explains them, and a binding's pages say how to use them from its language.

| Language | How it runs | Status | Start here |
| --- | --- | --- | --- |
| C# | Your .NET program hosts a Sen kernel, or reads Sen recordings without one. | [Alpha](#alpha) | [C#](csharp/index.md) |
| Python | A script runs inside a kernel, in the Python component. | Built with Sen by default | [The Python component](../components/py.md) |
| Python | A module reads Sen recordings, without a kernel. | Built with Sen by default | [sen::db Python bindings](../users_guide/db_python_bindings.md) |

A binding behaves as C++ does, unless its pages say otherwise.

## Alpha

An alpha binding works for what its pages describe. It still has these limits:

- Its API, its CMake functions and the names in its generated code can change from one release of Sen to the next.
- It runs on Linux. On Windows it is there to be tried, [with limits](csharp/status.md#windows). macOS is not supported.
- Sen's releases do not include it. A preview does, and so does a Sen you build from source with it turned on.
