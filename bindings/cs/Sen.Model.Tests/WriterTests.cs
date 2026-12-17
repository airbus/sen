// === WriterTests.cs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using NUnit.Framework;
using TestWriters;
using Sen.Impl;

namespace Sen.Model.Tests
{
    // The generated writers. Each value is requested from C#, decoded at the C library by Sen's own reader, staged by
    // the generated setter of a C++ object built from the package alone, and read back from the row: a writer that
    // drops, repeats or reorders bytes gives bytes Sen refuses or a value that reads back otherwise. What is read back
    // is compared with text written here by hand, so no writer and no constructor takes part in the comparison.
    [TestFixture]
    public sealed class WriterTests
    {
        // Every construct requested from C# through a kernel reads back from the C++ object's row as asked.
        [Test]
        [Timeout(120000)]
        public void EveryConstructRequestedFromCSharpReadsBackAsAsked()
        {
            ConstructsRequester requester = new ConstructsRequester("requester");
            KernelRun.Run(Yaml(), requester, requester.WaitUntilDone, requester.Describe);

            Assert.That(requester.Failure, Is.Null, requester.Failure);
            Assert.That(requester.ReadBack, Is.EqualTo(ExpectedText));
        }

        // Each value reads back from the bytes its own writer wrote, without a kernel: every value asked above, and
        // the cases a request cannot show, an absent optional and an array nobody built.
        [Test]
        public void EachValueReadsBackFromTheBytesItsWriterWrote()
        {
            Assert.Multiple(() =>
            {
                Assert.That(Text(RoundTrip<Point>(Asked.Point.WriteTo, Point.ReadFrom)), Is.EqualTo(Expected("point")));
                Assert.That(Text(RoundTrip<Circle>(Asked.Circle.WriteTo, Circle.ReadFrom)),
                            Is.EqualTo(Expected("circle")));
                Assert.That(Text(RoundTrip<Label>(Asked.Label.WriteTo, Label.ReadFrom)), Is.EqualTo(Expected("label")));
                Assert.That(Text(RoundTrip<Figure>(Asked.Figure.WriteTo, Figure.ReadFrom)),
                            Is.EqualTo(Expected("figure")));
                Assert.That(Text(RoundTrip<Scalar>(Asked.Scalar.WriteTo, Scalar.ReadFrom)),
                            Is.EqualTo(Expected("scalar")));
                Assert.That(Text(RoundTrip<Scalar>(Asked.Toggle.WriteTo, Scalar.ReadFrom)),
                            Is.EqualTo(Expected("toggle")));
                Assert.That(Text(RoundTrip<Track>(Asked.Track.WriteTo, Track.ReadFrom)), Is.EqualTo(Expected("track")));
                Assert.That(Text(RoundTrip<Names>(Asked.Names.WriteTo, Names.ReadFrom)), Is.EqualTo(Expected("names")));
                Assert.That(Text(RoundTrip<Lines>(Asked.Lines.WriteTo, Lines.ReadFrom)), Is.EqualTo(Expected("lines")));
                Assert.That(Text(RoundTrip<Flags>(Asked.Flags.WriteTo, Flags.ReadFrom)), Is.EqualTo(Expected("flags")));
                Assert.That(Text(RoundTrip<Colours>(Asked.Colours.WriteTo, Colours.ReadFrom)),
                            Is.EqualTo(Expected("colours")));
                Assert.That(Text(RoundTrip<Figures>(Asked.Figures.WriteTo, Figures.ReadFrom)),
                            Is.EqualTo(Expected("figures")));
                Assert.That(Text(RoundTrip<Triple>(Asked.Triple.WriteTo, Triple.ReadFrom)),
                            Is.EqualTo(Expected("triple")));
                Assert.That(Text(RoundTrip<Couple>(Asked.Couple.WriteTo, Couple.ReadFrom)),
                            Is.EqualTo(Expected("couple")));
                Assert.That(Text(RoundTrip<MaybeWords>(Asked.MaybeWords.WriteTo, MaybeWords.ReadFrom)),
                            Is.EqualTo(Expected("maybeWords")));

                Assert.That(Text(RoundTrip<MaybeCircle>(default(MaybeCircle).WriteTo, MaybeCircle.ReadFrom)),
                            Is.EqualTo("none"), "an absent optional is its presence byte alone");
                Assert.That(Text(RoundTrip<Triple>(default(Triple).WriteTo, Triple.ReadFrom)), Is.EqualTo("[0,0,0]"),
                            "an array nobody built is written as its count of defaults");
                Assert.That(Text(RoundTrip<Couple>(default(Couple).WriteTo, Couple.ReadFrom)), Is.EqualTo("[,]"),
                            "and so is one whose elements are held in an array");
            });
        }

