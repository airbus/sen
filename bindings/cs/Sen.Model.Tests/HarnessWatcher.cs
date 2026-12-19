// === HarnessWatcher.cs ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Airfield;
using Netn;
using Rpr;

namespace Sen.Model.Tests
{
    // What a run asks of the watcher: the C++ watcher's static properties.
    internal sealed class HarnessSetup
    {
        internal ulong EntitiesInWorld { get; set; } = 60;
        internal ulong EntitiesVisible { get; set; } = 20;
        internal ulong NetnInWorld { get; set; } = 30;
        internal ulong NetnVisible { get; set; } = 10;
        internal ulong PublishHz { get; set; } = 30;
        internal ulong ReadHz { get; set; } = 60;
        internal ulong Cycles { get; set; } = 120;
        internal double MaxMissedFraction { get; set; } = 0.10;
        internal ulong Processes { get; set; } = 2;
        internal string Query { get; set; } = CppFleet.VisibleQuery;
        internal string NetnQuery { get; set; } =
            "SELECT netn.NETNAircraft FROM sim.air WHERE entityIdentifier.entityNumber = 1";
    }

    // The harness's watcher in C#: watcher.cpp through the generated rows. It walks both interests every cycle, checks
    // each row against what the fleet publishes and requests once; HarnessWatcherDocument.cs writes the run document.
    // Its cycles count from the first cycle with rows, since across processes the fleet is found after a time.
    internal sealed partial class HarnessWatcher : TestComponent
    {
        private const ulong RequestAfterRows = 5;
        private const double AcceptedSpeed = HarnessExpected.AcceptedSpeed;
        private const double OutOfRangeSpeed = 800.0;
        private const double OwnerRefusedSpeed = 600.0;

        // Asked of a second drone, each drone for a value of its own, so a request that reaches the other shows.
        private const double OtherAcceptedSpeed = 300.0;

        // watcher.cpp's describe and its owners' marks.
        private const string DescribePrefix = "described: ";
        private const string CppMark = " (c++)";
        private const string CsMark = " (c#)";

        private readonly object gate_ = new object();
        private readonly HarnessSetup setup_;
        private readonly Dictionary<ObjectId, ObjectSeen> objects_ = new Dictionary<ObjectId, ObjectSeen>();
        private readonly SortedDictionary<ulong, ProducerCounters> producers_ =
            new SortedDictionary<ulong, ProducerCounters>();
        private readonly List<long> cycleSamples_ = new List<long>();
        private readonly List<string> events_ = new List<string>();
        private readonly List<Task<RequestOutcome>> asked_ = new List<Task<RequestOutcome>>();
        private readonly List<bool> answered_ = new List<bool>();
        private readonly List<Task<string>> calls_ = new List<Task<string>>();
        private readonly List<string> expected_ = new List<string>();
        private readonly List<bool> callRead_ = new List<bool>();
        private readonly List<IDisposable> registrations_ = new List<IDisposable>();
        private readonly Dictionary<ObjectId, ArrivalsSeen> arrivals_ = new Dictionary<ObjectId, ArrivalsSeen>();
        private readonly List<ObjectId> registeredIds_ = new List<ObjectId>();
        private readonly AttributeCounters uniqueId_ = new AttributeCounters();
        private readonly AttributeCounters status_ = new AttributeCounters();
        private readonly AttributeCounters sourceUnit_ = new AttributeCounters();
        private readonly AttributeCounters embeddedUnitList_ = new AttributeCounters();
        private readonly AttributeCounters callsign_ = new AttributeCounters();
        private readonly AttributeCounters activity_ = new AttributeCounters();
        private readonly AttributeCounters route_ = new AttributeCounters();
        private readonly AttributeCounters destination_ = new AttributeCounters();
        private readonly AttributeCounters symbolId_ = new AttributeCounters();
        private Drone.Subscription drones_;
        private NETNAircraft.Subscription netn_;
        private long started_;
        private string loadAtStart_ = string.Empty;
        private ObjectId? candidateId_;
        private ObjectId? otherId_;
        private int candidate_ = -1;  // this cycle's rows, never kept past it
        private int other_ = -1;
        private bool requested_;
        private bool stopping_;
        private bool misrouted_;
        private ulong cycle_;
        private ulong requestCycle_;
        private ulong? visibleAt_;
        private ulong candidateSequence_;  // the sequence of the candidate's row this cycle
        private ulong? acceptedFirstRead_;
        private ulong? otherLastRead_;
        private ulong rowsRead_;
        private long lastWalk_;
        private long firstInstant_;
        private ulong rowsWithSpatialFP_;
        private ulong rowsWrongValue_;
        private ulong netnObjects_;
        private ulong netnRows_;
        private ulong accepted_;
        private ulong refusedByRange_;
        private ulong refusedByOwner_;
        private ulong refusedOtherwise_;
        private ulong failed_;
        private string firstRefusalText_ = string.Empty;
        private ulong answeredCpp_;
        private ulong answeredCs_;
        private ulong answeredWrong_;
        private ulong callsFailed_;
        private string firstWrong_ = string.Empty;
        private ulong eventsRegistered_;
        private ulong delivered_;
        private ulong gaps_;
        private ulong duplicates_;
        private ulong outOfOrder_;
        private ulong wrongArguments_;
        private ulong changesSeen_;
        private bool changeCarriedAccepted_;
        private string firstEventWrong_ = string.Empty;

