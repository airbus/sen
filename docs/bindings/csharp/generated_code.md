# The generated C# code

--8<-- "includes/csharp-alpha.md"

`add_sen_cs_package` writes one C# file for each STL file of a model and compiles them into the model's assembly. This
page says what is in those files, as [The generated C++ code](../../howto_guides/generated_code.md) does for C++. It
uses the `Counter` class of `counter_model`, the model of the [C# tutorials](tutorials.md):

```rust
--8<-- "examples/packages/counter_model/stl/counter_model/counter.stl"
```

The generated files are in the build folder, in the `gen` folder of the model's C# target, `counter_model_cs`. Open
one beside this page. Each type, property, method and event carries the comment of its STL declaration.

## Names

A package becomes a namespace in the casing .NET uses: `counter_model` becomes `CounterModel`, and a package with
dots, such as `a.b_c`, becomes `A.BC`. A class keeps its STL name, and a member keeps its STL name with its first
letter in upper case: `value` becomes `Value` and `reachedTen` becomes `ReachedTen`. A FOM's classes are named the
same way: `rpr.Aircraft` is `Rpr.Aircraft`. The `NAMESPACES` argument of `add_sen_cs_package` puts a package under
another namespace when its own would clash.

Some names cannot be used as they are:

| When the STL name is spelled like | C# writes | Example |
| --- | --- | --- |
| the type that holds it | the name and `Field` | |
| a member that the type already has | the name and `Member` | A property `name` is `NameMember` on the object you hold and in `Base`, which both have a `Name`. In `Row` it stays `Name`. A property `update` is `UpdateMember`, in `Base` only. |
| a C# keyword | `@` and the name | `@fixed` |
| `deadline`, `mode`, `name` or `wire`, for an argument of a generated method that has a parameter of that name | the name and `Value` | |

A type can have the name of a member that the generator gives it: a class named `Base`, `Row`, `Select`,
`Subscription`, `Statics`, `Meta`, `Name` or `Id`, a struct or variant named `ReadFrom` or `WriteTo`, a quantity
named `Value`, a sequence named `Count`. The type keeps its name, and the member takes `Member`, as a property does
when it meets a member: you publish a class `Base` through `Base.BaseMember`, and a class `Row` keeps its values in
`Row.RowMember`. Every generated type overrides `Equals` and `GetHashCode`, which cannot be renamed, so a type of
either name is refused, as the list below says.

The generator stops with an error in these cases. Rename one of the two in the STL file:

- two members of one type would have the same C# name; the message names both;
- a type is named `Equals` or `GetHashCode`;
- a type's C# name is also a namespace of the same assembly, such as a type `Ship` in package `fleet` beside a
  package `fleet.ship`. `NAMESPACES` can also move one of them.

## What a class becomes

| What you do | C++ | C# |
| --- | --- | --- |
| hold an object that another component owns | `CounterInterface` | `Counter` |
| write an object of your own | derive from `CounterBase` | derive from `Counter.Base` |
| read a property | `counter->getValue()` | `counter.Value` |
| call a method | `counter->reset({this, callback})` | `await counter.ResetAsync(deadline)` |
| ask the owner to change a property | `counter->setNextLimit(v)` | `await counter.SetNextLimitAsync(v, deadline)` |
| listen to an event | `counter->onReachedTen({this, callback})` | `counter.OnReachedTen(handler)` |
| watch a property | `counter->onValueChanged({this, callback})` | `counter.OnValueChanged(handler)` |
| find the objects | `api.selectAllFrom<CounterInterface>(bus)` | `Counter.Subscribe(context, query)` |

The C# type, a struct, also declares these types inside it:

| Type | What it is |
| --- | --- |
| `Counter.Subscription` | what `Counter.Subscribe` returns: `Count`, `Objects`, `Rows`, `Added`, `Removed`, `TryGet` by name or by `ObjectId`, and `Snapshot()` |
| `Counter.Row` | the values of one object as a plain struct, for loops that must be fast |
| `Counter.Select` | the properties a subscription reads, combined with `\|` and `&`; `All` is the default |
| `Counter.ReachedTenArgs` | the arguments of the event, as a handler receives them |
| `Counter.ReachedTenHandler` | the delegate with `in` parameters that `OnReachedTen` also takes |
| `Counter.Statics` | the class's `[static]` properties, for a class that can be built |
| `Counter.Meta` | the qualified name and the class id |

No C# type is generated for an STL interface. The object you hold is a struct, so an object of a derived class does
not convert to its parent's type. Subscribe to the class you want to read. A subscription to a parent class holds the
objects of its derived classes too, read as the parent: `Rpr.Aircraft.Subscribe` finds every aircraft,
`aircrafts.DummyAircraft` included.

## The object you hold

`Counter` is a small value, not a reference. You can copy it, keep it in a field, compare it with `==` and use it as
a dictionary key. Two values are equal when they are the same object of the same subscription.

```csharp
if (_counters.TryGet("fast", out var counter))
{
    Console.WriteLine($"{counter.Name} = {counter.Value}");
}
```

Every object has `Id`, an `ObjectId`, `Name`, a `string`, `IsAlive` and `LastCommitTime`. Then it has one property
for each property of the STL class, the inherited ones included. A property reads the value the object had when the
cycle started.

A method of the STL class becomes a method that ends in `Async` and returns a `Task`, except a method marked
`[local]`, which only its owner calls. The last parameter is a `Deadline`, and it can be left out. A property marked
`[writable]` also gets `SetNext<Name>Async`, which asks the owner to change it.

An event becomes `On<Event>`, and each dynamic property, one that is neither `[static]` nor `[static_no_config]`,
gets `On<Name>Changed`. Both return an `IDisposable`. Keep it in a field, and dispose it when you no longer want the
calls. An event's handler takes the arguments, `args => ...`, or the arguments and the `EventInfo`,
`(args, info) => ...`:

```csharp
_reachedTen = counter.OnReachedTen(args => Console.WriteLine(args.Value));
```

`OnReachedTen` also takes a `Counter.ReachedTenHandler`, whose `in` parameters pass the arguments without a copy, for
a handler on a hot path. A change watch's handler takes the value and the `EventInfo` by value:

```csharp
_valueChanged = counter.OnValueChanged((value, info) => Console.WriteLine(value));
```

`default(Counter)` belongs to no subscription. Its `IsAlive` is false, and reading it throws.

## The object you write

`Counter.Base` is the class an owner derives from, as `CounterBase` is in C++. Build an object inside a method of the
component that owns it, on that component's thread: [Tutorial 5](deferred_methods.md) does this in `OnRunStarting`.
Or have the YAML file build it, as in [Tutorial 3](a_csharp_class_from_yaml.md), whose class is this one. An object
that the YAML file builds can build more objects in its hooks, handlers and method bodies, on its `build` entry's
thread, as [Tutorial 7](objects_from_a_method.md) does:

```csharp
--8<-- "bindings/cs/examples/built_from_yaml/Program.cs:counter"
```

Built anywhere else, an object's constructor throws a `SenException`, of `Kind` `State` before the run and `Detached`
in `OnRunEnded`.

### Methods

Each method is an abstract `<Name>Impl` that you override, as `resetImpl` is in C++. It runs on the thread of the
component that owns the object, or, for an object that the YAML file builds, on the thread of its `build` entry. A
method marked `[local]` is an abstract public method with no `Impl` in its name. Only your own code calls it.

### Events

Each event is a protected method with the event's name. Calling it sends the event at the commit, as calling
`reachedTen` does in C++. Calling it before the object is published throws a `SenException` with `Kind` `State`.

### Properties

Each property is a C# property. Assigning sets the next value, which the commit at the end of the cycle publishes,
as `setNextValue` does in C++. Reading gives the next value too. When a property is marked `[writable]` and is not
checked, Sen accepts another component's request without calling your code. The requested value becomes the
property's next value, and your next `Update` reads it.

### Static properties and the constructors

The constructor takes the name, then a value for each `[static]` property, in the order of the C++ base class's
constructor: the parent class's properties first. A `[static]` property has no setter. A
[`[static_no_config]`](../../users_guide/stl_grammar.md) property has a protected setter, and is not a constructor
argument.

A class that can be built also has a struct `Statics`, with its `[static]` properties. When the YAML file builds an
object of an exported class, the factory receives them as a `Counter.Statics`.

### The settings file

The settings file that changes the generated C++ code, such as a model's `codegen_settings.json`, changes the
generated C# code too. A package made by `add_sen_package` records which file it used. For any other package, pass
the file to `add_sen_cs_package` as `CODEGEN_SETTINGS`.

- A method listed under `deferredMethods` returns a `Task` from its `Impl`. The caller gets its answer when the task
  ends, so the method can answer in a later cycle.
- A property listed under `checkedProperties` gets a virtual `<Name>AcceptsSet(value)`. Return false to refuse a
  value.

## The model's `Package`

The model's assembly has one more class, `Package`, in the namespace that `add_sen_cs_package`'s `ASSEMBLY` names.
`config.Link<CounterModel.Package>()` gives the kernel the model's types and returns the package.

The package has a property for each class of the model that can be built, named after the class. Each of these
properties has a method `Export<TImpl>(factory)`. It exports a C# implementation of the class, so that the YAML file
can build objects of it. It returns the package, so you can chain several exports:

```csharp
config.Link<CounterModel.Package>()
      .Counter.Export<CounterImpl>((name, statics) => new CounterImpl(name, statics.Step));
```

A YAML entry names the export as the model's package and the C# class's name: `counter_model.CounterImpl`. A class
can have several exported implementations, each under its own name. Exporting the same C# class again replaces its
factory. Exporting another C# class under a name already taken is refused, and so is a name that a type of the
model's package has, such as a C++ class that the package exports.

## HLA FOM models

The C# code of a FOM is made in the same way, from the FOM's XML files. Every FOM shares some HLA types: the root
object class, and an optional type for each basic type. These shared types are not in the model's assembly. They are
in `Sen.Hla.dll`, in the namespace `Sen.Hla`. An installed Sen has this file beside `Sen.dll`, and every FOM model's
assembly references it.

## What is not for you

The generated code also calls types of `Sen.dll` that your own code never needs, such as the readers and writers of
the format in which Sen sends values. They are in the namespace `Sen.Impl`, as the C++ ones are in `sen::impl`. They
are public only because each model is compiled into an assembly of its own. They are marked to be hidden from an
editor's completion, as are the generated members that only they use, such as `ReadFrom` and `WriteTo` on a struct.

## Types

| STL | C# |
| --- | --- |
| `bool` | `bool` |
| `u8`, `i16`, `u16`, `i32`, `u32`, `i64`, `u64` | `byte`, `short`, `ushort`, `int`, `uint`, `long`, `ulong` |
| `f32`, `f64` | `float`, `double` |
| `string` | `string` or `Sen.Utf8Ref`, see below |
| `Duration`, `TimeStamp` | `Sen.Duration`, `Sen.TimeStamp`; a `TimeSpan` converts to a `Duration` without a cast, wherever a `Duration` is taken |
| an enumeration | an `enum` with the same storage type |
| a struct | a `readonly struct` with a field for each STL field, and a constructor |
| a variant | a `readonly struct` with `Kind`, a member for each alternative and `From<Alternative>(value)`; an alternative is named after its type, as `I32` or a struct's name, and when two alternatives have the same type, each name also has the alternative's key |
| an optional | a `readonly struct` with `HasValue` and `Value`, built with `new Name(value)`; `default` is the empty one |
| a sequence | a `readonly struct` that is an `IReadOnlyList` of its elements, with `ToArray()`, built with `new Name(array)`; a bounded one has `MaxCount` |
| an alias | the type it names, wherever it is used |
| a quantity | a `readonly struct` with `Value`, and its `Unit` and its limits as constants |

Every struct, variant, optional, sequence and quantity compares by value, with `==` and `Equals`.

A string is a `string` in these places: a method's arguments and its answer, the value of a request, the value that a
change handler receives, a property of your own object, the static values a constructor takes, the members of
`Statics`, and the arguments of the method that raises an event. Everywhere else, as in a property of an object you
read and an event's arguments in a handler, it is a `Sen.Utf8Ref`. A `string` converts to a `Utf8Ref` without a
cast. [The cycle and the values you read](cycle.md#strings) says how long a `Utf8Ref` is valid.

A quantity converts from its number without a cast: where a quantity `Speed` is expected, `new Speed(800.0)` and
`800.0` both work. Reading the number back is `.Value`.