        // A sequence refuses more elements than its bound, an array any count but its own, and a null is refused.
        [Test]
        public void ASequenceRefusesMoreThanItsBoundAndAnArrayAnyOtherCount()
        {
            Assert.That(new Names(new Utf8Ref[] { "1", "2", "3", "4" }).Count, Is.EqualTo(Names.MaxCount));
            Assert.Throws<ArgumentException>(() => new Names(new Utf8Ref[] { "1", "2", "3", "4", "5" }));
            Assert.Throws<ArgumentException>(() => new Track(new Point[9]));
            Assert.Throws<ArgumentException>(() => new Triple(new Metres[] { 1.0f, 2.0f }));
            Assert.Throws<ArgumentException>(() => new Couple(new Utf8Ref[] { "one", "two", "three" }));
            Assert.Throws<ArgumentNullException>(() => new Words(null));
        }

        // A string given from C# is its UTF-8 bytes, and compares with a string on either side, a null one included.
        [Test]
        public void AStringGivenFromCSharpIsItsUtf8()
        {
            Utf8Ref given = "d\u00fc";
            Assert.That(given.Span.ToArray(), Is.EqualTo(Encoding.UTF8.GetBytes("d\u00fc")));
            Assert.That(given == "d\u00fc", Is.True);
            Assert.That("d\u00fc" == given, Is.True, "a string on the left compares as one on the right");
            Assert.That(given.ToString(), Is.EqualTo("d\u00fc"));
            Assert.Throws<ArgumentNullException>(() => new Utf8Ref(null));

            string none = null;
            Assert.That(none == given, Is.False, "a null string compares, as it does on the right, and throws nothing");
            Assert.That(none != given, Is.True);
        }

        // The writer's package alone builds the object: a class with no methods and no checked property has a maker.
        private static string Yaml()
        {
            return "build:\n"
                   + "  - name: owner\n"
                   + "    group: 3\n"
                   + "    freqHz: 100\n"
                   + "    imports: ['" + KernelRun.Env("SEN_TEST_WRITERS") + "']\n"
                   + "    objects:\n"
                   + "      - class: test_writers.Constructs\n"
                   + "        name: constructs\n"
                   + "        bus: test.writers\n";
        }

        // A value's own WriteTo, bound to the value.
        private delegate void Writer(ref WireWriter wire);

        private delegate T Reader<T>(ref WireCursor wire);

        private static T RoundTrip<T>(Writer write, Reader<T> read)
        {
            WireWriter writer = new WireWriter(16);
            write(ref writer);
            byte[] bytes = writer.ToArray();
            WireCursor cursor = new WireCursor(bytes, 0, bytes.Length);
            T back = read(ref cursor);
            Assert.That(cursor.Remaining, Is.Zero, typeof(T).Name + ": bytes are left after the read");
            return back;
        }

        //--------------------------------------------------------------------------------------------------------------
        // Values as text, written field by field
        //--------------------------------------------------------------------------------------------------------------

        internal static string Text(Metres value)
        {
            return value.Value.ToString("R", CultureInfo.InvariantCulture);
        }

        internal static string Text(Point value)
        {
            return "(" + Text(value.X) + "," + Text(value.Y) + ")";
        }

        internal static string Text(Circle value)
        {
            return "(" + Text(value.X) + "," + Text(value.Y) + ";" + Text(value.Centre) + ";" + Text(value.Radius)
                   + ")";
        }

        internal static string Text(MaybeColour value)
        {
            return value.HasValue ? value.Value.ToString() : "none";
        }