        internal HarnessWatcher(string name, HarnessSetup setup)
            : base(name, new ComponentOptions
            {
                Group = 4U, CycleTime = new Duration(1000000000L / (long)setup.ReadHz)
            })
        {
            setup_ = setup;
        }

        internal bool Misrouted { get { lock (gate_) { return misrouted_; } } }

        internal override string Describe()
        {
            string failure = Failure;
            lock (gate_)
            {
                return cycle_ + " cycles counted, " + rowsRead_ + " rows, " + objects_.Count + " objects, "
                       + asked_.Count + " requests" + (failure == null ? string.Empty : ", failed: " + failure);
            }
        }

        // Each read with a sequence spread over one, an instant spread over a period or a mispaired stamp, and each
        // sequence that went back, as read; the first forty.
        internal string Events
        {
            get
            {
                lock (gate_)
                {
                    return events_.Count == 0 ? "none" : string.Join("\n", events_);
                }
            }
        }

        protected override void OnRunStarting(RunContext context)
        {
            drones_ = Drone.Subscribe(context, setup_.Query);
            netn_ = NETNAircraft.Subscribe(context, setup_.NetnQuery);
            started_ = Stopwatch.GetTimestamp();
            loadAtStart_ = ReadLoadAverage();
        }

        protected override void OnCycle(Cycle cycle)
        {
            try
            {
                lock (gate_)
                {
                    if (stopping_ || (cycle_ == 0 && drones_.Count == 0 && netn_.Count == 0))
                    {
                        return;
                    }
                    cycle_++;
                    long before = Stopwatch.GetTimestamp();

                    Walk();
                    WatchRequests();
                    CallAnswers();

                    if (cycle_ > 1)
                    {
                        cycleSamples_.Add(Nanoseconds(Stopwatch.GetTimestamp() - before));
                    }
                    if (cycle_ >= setup_.Cycles)
                    {
                        stopping_ = true;
                        Done();
                    }
                }
            }
            catch (Exception e)
            {
                Fail("the cycle threw: " + e);
            }
        }

        // The registrations end at the stop, on the runner, as C++'s guards do.
        protected override void OnRunEnded()
        {
            lock (gate_)
            {
                foreach (IDisposable registration in registrations_)
                {
                    registration.Dispose();
                }
                registrations_.Clear();
            }
        }

