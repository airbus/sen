# Tutorial 7: Objects built from a method

--8<-- "includes/csharp-alpha.md"

In this tutorial you will publish a classroom written in C#, beside a C++ classroom in another process. In both, the
method `addStudents` builds students and publishes them. A client calls both classrooms, finds the students through
the class they extend, and follows their activity, which is a variant. The example is `classrooms`.

The model is `school_model`:

```rust
--8<-- "examples/packages/school_model/stl/school_model/school.stl"
```

- `Student` extends `Person`, so a student has `fullName` and `ask` too.
- `Activity` is a variant: a value that holds one of its alternatives, `Working` or `Resting`.
- `addStudents` builds objects. The classroom publishes them on the bus that its property `studentsBus` names.

## The C++ side

`school_cpp` implements the model. Its classroom builds the students in the body of `addStudents` and publishes
them in one call:

```cpp
--8<-- "examples/packages/school_cpp/src/school_impl.cpp:add_students"
```

`sen run` publishes one classroom, `cppRoom`, on `examples.school`:

```yaml
--8<-- "bindings/cs/examples/classrooms/cpp_side.yaml"
```

## The C# classroom

The C# classroom does the same:

```csharp
--8<-- "bindings/cs/examples/classrooms/Program.cs:classroom"
```

- `Registered` is C++'s `registered`. It runs when the pipeline registers the classroom, and opens the bus that
  `studentsBus` names.
- The body of `AddStudentsImpl` runs on the thread of the `build` entry that built the classroom. The students are
  built and published there, and `Add` takes them all in one call, as C++'s `add` takes a vector.
- The call is answered when the body returns. The students arrive at the caller with the classroom's commit.

The YAML file of the C# program builds the classroom, as the C++ one's does:

```yaml
--8<-- "bindings/cs/examples/classrooms/csharp_side.yaml"
```

The program exports the class before it creates the kernel, as [Tutorial 3](a_csharp_class_from_yaml.md) does:

```csharp
--8<-- "bindings/cs/examples/classrooms/Program.cs:export"
```

## The C# student

```csharp
--8<-- "bindings/cs/examples/classrooms/Program.cs:student"
```

- `Student.Base` has the members of `Student` and of `Person`: `FullName` is `Person`'s static property, and
  `AskImpl` is the body of `Person`'s method `ask`.
- `Activity` is the generated struct of the variant. `Kind` says which alternative it holds, and only that
  alternative's field is meaningful, as with `std::get_if` in C++. `Activity.FromWorking(...)` and
  `Activity.FromResting(...)` build one.
- The constructor sets the first value of `activity`, as the C++ student does.

## The client

The client subscribes to the classrooms, to the students, and to the persons:

```csharp
--8<-- "bindings/cs/examples/classrooms/Program.cs:subscribe"
```

A query for `Person` selects the students too, because `Student` extends `Person`. The client's body, `RunAsync`,
waits for both classrooms and awaits `TeachAsync`, which calls both classrooms and waits, a cycle at a time, for the
persons to arrive. Then it starts a task for one student of each classroom, follows the two students' activity, and
asks them a question:

```csharp
--8<-- "bindings/cs/examples/classrooms/Program.cs:teach"
```

```csharp
--8<-- "bindings/cs/examples/classrooms/Program.cs:describe"
```

- `student.OnActivityChanged(handler)` calls the handler each time the property changes, with its new value. The
  client registers it before it starts the task, so that no change arrives before the handler is registered.
  [The generated C# code](generated_code.md#the-object-you-hold) says why its lambda declares the parameters' types.
- `ask` is `Person`'s method, called on a `Student`.
- The client cannot tell which classroom and which students are C#.

## Run it

From Sen's source folder, with `$SEN_BUILD_DIR/lib` on the library search path as [Running the
examples](tutorials.md#running-the-examples) says, start the C++ side in one terminal:

```shell
"$SEN_BUILD_DIR/bin/sen" run bindings/cs/examples/classrooms/cpp_side.yaml
```

In another terminal, set up the same way, start the C# program:

```shell
dotnet "$SEN_BUILD_DIR/bindings/cs/examples/classrooms/bin/Classrooms/release/Classrooms.dll"
```

It prints:

```text
--8<-- "bindings/cs/examples/classrooms/expected.txt"
```

## Next

[Tutorial 8](a_dotnet_service.md) hosts Sen in a .NET web service.