        internal static string Text(Label value)
        {
            return "{" + value.Text.ToString() + "," + value.Shown + "," + Text(value.Tags) + "," + Text(value.Tint)
                   + "," + value.At.NanosecondsSinceEpoch + "," + value.Lasts.Nanoseconds + "}";
        }

        internal static string Text(Figure value)
        {
            switch (value.Kind)
            {
                case Figure.Kinds.Point:
                    return "point:" + Text(value.Point);
                case Figure.Kinds.Circle:
                    return "circle:" + Text(value.Circle);
                default:
                    return "key " + (uint)value.Kind;
            }
        }

        internal static string Text(Scalar value)
        {
            switch (value.Kind)
            {
                case Scalar.Kinds.U32:
                    return "u32:" + value.U32;
                case Scalar.Kinds.String:
                    return "string:" + value.String.ToString();
                case Scalar.Kinds.Bool:
                    return "bool:" + value.Bool;
                default:
                    return "key " + (uint)value.Kind;
            }
        }

        internal static string Text(Words value)
        {
            return Join(value, Utf8);
        }

        internal static string Text(Track value)
        {
            return Join(value, Text);
        }

        internal static string Text(Names value)
        {
            return Join(value, Utf8);
        }

        internal static string Text(Lines value)
        {
            return Join(value, Text);
        }

        internal static string Text(Flags value)
        {
            return Join(value, flag => flag ? "1" : "0");
        }

        internal static string Text(Colours value)
        {
            return Join(value, colour => colour.ToString());
        }

        internal static string Text(Figures value)
        {
            return Join(value, Text);
        }

        internal static string Text(Triple value)
        {
            return Join(value, Text);
        }

        internal static string Text(Couple value)
        {
            return Join(value, Utf8);
        }

        internal static string Text(MaybeWords value)
        {
            return value.HasValue ? Text(value.Value) : "none";
        }

        internal static string Text(MaybeCircle value)
        {
            return value.HasValue ? Text(value.Value) : "none";
        }

        // The elements of a sequence or an array, each as its text, in brackets.
        private static string Join<T>(IEnumerable<T> items, Func<T, string> text)
        {
            List<string> parts = new List<string>();
            foreach (T item in items)
            {
                parts.Add(text(item));
            }
            return "[" + string.Join(",", parts) + "]";
        }

        private static string Utf8(Utf8Ref value)
        {
            return value.ToString();
        }

        // What every request asks for, written out by hand: each unlike the property's default, so a request that never
        // landed shows, and in the form the Text helpers give a value read back.
        private static readonly string[] ExpectedLines =
        {
            "point (1.5,-2.25)",
            "circle (3,4;(5,6);7.5)",
            "label {lit,True,[a,bb],Blue,1234567890123,42}",
            "figure circle:(-1,-2;(-3,-4);0.5)",
            "scalar string:seven",
            "toggle bool:True",
            "shape point:(8,9)",
            "track [(1,2),(3,4),(5,6)]",
            "names [one,two,three,four]",
            "words [,x,\u00fcn\u00ef]",
            "lines [[a],[],[b,c]]",
            "flags [1,0,1,1]",
            "colours [Blue,Red]",
            "figures [point:(1,1),circle:(2,2;(3,3);4)]",
            "triple [1,2,3]",
            "couple [left,right]",
            "tint Green",
            "maybeWords [w]",
            "maybeCircle (10,11;(12,13);14)"
        };

        internal static readonly string ExpectedText = string.Join("\n", ExpectedLines);

        private static string Expected(string property)
        {
            foreach (string line in ExpectedLines)
            {
                if (line.StartsWith(property + " ", StringComparison.Ordinal))
                {
                    return line.Substring(property.Length + 1);
                }
            }
            throw new ArgumentException("no expected value for " + property, nameof(property));
        }