        private void Walk()
        {
            candidate_ = -1;
            other_ = -1;
            SortedDictionary<ulong, DrainExtremes> extremes = new SortedDictionary<ulong, DrainExtremes>();
            long now = Stopwatch.GetTimestamp();
            long sinceLast = lastWalk_ == 0 ? 0 : Nanoseconds(now - lastWalk_);
            lastWalk_ = now;

            ReadOnlySpan<Drone.Row> rows = drones_.Rows;
            ObjectList<Drone> handles = drones_.Objects;
            for (int i = 0; i < rows.Length; i++)
            {
                ObjectId id = handles[i].Id;
                RowOrigin origin;
                if (!ReadRow(rows[i].Spatial, rows[i].CommitTime, extremes, out origin, 'd', i))
                {
                    continue;
                }
                if (Account(id, origin, 'd', i))
                {
                    Counters(origin.Producer).Objects++;
                    Call(handles[i], rows[i].Model.ToString());
                    Listen(handles[i]);
                }
                if (!candidateId_.HasValue)
                {
                    candidateId_ = id;
                }
                else if (!otherId_.HasValue && id != candidateId_.Value)
                {
                    otherId_ = id;
                }
                if (id == candidateId_)
                {
                    candidate_ = i;
                    candidateSequence_ = origin.Sequence;
                }
                if (id == otherId_)
                {
                    other_ = i;
                }
            }

            ReadOnlySpan<NETNAircraft.Row> aircraft = netn_.Rows;
            ObjectList<NETNAircraft> aircraftHandles = netn_.Objects;
            for (int i = 0; i < aircraft.Length; i++)
            {
                RowOrigin origin;
                if (!ReadRow(aircraft[i].Spatial, aircraft[i].CommitTime, extremes, out origin, 'n', i))
                {
                    continue;
                }
                if (Account(aircraftHandles[i].Id, origin, 'n', i))
                {
                    netnObjects_++;
                }
                ReadNetn(in aircraft[i], origin);
            }

            foreach (KeyValuePair<ulong, DrainExtremes> entry in extremes)
            {
                bool mispaired = Mispaired(entry.Value.Rows);
                ProducerCounters counters = Counters(entry.Key);
                counters.DrainsMispaired += mispaired ? 1UL : 0UL;
                ulong sequenceSpread = entry.Value.MaxSequence - entry.Value.MinSequence;
                long instantSpread = entry.Value.MaxInstant - entry.Value.MinInstant;
                counters.WorstSequenceSpread = Math.Max(counters.WorstSequenceSpread, sequenceSpread);
                counters.DrainsWithSequenceSpread += sequenceSpread != 0 ? 1UL : 0UL;
                counters.WorstInstantSpread = Math.Max(counters.WorstInstantSpread, instantSpread);
                counters.DrainsWithInstantSpread += instantSpread != 0 ? 1UL : 0UL;
                if (sequenceSpread > 1 || instantSpread > Period() || mispaired)
                {
                    Note("read " + cycle_ + ", " + Ms(sinceLast) + " after the last: producer " + entry.Key
                         + " sequence spread " + sequenceSpread + ", instant spread " + Ms(instantSpread)
                         + (mispaired ? ", a sequence under two stamps or a stamp over two; " : "; ")
                         + Layout(entry.Value.Rows));
                }
            }
        }

        // Whether a read put one sequence under two stamps, or one stamp over two sequences: no late cycle does that.
        private static bool Mispaired(List<RowSeen> rows)
        {
            Dictionary<ulong, long> stampOf = new Dictionary<ulong, long>();
            Dictionary<long, ulong> sequenceOf = new Dictionary<long, ulong>();
            foreach (RowSeen row in rows)
            {
                long stamp;
                ulong sequence;
                if ((stampOf.TryGetValue(row.Sequence, out stamp) && stamp != row.Instant)
                    || (sequenceOf.TryGetValue(row.Instant, out sequence) && sequence != row.Sequence))
                {
                    return true;
                }
                stampOf[row.Sequence] = row.Instant;
                sequenceOf[row.Instant] = row.Sequence;
            }
            return false;
        }

        // One row of either population: the Spatial checks, and where the row came from if it can be told.
        private bool ReadRow(in SpatialVariantStruct spatial, TimeStamp commitTime,
                         SortedDictionary<ulong, DrainExtremes> extremes, out RowOrigin origin, char population,
                         int index)
        {
            origin = default(RowOrigin);
            rowsRead_++;
            long instant = commitTime.NanosecondsSinceEpoch;
            firstInstant_ = firstInstant_ == 0 ? instant : firstInstant_;

            if (spatial.Kind != SpatialVariantStruct.Kinds.SpatialFPStruct1)
            {
                return false;
            }
            SpatialFPStruct moving = spatial.SpatialFPStruct1;
            rowsWithSpatialFP_++;
            origin.Sequence = (ulong)Math.Round(moving.WorldLocation.X.Value, MidpointRounding.AwayFromZero);
            origin.Producer = (ulong)Math.Round(moving.WorldLocation.Y.Value, MidpointRounding.AwayFromZero);
            origin.Index = (ulong)Math.Round(moving.WorldLocation.Z.Value, MidpointRounding.AwayFromZero);
            origin.Instant = instant;
            if (moving.Orientation.Psi.Value != HarnessExpected.Psi(origin.Sequence)
                || moving.Orientation.Theta.Value != HarnessExpected.Theta(origin.Sequence)
                || moving.Orientation.Phi.Value != HarnessExpected.Phi(origin.Sequence)
                || moving.VelocityVector.XVelocity.Value != HarnessExpected.XVelocity(origin.Sequence))
            {
                rowsWrongValue_++;
            }

            DrainExtremes ext;
            if (!extremes.TryGetValue(origin.Producer, out ext))
            {
                ext = new DrainExtremes();
                extremes.Add(origin.Producer, ext);
            }
            ext.MinSequence = Math.Min(ext.MinSequence, origin.Sequence);
            ext.MaxSequence = Math.Max(ext.MaxSequence, origin.Sequence);
            ext.MinInstant = Math.Min(ext.MinInstant, instant);
            ext.MaxInstant = Math.Max(ext.MaxInstant, instant);
            ext.Rows.Add(
              new RowSeen { Population = population, Index = index, Sequence = origin.Sequence, Instant = instant });
            return true;
        }

