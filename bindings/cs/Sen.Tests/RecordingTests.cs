// === RecordingTests.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using NUnit.Framework;
using Sen.Interop;
using static Sen.Tests.KernelHarness;

namespace Sen.Tests
{
    // Reading a recording with no kernel. The recording is the one the C library's tests read, written by
    // sen_c_recording_writer (bindings/c/test/recording_fixture.cpp says what it holds): two objects of
    // sen_c_recorded's classes, alpha and beta, two keyframes, a property change, an event, a deletion and two
    // annotations, each a whole number of seconds after the start.
    [TestFixture]
    public sealed class RecordingTests
    {
        private const long Start = 1700000000L;

        private string folder_;
        private string path_;

        private static TimeStamp At(long secondsAfterStart)
        {
            return new TimeStamp((Start + secondsAfterStart) * 1000000000L);
        }

        private static IReadOnlyDictionary<string, object> Map(object value)
        {
            Assert.That(value, Is.InstanceOf<IReadOnlyDictionary<string, object>>());
            return (IReadOnlyDictionary<string, object>)value;
        }

        private static IReadOnlyList<object> List(object value)
        {
            Assert.That(value, Is.InstanceOf<IReadOnlyList<object>>());
            return (IReadOnlyList<object>)value;
        }

        [OneTimeSetUp]
        public void WriteTheRecording()
        {
            string writer = Environment.GetEnvironmentVariable("SEN_TEST_RECORDING_WRITER");
            Assert.That(writer, Is.Not.Null.And.Not.Empty, "SEN_TEST_RECORDING_WRITER names the program that writes it");
            folder_ = Path.Combine(Path.GetTempPath(), "sen_cs_recording_" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(folder_);
            using (Process process = Process.Start(new ProcessStartInfo(writer, "\"" + folder_ + "\"")
                                                   {
                                                       UseShellExecute = false,
                                                       RedirectStandardError = true
                                                   }))
            {
                // Read while the writer runs, so the bound on its exit holds whatever it writes to stderr.
                Task<string> errors = process.StandardError.ReadToEndAsync();
                if (!process.WaitForExit((int)Patience.TotalMilliseconds))
                {
                    process.Kill();
                    Assert.Fail("the recording writer did not finish within " + Patience);
                }
                Assert.That(errors.Wait(Patience), Is.True, "the writer's stderr did not close");
                Assert.That(process.ExitCode, Is.EqualTo(0), errors.Result);
            }
            path_ = Path.Combine(folder_, "recorded");
        }

        [OneTimeTearDown]
        public void RemoveTheRecording()
        {
            if (folder_ != null && Directory.Exists(folder_))
            {
                Directory.Delete(folder_, true);
            }
        }

        // Opening refuses a null path, a folder that is not there, and a folder that holds no recording.
        [Test]
        public void OpeningRefusesAMissingFolderAndOneThatIsNotARecording()
        {
            Assert.Throws<ArgumentNullException>(() => Recording.Open(null));
            Assert.Throws<DirectoryNotFoundException>(() => Recording.Open(Path.Combine(folder_, "missing")));
            SenException refused = Assert.Throws<SenException>(() => Recording.Open(folder_));
            Assert.That(refused.Kind, Is.EqualTo(SenErrorKind.Refused));
        }

        // The summary gives the first and last times and counts the keyframes, objects, annotations and indexed objects
        // that were written.
        [Test]
        public void TheSummaryCountsWhatWasWritten()
        {
            using (Recording recording = Recording.Open(path_))
            {
                RecordingSummary summary = recording.Summary;
                Assert.That(recording.Path, Is.EqualTo(path_));
                Assert.That(summary.FirstTime, Is.EqualTo(At(0)));
                Assert.That(summary.LastTime, Is.EqualTo(At(5)));
                Assert.That(summary.KeyframeCount, Is.EqualTo(2u));
                Assert.That(summary.ObjectCount, Is.EqualTo(2u));
                Assert.That(summary.AnnotationCount, Is.EqualTo(4u));
                Assert.That(summary.IndexedObjectCount, Is.EqualTo(2u));
                Assert.That(summary.TypeCount, Is.GreaterThan(0u));
            }
        }

        // The entries come in the order and at the times they were written, each of its kind and naming its object.
        [Test]
        public void TheEntriesComeInOrderEachOfItsKind()
        {
            using (Recording recording = Recording.Open(path_))
            {
                List<RecordingEntry> entries = recording.Entries().ToList();
                Assert.That(entries.Select(e => e.GetType()),
                            Is.EqualTo(new[]
                            {
                                typeof(CreationEntry), typeof(CreationEntry), typeof(KeyframeEntry),
                                typeof(PropertyChangeEntry), typeof(EventEntry), typeof(DeletionEntry),
                                typeof(KeyframeEntry)
                            }));
                Assert.That(entries.Select(e => e.Time), Is.EqualTo(new[] { At(0), At(0), At(1), At(2), At(3), At(4), At(5) }));

                ObjectId alpha = ((CreationEntry)entries[0]).Snapshot.ObjectId;
                ObjectId beta = ((CreationEntry)entries[1]).Snapshot.ObjectId;
                Assert.That(alpha, Is.Not.EqualTo(beta));
                Assert.That(((PropertyChangeEntry)entries[3]).ObjectId, Is.EqualTo(alpha));
                Assert.That(((EventEntry)entries[4]).ObjectId, Is.EqualTo(alpha));
                Assert.That(((DeletionEntry)entries[5]).ObjectId, Is.EqualTo(beta));
            }
        }

        // A snapshot reads every kind of value by its property's name, and refuses a name its class does not have.
        [Test]
        public void ASnapshotReadsEveryKindOfValueByName()
        {
            using (Recording recording = Recording.Open(path_))
            {
                ObjectSnapshot alpha = ((CreationEntry)recording.Entries().First()).Snapshot;
                Assert.That(alpha.Name, Is.EqualTo("alpha"));
                Assert.That(alpha.Session, Is.EqualTo("local"));
                Assert.That(alpha.Bus, Is.EqualTo("recorded"));
                Assert.That(alpha.ClassName, Is.EqualTo("sen_c_recorded.Recorded"));

                Assert.That(alpha["mode"], Is.EqualTo("busy"), "an enum, as its enumerator's name");
                IReadOnlyDictionary<string, object> where = Map(alpha["where"]);
                Assert.That(where["x"], Is.EqualTo(1.5));
                Assert.That(where["y"], Is.EqualTo(-2.0));
                IReadOnlyDictionary<string, object> reading = Map(alpha["reading"]);
                Assert.That(reading["type"], Is.EqualTo("string"));
                Assert.That(reading["value"], Is.EqualTo("hot"));
                Assert.That(List(alpha["samples"]), Is.EqualTo(new object[] { (ushort)3, (ushort)5, (ushort)8 }));
                Assert.That(alpha["note"], Is.Null, "an optional with no value");
                Assert.That(alpha["height"], Is.TypeOf<float>().And.EqualTo(12.5f), "a quantity, as its number");
                Assert.That(alpha["armed"], Is.EqualTo(true));
                Assert.That(alpha["tilt"], Is.TypeOf<short>().And.EqualTo((short)-7));
                Assert.That(alpha["serial"], Is.TypeOf<ulong>().And.EqualTo(18000000000000000000UL));
                Assert.That(alpha["label"], Is.EqualTo("alpha"));
                Assert.That(alpha["stamp"], Is.EqualTo(At(42)));
                Assert.That(alpha["elapsed"], Is.EqualTo(Duration.FromSeconds(1.25)));

                Assert.That(alpha.TryGetValue("nothing", out object none), Is.False);
                Assert.That(none, Is.Null);
                KeyNotFoundException thrown = Assert.Throws<KeyNotFoundException>(() => _ = alpha["nothing"]);
                Assert.That(thrown.Message, Does.Contain("nothing").And.Contain("sen_c_recorded.Recorded"));
            }
        }

        // A snapshot of an object of a child class lists its parent's properties first, then its own.
        [Test]
        public void AChildsSnapshotListsItsParentsPropertiesFirst()
        {
            using (Recording recording = Recording.Open(path_))
            {
                KeyframeEntry keyframe = recording.Entries().OfType<KeyframeEntry>().First();
                Assert.That(keyframe.Snapshots.Select(s => s.Name), Is.EquivalentTo(new[] { "alpha", "beta" }));
                ObjectSnapshot beta = keyframe.Snapshots.Single(s => s.Name == "beta");
                Assert.That(beta.ClassName, Is.EqualTo("sen_c_recorded.RecordedChild"));
                Assert.That(beta.PropertyNames,
                            Is.EqualTo(new[]
                            {
                                "mode", "where", "reading", "samples", "note", "height", "armed", "tilt", "serial", "label",
                                "stamp", "elapsed", "extra"
                            }));
                Assert.That(beta["mode"], Is.EqualTo("idle"));
                IReadOnlyDictionary<string, object> reading = Map(beta["reading"]);
                Assert.That(reading["type"], Is.EqualTo("f64"));
                Assert.That(reading["value"], Is.EqualTo(2.5));
                Assert.That(beta["note"], Is.EqualTo("spare"));
                Assert.That(List(beta["samples"]), Is.Empty);
                Assert.That(beta["extra"], Is.TypeOf<uint>().And.EqualTo(77u));
            }
        }

        // A property change reads its name and value, read once and kept, and an event its name and arguments.
        [Test]
        public void APropertyChangeAndAnEventReadByName()
        {
            using (Recording recording = Recording.Open(path_))
            {
                List<RecordingEntry> entries = recording.Entries().ToList();
                PropertyChangeEntry change = (PropertyChangeEntry)entries[3];
                Assert.That(change.Name, Is.EqualTo("label"));
                Assert.That(change.Value, Is.EqualTo("relabelled"));
                Assert.That(change.Value, Is.SameAs(change.Value), "read once and kept");

                EventEntry moved = (EventEntry)entries[4];
                Assert.That(moved.Name, Is.EqualTo("moved"));
                Assert.That(moved.Args.Count, Is.EqualTo(2));
                Assert.That(Map(moved.Args[0])["x"], Is.EqualTo(3.0));
                Assert.That(Map(moved.Args[0])["y"], Is.EqualTo(4.0));
                Assert.That(moved.Args[1], Is.EqualTo("north"));

                ObjectSnapshot last = ((KeyframeEntry)entries[6]).Snapshots.Single();
                Assert.That(last["label"], Is.EqualTo("relabelled"));
            }
        }

        // A list, a map and the property names read from a snapshot cannot be changed.
        [Test]
        public void AValueReadByNameCannotBeChanged()
        {
            using (Recording recording = Recording.Open(path_))
            {
                ObjectSnapshot alpha = ((CreationEntry)recording.Entries().First()).Snapshot;
                Assert.That(((ICollection<object>)alpha["samples"]).IsReadOnly, Is.True);
                Assert.That(((ICollection<KeyValuePair<string, object>>)alpha["where"]).IsReadOnly, Is.True);
                Assert.That(((ICollection<string>)alpha.PropertyNames).IsReadOnly, Is.True);
            }
        }

        // A cursor starts before the first entry, walks every entry, and stays at its end once there.
        [Test]
        public void ACursorStartsWithNoEntryAndStaysAtItsEnd()
        {
            using (Recording recording = Recording.Open(path_))
            using (RecordingCursor cursor = recording.OpenCursor())
            {
                Assert.That(cursor.AtStart, Is.True);
                Assert.That(cursor.Entry, Is.Null);
                int entries = 0;
                while (cursor.Advance())
                {
                    entries++;
                    Assert.That(cursor.AtStart, Is.False);
                }
                Assert.That(entries, Is.EqualTo(7));
                Assert.That(cursor.AtEnd, Is.True);
                Assert.That(cursor.Entry, Is.InstanceOf<EndEntry>());
                Assert.That(cursor.Advance(), Is.False, "a cursor at its end stays there");
                Assert.That(cursor.AtEnd, Is.True);
            }
        }

        // The indexes list the objects and keyframes, start a cursor at a keyframe or over one object's entries, and
        // refuse an index of another recording.
        [Test]
        public void TheIndexesStartCursorsAtAKeyframeAndOverOneObject()
        {
            using (Recording recording = Recording.Open(path_))
            {
                Assert.That(recording.IndexedObjects.Select(o => o.Name), Is.EquivalentTo(new[] { "alpha", "beta" }));
                IndexedObject alpha = recording.IndexedObjects.Single(o => o.Name == "alpha");
                Assert.That(alpha.ClassName, Is.EqualTo("sen_c_recorded.Recorded"));
                Assert.That(alpha.Session, Is.EqualTo("local"));
                Assert.That(alpha.Bus, Is.EqualTo("recorded"));
                Assert.That(recording.IndexedObjects, Is.SameAs(recording.IndexedObjects), "read once");

                IReadOnlyList<IndexedKeyframe> keyframes = recording.IndexedKeyframes;
                Assert.That(keyframes.Select(k => k.Time), Is.EqualTo(new[] { At(1), At(5) }));
                Assert.That(recording.FindNearestKeyframe(At(2))?.Time, Is.EqualTo(At(1)));
                Assert.That(recording.FindNearestKeyframe(At(3))?.Time, Is.EqualTo(At(5)), "the later one on a tie");

                using (RecordingCursor cursor = recording.OpenCursor(keyframes[1]))
                {
                    Assert.That(cursor.Advance(), Is.True);
                    Assert.That(cursor.Entry, Is.InstanceOf<KeyframeEntry>());
                    Assert.That(cursor.Entry.Time, Is.EqualTo(At(5)));
                    Assert.That(cursor.Advance(), Is.False);
                }

                using (RecordingCursor cursor = recording.OpenCursor(alpha))
                {
                    List<RecordingEntry> entries = new List<RecordingEntry>();
                    while (cursor.Advance())
                    {
                        entries.Add(cursor.Entry);
                    }
                    Assert.That(entries.First(), Is.InstanceOf<CreationEntry>());
                    Assert.That(entries.OfType<PropertyChangeEntry>().Single().ObjectId, Is.EqualTo(alpha.ObjectId));
                    Assert.That(entries.OfType<EventEntry>().Single().ObjectId, Is.EqualTo(alpha.ObjectId));
                    Assert.That(entries.OfType<DeletionEntry>(), Is.Empty);
                }

                Assert.Throws<ArgumentException>(() => recording.OpenCursor(default(IndexedKeyframe)));
                using (Recording other = Recording.Open(path_))
                {
                    Assert.Throws<ArgumentException>(() => recording.OpenCursor(other.IndexedKeyframes[0]));
                    Assert.Throws<ArgumentException>(() => recording.OpenCursor(other.IndexedObjects[0]));
                }
            }
        }

        // Annotations read in time order with their types, an enum value with no enumerator and a quantity above its
        // maximum read as recorded.
        [Test]
        public void AnnotationsReadWithTheirTypes()
        {
            using (Recording recording = Recording.Open(path_))
            {
                List<AnnotationEntry> annotations = recording.Annotations().ToList();
                Assert.That(annotations.Select(a => a.Time), Is.EqualTo(new[] { At(2), At(3), At(4), At(4) }));
                Assert.That(annotations[0].Type, Is.EqualTo("f64"));
                Assert.That(annotations[0].Value, Is.EqualTo(0.5));
                Assert.That(annotations[1].Type, Is.EqualTo("sen_c_recorded.Point"));
                Assert.That(Map(annotations[1].Value)["x"], Is.EqualTo(7.0));
                Assert.That(Map(annotations[1].Value)["y"], Is.EqualTo(8.0));

                // An enum value with no enumerator, inside a variant: the alternative keeps its name, the value its number.
                Assert.That(annotations[2].Type, Is.EqualTo("sen_c_recorded.Choice"));
                IReadOnlyDictionary<string, object> choice = Map(annotations[2].Value);
                Assert.That(choice["type"], Is.EqualTo("sen_c_recorded.Mode"));
                Assert.That(choice["value"], Is.TypeOf<byte>().And.EqualTo((byte)7));
                // A quantity above its maximum, as recorded.
                Assert.That(annotations[3].Value, Is.TypeOf<float>().And.EqualTo(500.0f));
            }
        }

        // The recorded types are listed in order and each is described, a class with its parents; a type not recorded
        // is not.
        [Test]
        public void TheTypesAreListedAndDescribed()
        {
            using (Recording recording = Recording.Open(path_))
            {
                RecordedTypes types = recording.Types;
                Assert.That(types.Names, Is.Ordered.Using((IComparer<string>)StringComparer.Ordinal));
                Assert.That(types.Count, Is.EqualTo(types.Names.Count));
                Assert.That(types.Contains("sen_c_recorded.Point"), Is.True);
                Assert.That(types.Contains("sen_c_recorded.Missing"), Is.False);

                IReadOnlyDictionary<string, object> child = types.Describe("sen_c_recorded.RecordedChild");
                Assert.That(child["qualifiedName"], Is.EqualTo("sen_c_recorded.RecordedChild"));
                IReadOnlyDictionary<string, object> data = Map(child["data"]);
                Assert.That(data["type"], Is.EqualTo("sen.kernel.ClassTypeSpec"));
                Assert.That(List(Map(data["value"])["parents"]), Is.EqualTo(new object[] { "sen_c_recorded.Recorded" }));
                Assert.That(types.Describe("sen_c_recorded.Missing"), Is.Null);
                Assert.That(types.DescribeAll().Count, Is.EqualTo(types.Count));
            }
        }

        // Disposing the recording ends its cursors and the values not yet read, which throw ObjectDisposedException.
        [Test]
        public void DisposingTheRecordingEndsItsCursorsAndItsValues()
        {
            Recording recording = Recording.Open(path_);
            RecordingCursor cursor = recording.OpenCursor();
            PropertyChangeEntry change = null;
            while (change == null && cursor.Advance())
            {
                change = cursor.Entry as PropertyChangeEntry;
            }
            Assert.That(change, Is.Not.Null);

            recording.Dispose();
            Assert.Throws<ObjectDisposedException>(() => cursor.Advance());
            Assert.Throws<ObjectDisposedException>(() => _ = change.Value);
            Assert.Throws<ObjectDisposedException>(() => _ = recording.Types);
            Assert.Throws<ObjectDisposedException>(() => recording.OpenCursor());
            cursor.Dispose();
            recording.Dispose();
        }

        // One recording is read whole on several threads at once, each reading every entry.
        [Test]
        public void OneRecordingIsReadOnSeveralThreadsAtOnce()
        {
            using (Recording recording = Recording.Open(path_))
            {
                Task<int>[] readers = Enumerable.Range(0, 4)
                                                .Select(_ => Task.Run(() =>
                                                {
                                                    int read = 0;
                                                    for (int round = 0; round < 20; round++)
                                                    {
                                                        foreach (RecordingEntry entry in recording.Entries())
                                                        {
                                                            if (entry is CreationEntry creation)
                                                            {
                                                                Assert.That(creation.Snapshot["label"], Is.Not.Null);
                                                            }
                                                            read++;
                                                        }
                                                    }
                                                    return read;
                                                }))
                                                .ToArray();
                Assert.That(Task.WaitAll(readers, Patience), Is.True,
                            readers.Count(r => r.IsCompleted) + " of " + readers.Length + " readers finished within "
                            + Patience);
                Assert.That(readers.Select(r => r.Result), Is.All.EqualTo(7 * 20));
            }
        }
    }
}