        // The values asked, built here; what they should read back as is ExpectedLines.
        internal static class Asked
        {
            internal static readonly Point Point = new Point(1.5f, -2.25f);
            internal static readonly Circle Circle = new Circle(3.0f, 4.0f, new Point(5.0f, 6.0f), 7.5f);
            internal static readonly Label Label = new Label(
                "lit", true, new Words(new Utf8Ref[] { "a", "bb" }), new MaybeColour(Colour.Blue),
                new TimeStamp(1234567890123L), new Duration(42L));
            internal static readonly Figure Figure =
                TestWriters.Figure.FromCircle(new Circle(-1.0f, -2.0f, new Point(-3.0f, -4.0f), 0.5f));
            internal static readonly Scalar Scalar = TestWriters.Scalar.FromString("seven");
            internal static readonly Scalar Toggle = TestWriters.Scalar.FromBool(true);
            internal static readonly Figure Shape = TestWriters.Figure.FromPoint(new Point(8.0f, 9.0f));
            internal static readonly Track Track =
                new Track(new[] { new Point(1.0f, 2.0f), new Point(3.0f, 4.0f), new Point(5.0f, 6.0f) });
            internal static readonly Names Names = new Names(new Utf8Ref[] { "one", "two", "three", "four" });
            internal static readonly Words Words = new Words(new Utf8Ref[] { string.Empty, "x", "\u00fcn\u00ef" });
            internal static readonly Lines Lines = new Lines(new[]
            {
                new Words(new Utf8Ref[] { "a" }), new Words(new Utf8Ref[0]), new Words(new Utf8Ref[] { "b", "c" })
            });
            internal static readonly Flags Flags = new Flags(new[] { true, false, true, true });
            internal static readonly Colours Colours = new Colours(new[] { Colour.Blue, Colour.Red });
            internal static readonly Figures Figures = new Figures(new[]
            {
                TestWriters.Figure.FromPoint(new Point(1.0f, 1.0f)),
                TestWriters.Figure.FromCircle(new Circle(2.0f, 2.0f, new Point(3.0f, 3.0f), 4.0f))
            });
            internal static readonly Triple Triple = new Triple(new Metres[] { 1.0f, 2.0f, 3.0f });
            internal static readonly Couple Couple = new Couple(new Utf8Ref[] { "left", "right" });
            internal static readonly MaybeColour Tint = new MaybeColour(Colour.Green);
            internal static readonly MaybeWords MaybeWords = new MaybeWords(new Words(new Utf8Ref[] { "w" }));
            internal static readonly MaybeCircle MaybeCircle =
                new MaybeCircle(new Circle(10.0f, 11.0f, new Point(12.0f, 13.0f), 14.0f));
        }
    }

    // Asks for every value once the object is there, then reads its row each cycle until the row shows them all.
    internal sealed class ConstructsRequester : TestComponent
    {
        private const int RowsBeforeAsking = 3;
        private const string Query = "SELECT test_writers.Constructs FROM test.writers";

        private readonly object lock_ = new object();
        private readonly List<KeyValuePair<string, Task<RequestOutcome>>> asked_ =
            new List<KeyValuePair<string, Task<RequestOutcome>>>();
        private Constructs.Subscription constructs_;
        private string readBack_;
        private int cyclesWithTheObject_;
        private int cycles_;

        internal ConstructsRequester(string name)
            : base(name, 4U)
        {
        }

        internal string ReadBack { get { lock (lock_) { return readBack_; } } }

        internal override string Describe()
        {
            lock (lock_)
            {
                return cycles_ + " cycles, " + cyclesWithTheObject_ + " with the object, " + asked_.Count
                       + " request(s), last read back:\n" + readBack_
                       + (Failure == null ? string.Empty : "\nfailed: " + Failure);
            }
        }