        // Each NETN attribute against what the fleet publishes for this sequence, producer and index.
        private void ReadNetn(in NETNAircraft.Row row, RowOrigin origin)
        {
            ulong s = origin.Sequence;
            ulong i = origin.Index;
            ulong p = origin.Producer;
            netnRows_++;
            uniqueId_.Read(true, Same(row.UniqueId, HarnessExpected.Uuid(p, i)));
            status_.Read(true, (ulong)row.Status == HarnessExpected.Status(s));
            callsign_.Read(true, row.Callsign == HarnessExpected.Callsign(p, i));

            byte[] source = HarnessExpected.SourceUnit(s, i);
            bool hasSource = row.SourceUnit.HasValue;
            sourceUnit_.Read(hasSource,
                             hasSource ? source != null && Same(row.SourceUnit.Value, source) : source == null);

            byte[][] embedded = HarnessExpected.EmbeddedUnitList(s);
            bool hasEmbedded = row.EmbeddedUnitList.HasValue;
            embeddedUnitList_.Read(hasEmbedded,
                                   hasEmbedded ? embedded != null && Same(row.EmbeddedUnitList.Value, embedded)
                                               : embedded == null);

            ulong? activity = HarnessExpected.Activity(s);
            bool hasActivity = row.Activity.HasValue;
            activity_.Read(hasActivity,
                           hasActivity ? activity.HasValue && (ulong)row.Activity.Value == activity.Value
                                       : !activity.HasValue);

            Alternative route = HarnessExpected.Route(s, i);
            bool hasRoute = row.Route.HasValue;
            route_.Read(hasRoute, hasRoute ? route != null && Same(row.Route.Value, route) : route == null);

            Alternative destination = HarnessExpected.Destination(s, i, p);
            bool hasDestination = row.Destination.HasValue;
            destination_.Read(hasDestination,
                              hasDestination ? destination != null && Same(row.Destination.Value, destination)
                                             : destination == null);

            string symbol = HarnessExpected.SymbolId(s, i);
            bool hasSymbol = row.SymbolId.HasValue;
            symbolId_.Read(hasSymbol, hasSymbol ? symbol != null && row.SymbolId.Value == symbol : symbol == null);
        }

        // Whether this is the object's first row.
        private bool Account(ObjectId id, RowOrigin origin, char population, int index)
        {
            ulong sequence = origin.Sequence;
            ObjectSeen seen;
            if (!objects_.TryGetValue(id, out seen))
            {
                objects_.Add(id, new ObjectSeen { Producer = origin.Producer, First = sequence, Last = sequence,
                                                  Observed = 1, LastInstant = origin.Instant });
                return true;
            }
            if (sequence > seen.Last)
            {
                seen.Last = sequence;
                seen.Observed++;
            }
            else if (sequence < seen.Last)
            {
                Note("read " + cycle_ + ": " + population + "[" + index + "] " + id + " went back to " + sequence
                     + " at " + Ms(origin.Instant - firstInstant_) + " from " + seen.Last + " at "
                     + Ms(seen.LastInstant - firstInstant_));
                seen.Decreases++;
                seen.Last = sequence;
            }
            seen.LastInstant = origin.Instant;
            return false;
        }

        private void Note(string text)
        {
            if (events_.Count < 40)
            {
                events_.Add(text);
            }
        }

        private long Period()
        {
            return (long)(1000000000.0 / setup_.PublishHz);
        }

        private static string Ms(long nanoseconds)
        {
            return (nanoseconds / 1e6).ToString("F1", CultureInfo.InvariantCulture) + " ms";
        }

