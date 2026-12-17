using System;
using System.Collections.Generic;
using System.IO;
using System.Threading.Tasks;
using SchoolModel;
using Sen;

namespace Classrooms;

// Tutorial 7: a C# classroom whose addStudents builds and publishes students, beside a C++ one in another process.
// A client calls both, reads the students through the class they extend, and follows their activity, a variant.
// Start the C++ side first, with `sen run cpp_side.yaml`.
internal static class Program
{
    private static int Main()
    {
        var yaml = Path.Combine(AppContext.BaseDirectory, "csharp_side.yaml");
        using var config = KernelConfig.FromYamlFile(yaml);
        // --8<-- [start:export]
        // C++: SEN_EXPORT_CLASS(ClassroomImpl). The YAML names it school_model.ClassroomImpl: the model's package and
        // this class's name.
        config.Link<SchoolModel.Package>()
              .Classroom.Export<ClassroomImpl>((name, statics) => new ClassroomImpl(name, statics.StudentsBus));
        // --8<-- [end:export]
        config.Add(new Teacher("client"));
        using var kernel = Kernel.Create(config);
        return kernel.Run();
    }
}

// C++: class ClassroomImpl: public school_model::ClassroomBase, as school_cpp writes it.
// --8<-- [start:classroom]
// The primary constructor takes the name, then studentsBus, the property school.stl marks [static].
internal sealed class ClassroomImpl(string name, string studentsBus) : Classroom.Base(name, studentsBus)
{
    private readonly List<StudentImpl> _students = [];
    private Source _bus;

    // C++: void registered(sen::kernel::RegistrationApi& api) override. Runs when its pipeline registers it.
    protected override void Registered(RunContext context)
    {
        _bus = context.Source(StudentsBus);
    }

    // C++: uint32_t addStudentsImpl(uint32_t count) override. The body runs on the thread of the build entry that
    // built the classroom, which is where its students are built and published, in one batch.
    protected override uint AddStudentsImpl(uint count)
    {
        List<StudentImpl> added = [];
        for (uint i = 0; i < count; i++)
        {
            var number = _students.Count + added.Count + 1;
            added.Add(new StudentImpl($"{Name}.student{number}", $"Student {number}"));
        }
        _bus.Add(added);
        _students.AddRange(added);
        return (uint)_students.Count;
    }
}
// --8<-- [end:classroom]

// C++: class StudentImpl: public school_model::StudentBase<PersonImpl>. Student extends Person in the STL, so
// Student.Base has the members of both: fullName is Person's, and AskImpl is the body of Person's ask.
// --8<-- [start:student]
internal sealed class StudentImpl : Student.Base
{
    internal StudentImpl(string name, string fullName)
        : base(name, fullName)
    {
        Activity = Activity.FromResting(new Resting(default(TimeStamp)));
    }

    // C++: void update(sen::kernel::RunApi& runApi) override. Kind says which alternative the variant holds, and
    // only that one is meaningful, as with std::get_if.
    protected override void Update(RunContext context)
    {
        if (Activity.Kind != Activity.Kinds.Working)
        {
            return;
        }
        var working = Activity.Working;
        Activity = working.Progress >= 1.0f
                       ? Activity.FromResting(new Resting(context.Time))
                       : Activity.FromWorking(new Working(working.Task, working.Progress + 0.1f));
    }

    protected override string AskImpl(string question) => $"{FullName} answers {question}";

    protected override bool StartTaskImpl(string task)
    {
        if (Activity.Kind == Activity.Kinds.Working)
        {
            return false;
        }
        Activity = Activity.FromWorking(new Working(task, 0.0f));
        return true;
    }
}
// --8<-- [end:student]