        protected override void OnRunStarting(RunContext context)
        {
            constructs_ = Constructs.Subscribe(context, Query);
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                lock (lock_)
                {
                    cycles_++;
                    if (constructs_.Count != 1)
                    {
                        return;
                    }
                    cyclesWithTheObject_++;
                    if (asked_.Count == 0)
                    {
                        if (cyclesWithTheObject_ >= RowsBeforeAsking)
                        {
                            Ask(constructs_.Objects[0]);
                        }
                        return;
                    }
                    Watch();
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        private void Ask(Constructs handle)
        {
            Deadline deadline = TestOptions.CallDeadline;
            Ask("point", handle.SetNextPointAsync(WriterTests.Asked.Point, deadline));
            Ask("circle", handle.SetNextCircleAsync(WriterTests.Asked.Circle, deadline));
            Ask("nothing", handle.SetNextNothingAsync(default(Nothing), deadline));
            Ask("label", handle.SetNextLabelAsync(WriterTests.Asked.Label, deadline));
            Ask("figure", handle.SetNextFigureAsync(WriterTests.Asked.Figure, deadline));
            Ask("scalar", handle.SetNextScalarAsync(WriterTests.Asked.Scalar, deadline));
            Ask("toggle", handle.SetNextToggleAsync(WriterTests.Asked.Toggle, deadline));
            Ask("shape", handle.SetNextShapeAsync(WriterTests.Asked.Shape, deadline));
            Ask("track", handle.SetNextTrackAsync(WriterTests.Asked.Track, deadline));
            Ask("names", handle.SetNextNamesAsync(WriterTests.Asked.Names, deadline));
            Ask("words", handle.SetNextWordsAsync(WriterTests.Asked.Words, deadline));
            Ask("lines", handle.SetNextLinesAsync(WriterTests.Asked.Lines, deadline));
            Ask("flags", handle.SetNextFlagsAsync(WriterTests.Asked.Flags, deadline));
            Ask("colours", handle.SetNextColoursAsync(WriterTests.Asked.Colours, deadline));
            Ask("figures", handle.SetNextFiguresAsync(WriterTests.Asked.Figures, deadline));
            Ask("triple", handle.SetNextTripleAsync(WriterTests.Asked.Triple, deadline));
            Ask("couple", handle.SetNextCoupleAsync(WriterTests.Asked.Couple, deadline));
            Ask("tint", handle.SetNextTintAsync(WriterTests.Asked.Tint, deadline));
            Ask("maybeWords", handle.SetNextMaybeWordsAsync(WriterTests.Asked.MaybeWords, deadline));
            Ask("maybeCircle", handle.SetNextMaybeCircleAsync(WriterTests.Asked.MaybeCircle, deadline));
        }

        private void Ask(string property, Task<RequestOutcome> request)
        {
            asked_.Add(new KeyValuePair<string, Task<RequestOutcome>>(property, request));
        }

        private void Watch()
        {
            foreach (KeyValuePair<string, Task<RequestOutcome>> request in asked_)
            {
                if (!request.Value.IsCompleted)
                {
                    return;
                }
                if (request.Value.Status != TaskStatus.RanToCompletion)
                {
                    Fail(request.Key + " ended " + request.Value.Status + ": " + request.Value.Exception);
                    return;
                }
                if (!request.Value.Result.Accepted)
                {
                    Fail(request.Key + " was refused: " + request.Value.Result.Message);
                    return;
                }
            }
            readBack_ = Text(constructs_.Rows[0]);
            if (readBack_ == WriterTests.ExpectedText)
            {
                Done();
            }
        }

        private static string Text(Constructs.Row row)
        {
            return string.Join("\n", new[]
            {
                "point " + WriterTests.Text(row.Point), "circle " + WriterTests.Text(row.Circle),
                "label " + WriterTests.Text(row.Label), "figure " + WriterTests.Text(row.Figure),
                "scalar " + WriterTests.Text(row.Scalar), "toggle " + WriterTests.Text(row.Toggle),
                "shape " + WriterTests.Text(row.Shape), "track " + WriterTests.Text(row.Track),
                "names " + WriterTests.Text(row.Names), "words " + WriterTests.Text(row.Words),
                "lines " + WriterTests.Text(row.Lines), "flags " + WriterTests.Text(row.Flags),
                "colours " + WriterTests.Text(row.Colours), "figures " + WriterTests.Text(row.Figures),
                "triple " + WriterTests.Text(row.Triple), "couple " + WriterTests.Text(row.Couple),
                "tint " + WriterTests.Text(row.Tint), "maybeWords " + WriterTests.Text(row.MaybeWords),
                "maybeCircle " + WriterTests.Text(row.MaybeCircle)
            });
        }
    }
}