        // One read's rows in the order read, runs of one sequence joined, then the stamps each sequence carried.
        private string Layout(List<RowSeen> rows)
        {
            List<string> runs = new List<string>();
            for (int at = 0; at < rows.Count;)
            {
                int end = at;
                while (end + 1 < rows.Count && rows[end + 1].Population == rows[at].Population
                       && rows[end + 1].Sequence == rows[at].Sequence)
                {
                    end++;
                }
                runs.Add(rows[at].Population + "[" + rows[at].Index + "-" + rows[end].Index + "]=" + rows[at].Sequence);
                at = end + 1;
            }
            SortedSet<string> stamps = new SortedSet<string>(StringComparer.Ordinal);
            foreach (RowSeen row in rows)
            {
                stamps.Add(row.Sequence + "@" + Ms(row.Instant - firstInstant_));
            }
            return string.Join(" ", runs) + "; stamps " + string.Join(", ", stamps);
        }

        // watcher.cpp's three requests on one drone, the owner's hook's refusal, the range's and an accepted value last
        // so it is the one that stands, and a fourth on another drone; each value read back through its own row.
        private void WatchRequests()
        {
            if (candidate_ < 0)
            {
                return;
            }
            ReadAccepted(drones_.Rows[candidate_].CruiseSpeed.Value);
            if (!requested_)
            {
                if (rowsWithSpatialFP_ < RequestAfterRows || other_ < 0)
                {
                    return;
                }
                requested_ = true;
                requestCycle_ = cycle_;
                Drone candidate = drones_.Objects[candidate_];
                Drone other = drones_.Objects[other_];
                Deadline deadline = TestOptions.CallDeadline;
                WatchChanges(candidate);
                Ask(candidate.SetNextCruiseSpeedAsync(OwnerRefusedSpeed, deadline));
                Ask(candidate.SetNextCruiseSpeedAsync(OutOfRangeSpeed, deadline));
                Ask(candidate.SetNextCruiseSpeedAsync(AcceptedSpeed, deadline));
                Ask(other.SetNextCruiseSpeedAsync(OtherAcceptedSpeed, deadline));
                return;
            }
            Answers();
            if (other_ < 0)
            {
                return;
            }
            double mine = drones_.Rows[candidate_].CruiseSpeed.Value;
            double theirs = drones_.Rows[other_].CruiseSpeed.Value;
            misrouted_ |= mine == OtherAcceptedSpeed || theirs == AcceptedSpeed;
            if (!visibleAt_.HasValue && !misrouted_ && mine == AcceptedSpeed && theirs == OtherAcceptedSpeed)
            {
                visibleAt_ = cycle_;
            }
        }

        // watcher.cpp's readAccepted: each row read with the accepted value should carry a sequence at or after the
        // commit that applied it, each other row one before.
        private void ReadAccepted(double speed)
        {
            if (speed != AcceptedSpeed)
            {
                otherLastRead_ = Math.Max(otherLastRead_ ?? 0UL, candidateSequence_);
                return;
            }
            acceptedFirstRead_ = Math.Min(acceptedFirstRead_ ?? candidateSequence_, candidateSequence_);
        }

        // arrived on a drone seen for the first time, through the generated handle.
        private void Listen(Drone drone)
        {
            eventsRegistered_++;
            ObjectId id = drone.Id;
            registeredIds_.Add(id);
            registrations_.Add(drone.OnArrived((in Drone.ArrivedArgs args, in EventInfo info) =>
                Arrived(id, args.Waypoint.ToString(), args.At)));
        }