// Calls both classrooms and follows one student of each; neither tells it which language built them.
internal sealed class Teacher(string name)
    : Component(name, new ComponentOptions { Group = 4, CycleTime = TimeSpan.FromMilliseconds(50) })
{
    private const uint PerRoom = 2;
    private const string Question = "what is 2 + 2?";

    private static readonly Deadline Patience = Deadline.Of(TimeSpan.FromSeconds(5));

    private readonly Dictionary<string, string> _workedOn = new();
    private readonly HashSet<string> _rested = [];
    private readonly List<IDisposable> _watches = [];
    private Classroom.Subscription _classrooms;
    private Student.Subscription _students;
    private Person.Subscription _persons;

    // --8<-- [start:subscribe]
    protected override void OnRunStarting(RunContext context)
    {
        _classrooms = Classroom.Subscribe(context, "SELECT school_model.Classroom FROM examples.school");
        _students = Student.Subscribe(context, "SELECT school_model.Student FROM examples.school");
        // A query for a class selects the classes that extend it too.
        _persons = Person.Subscribe(context, "SELECT school_model.Person FROM examples.school");
    }
    // --8<-- [end:subscribe]

    // A throw from the body, such as a call whose deadline passed, fails the component and stops the kernel with
    // exit code 1.
    protected override async Task RunAsync(RunContext context)
    {
        Classroom cpp;
        Classroom csharp;
        while (!_classrooms.TryGet("cppRoom", out cpp) || !_classrooms.TryGet("csharpRoom", out csharp))
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: found {cpp.Name} and {csharp.Name}");
        await TeachAsync(context, cpp, csharp);
        Console.WriteLine($"{Name}: done");
        RequestStop(0);
    }

    protected override void OnRunEnded()
    {
        foreach (var watch in _watches)
        {
            watch.Dispose();
        }
    }

    // --8<-- [start:teach]
    private async Task TeachAsync(RunContext context, Classroom cpp, Classroom csharp)
    {
        Classroom[] rooms = [cpp, csharp];
        foreach (var room in rooms)
        {
            var holds = await room.AddStudentsAsync(PerRoom, Patience);
            Console.WriteLine($"{Name}: {room.Name}.addStudents({PerRoom}) = {holds}");
        }

        // A call is answered when the body returns; the students it built arrive with the classroom's commit.
        while (_persons.Count < rooms.Length * PerRoom)
        {
            await context.NextCycle();
        }
        Console.WriteLine($"{Name}: the Person query sees {_persons.Count} students");

        List<Student> firsts = [];
        foreach (var room in rooms)
        {
            if (!_students.TryGet($"{room.Name}.student1", out var student))
            {
                throw new InvalidOperationException($"{room.Name}.student1 is not among the students");
            }
            Console.WriteLine($"{Name}: {student.Name} is {student.FullName}, {Describe(student.Activity)}");
            firsts.Add(student);
        }

        // Listens before asking, so no change of activity can come before the handler. A change handler takes in
        // parameters, so the lambda declares their types.
        foreach (var student in firsts)
        {
            var studentName = student.Name;
            _watches.Add(student.OnActivityChanged((activity, info) =>
            {
                if (activity.Kind == Activity.Kinds.Working)
                {
                    _workedOn[studentName] = activity.Working.Task.ToString();
                }
                else if (_workedOn.ContainsKey(studentName))
                {
                    _rested.Add(studentName);
                }
            }));
        }
        foreach (var student in firsts)
        {
            var started = await student.StartTaskAsync("homework", Patience);
            Console.WriteLine($"{Name}: {student.Name}.startTask(homework) = {started}");
        }

        while (_rested.Count < firsts.Count)
        {
            await context.NextCycle();
        }
        foreach (var student in firsts)
        {
            Console.WriteLine($"{Name}: {student.Name} worked on {_workedOn[student.Name]}, then rested");
        }

        // ask is Person's method, called on a Student.
        foreach (var student in firsts)
        {
            var answer = await student.AskAsync(Question, Patience);
            Console.WriteLine($"{Name}: {student.Name} says: {answer}");
        }
    }
    // --8<-- [end:teach]

    // --8<-- [start:describe]
    private static string Describe(Activity activity) =>
        activity.Kind == Activity.Kinds.Working ? $"working on {activity.Working.Task}" : "resting";
    // --8<-- [end:describe]
}