        // The fleet raises <drone>#<n> on every drone, n counting from 1, so a drone's deliveries count on by one. A
        // handle carries no name, so the drone the waypoint names is looked up in the subscription, which must still
        // hold it, and must be the one delivered through.
        private void Arrived(ObjectId id, string waypoint, TimeStamp at)
        {
            lock (gate_)
            {
                delivered_++;
                ArrivalsSeen seen;
                if (!arrivals_.TryGetValue(id, out seen))
                {
                    seen = new ArrivalsSeen();
                    arrivals_[id] = seen;
                }
                seen.Count++;
                int hash = waypoint.LastIndexOf('#');
                Drone named;
                ulong number;
                if (hash < 0 || !drones_.TryGet(waypoint.Substring(0, hash), out named) || named.Id != id
                    || !ulong.TryParse(waypoint.Substring(hash + 1), NumberStyles.None, CultureInfo.InvariantCulture,
                                       out number))
                {
                    number = 0UL;
                }
                string name = "drone " + id;
                long ns = at.NanosecondsSinceEpoch;
                if (number == 0UL || ns == 0L || ns < seen.LastAt)
                {
                    wrongArguments_++;
                    NoteEvent("on " + name + ": " + waypoint + " at " + ns);
                }
                if (seen.Last != 0UL && number != seen.Last + 1UL)
                {
                    if (number > seen.Last + 1UL)
                    {
                        gaps_++;
                    }
                    else if (number == seen.Last)
                    {
                        duplicates_++;
                    }
                    else
                    {
                        outOfOrder_++;
                    }
                    NoteEvent("on " + name + ": " + waypoint + " after #" + seen.Last);
                }
                seen.Last = Math.Max(seen.Last, number);
                seen.LastAt = Math.Max(seen.LastAt, ns);
            }
        }

        private void NoteEvent(string what)
        {
            if (firstEventWrong_.Length == 0)
            {
                firstEventWrong_ = what;
            }
        }

        // The requested drone's cruise speed changes, registered before the requests: the handler gets the value the
        // owner's getter reads at the delivery.
        private void WatchChanges(Drone candidate)
        {
            registrations_.Add(
                candidate.OnCruiseSpeedChanged((value, info) => Changed(value.Value)));
        }

        private void Changed(double value)
        {
            lock (gate_)
            {
                changesSeen_++;
                changeCarriedAccepted_ |= value == AcceptedSpeed;
            }
        }

        // describe on a drone seen for the first time, through the generated handle, read when its task ends.
        private void Call(Drone drone, string model)
        {
            Task<string> call = drone.DescribeAsync(DescribePrefix, true, TestOptions.CallDeadline);
            calls_.Add(call);
            expected_.Add(DescribePrefix + model + " (fixed)");
            callRead_.Add(false);
        }

        private void CallAnswers()
        {
            for (int k = 0; k < calls_.Count; k++)
            {
                Task<string> call = calls_[k];
                if (callRead_[k] || !call.IsCompleted)
                {
                    continue;
                }
                callRead_[k] = true;
                string text;
                if (call.Status != TaskStatus.RanToCompletion)
                {
                    callsFailed_++;
                    text = call.IsCanceled ? "canceled" : call.Exception.InnerException.Message;
                }
                else if (call.Result == expected_[k] + CppMark)
                {
                    answeredCpp_++;
                    continue;
                }
                else if (call.Result == expected_[k] + CsMark)
                {
                    answeredCs_++;
                    continue;
                }
                else
                {
                    answeredWrong_++;
                    text = call.Result;
                }
                if (firstWrong_.Length == 0)
                {
                    firstWrong_ = text ?? string.Empty;
                }
            }
        }

        private void Ask(Task<RequestOutcome> request)
        {
            asked_.Add(request);
            answered_.Add(false);
        }

        // A refusal is told by Sen's text, as watcher.cpp tells it; a call that did not answer is a failure.
        private void Answers()
        {
            for (int k = 0; k < asked_.Count; k++)
            {
                Task<RequestOutcome> request = asked_[k];
                if (answered_[k] || !request.IsCompleted)
                {
                    continue;
                }
                answered_[k] = true;
                if (request.Status != TaskStatus.RanToCompletion)
                {
                    failed_++;
                    Remember(request.IsCanceled ? "canceled" : request.Exception.InnerException.Message);
                    continue;
                }
                RequestOutcome outcome = request.Result;
                if (outcome.Accepted)
                {
                    accepted_++;
                    continue;
                }
                Remember(outcome.Message);
                if (outcome.Message.Contains("is out of the range"))
                {
                    refusedByRange_++;
                }
                else if (outcome.Message.Contains("invalid value for property"))
                {
                    refusedByOwner_++;
                }
                else
                {
                    refusedOtherwise_++;
                }
            }
        }

        private void Remember(string text)
        {
            if (firstRefusalText_.Length == 0)
            {
                firstRefusalText_ = text ?? string.Empty;
            }
        }

        private ProducerCounters Counters(ulong producer)
        {
            ProducerCounters counters;
            if (!producers_.TryGetValue(producer, out counters))
            {
                counters = new ProducerCounters();
                producers_.Add(producer, counters);
            }
            return counters;
        }

        private static bool Same(UuidArrayOfHLAbyte16 seen, byte[] expected)
        {
            if (seen.Count != expected.Length)
            {
                return false;
            }
            for (int k = 0; k < expected.Length; k++)
            {
                if (seen[k] != expected[k])
                {
                    return false;
                }
            }
            return true;
        }

        private static bool Same(ArrayOfUuid seen, byte[][] expected)
        {
            if (seen.Count != expected.Length)
            {
                return false;
            }
            for (int k = 0; k < expected.Length; k++)
            {
                if (!Same(seen[k], expected[k]))
                {
                    return false;
                }
            }
            return true;
        }

        private static bool Same(in WorldLocationStruct seen, double[] expected)
        {
            return seen.X.Value == expected[0] && seen.Y.Value == expected[1] && seen.Z.Value == expected[2];
        }

        private static bool Same(in PathVariantStruct seen, Alternative expected)
        {
            if ((uint)seen.Kind != expected.Key)
            {
                return false;
            }
            if (seen.Kind == PathVariantStruct.Kinds.UuidArrayOfHLAbyte16)
            {
                return Same(seen.UuidArrayOfHLAbyte16, expected.Uuid);
            }
            ArrayOfWorldLocationStruct waypoints = seen.ArrayOfWorldLocationStruct;
            if (waypoints.Count != expected.Locations.Length)
            {
                return false;
            }
            for (int k = 0; k < expected.Locations.Length; k++)
            {
                if (!Same(waypoints[k], expected.Locations[k]))
                {
                    return false;
                }
            }
            return true;
        }

        private static bool Same(in PointVariantStruct seen, Alternative expected)
        {
            if ((uint)seen.Kind != expected.Key)
            {
                return false;
            }
            return seen.Kind == PointVariantStruct.Kinds.UuidArrayOfHLAbyte16
                       ? Same(seen.UuidArrayOfHLAbyte16, expected.Uuid)
                       : Same(seen.WorldLocationStruct, expected.Locations[0]);
        }

        private static long Nanoseconds(long ticks)
        {
            return (long)(ticks * (1000000000.0 / Stopwatch.Frequency));
        }

        private static string ReadLoadAverage()
        {
            try
            {
                using (StreamReader reader = new StreamReader("/proc/loadavg"))
                {
                    return reader.ReadLine() ?? string.Empty;
                }
            }
            catch (IOException)
            {
                return string.Empty;
            }
            catch (UnauthorizedAccessException)
            {
                return string.Empty;
            }
        }

        // One drone's arrived deliveries so far: the last raise number and time delivered.
        private sealed class ArrivalsSeen
        {
            internal ulong Count;
            internal ulong Last;
            internal long LastAt;
        }

        private struct RowOrigin
        {
            internal ulong Sequence;
            internal ulong Producer;
            internal ulong Index;
            internal long Instant;
        }

        private sealed class RowSeen
        {
            internal char Population;
            internal int Index;
            internal ulong Sequence;
            internal long Instant;
        }

        private sealed class ObjectSeen
        {
            internal ulong Producer;
            internal ulong First;
            internal ulong Last;
            internal ulong Observed;
            internal ulong Decreases;
            internal long LastInstant;
        }

        private sealed class ProducerCounters
        {
            internal ulong Objects;
            internal ulong WorstSequenceSpread;
            internal ulong DrainsWithSequenceSpread;
            internal long WorstInstantSpread;
            internal ulong DrainsWithInstantSpread;
            internal ulong DrainsMispaired;
        }

        private sealed class DrainExtremes
        {
            internal ulong MinSequence = ulong.MaxValue;
            internal ulong MaxSequence;
            internal long MinInstant = long.MaxValue;
            internal long MaxInstant = long.MinValue;
            internal readonly List<RowSeen> Rows = new List<RowSeen>();
        }

        private sealed class AttributeCounters
        {
            private ulong present_;
            private ulong wrong_;

            internal void Read(bool isPresent, bool asExpected)
            {
                present_ += isPresent ? 1UL : 0UL;
                wrong_ += asExpected ? 0UL : 1UL;
            }

            internal void Write(Utf8JsonWriter json, string name)
            {
                json.WriteStartObject(name);
                RunDocumentJson.Count(json, "rowsPresent", present_);
                RunDocumentJson.Count(json, "rowsWrong", wrong_);
                json.WriteEndObject();
            }
        }
    }
}
