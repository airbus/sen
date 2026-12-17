// === TimeTests.cs ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using System.Globalization;
using System.Threading;
using NUnit.Framework;

namespace Sen.Tests
{
    // Sen's two time types, with C++'s names and members: made from seconds, a rate or a TimeSpan, compared and
    // added as numbers are, and printed as C++ prints them.
    [TestFixture]
    public sealed class TimeTests
    {
        // A Duration is made from seconds, a rate or a TimeSpan, truncated as C++ truncates, and gives its seconds and
        // its TimeSpan back.
        [Test]
        public void ADurationIsMadeFromSecondsARateOrATimeSpanAndGivesItsSecondsBack()
        {
            Assert.That(Duration.FromSeconds(0.25).Nanoseconds, Is.EqualTo(250000000L));
            Assert.That(Duration.FromHertz(10.0), Is.EqualTo(Duration.FromSeconds(0.1)), "ten hertz, as freqHz: 10");
            Assert.That(Duration.FromHertz(90.0).Nanoseconds, Is.EqualTo(11111111L), "truncated, as C++'s is");
            Assert.That(Duration.FromTimeSpan(TimeSpan.FromMilliseconds(5.0)).Nanoseconds, Is.EqualTo(5000000L));
            Assert.That(new Duration(250000000L).ToSeconds(), Is.EqualTo(0.25));
            Assert.That(new Duration(5000000L).ToTimeSpan(), Is.EqualTo(TimeSpan.FromMilliseconds(5.0)));
        }

        // A TimeSpan goes where a Duration is taken and keeps every tick; one too long for a Duration throws.
        [Test]
        public void ATimeSpanGivenForADurationKeepsItsValueToTheNanosecond()
        {
            // The longest span a Duration holds, more digits than a double keeps.
            TimeSpan longest = TimeSpan.FromTicks(long.MaxValue / 100L);
            ComponentOptions options = new ComponentOptions { CycleTime = longest };
            Assert.That(options.CycleTime.Nanoseconds, Is.EqualTo(long.MaxValue / 100L * 100L));
            options.CycleTime = TimeSpan.FromTicks(1L);
            Assert.That(options.CycleTime.Nanoseconds, Is.EqualTo(100L), "one tick");
            Assert.That(Deadline.Of(longest).Timeout.Nanoseconds, Is.EqualTo(long.MaxValue / 100L * 100L));
            Assert.That(Deadline.Of(TimeSpan.FromTicks(123456789L)).Timeout.Nanoseconds, Is.EqualTo(12345678900L));

            TimeSpan tooLong = TimeSpan.FromTicks(long.MaxValue / 100L + 1L);
            Assert.Throws<OverflowException>(() => options.CycleTime = tooLong);
            Assert.Throws<OverflowException>(() => Deadline.Of(tooLong));
            Assert.Throws<OverflowException>(() => Deadline.Of(TimeSpan.MinValue), "a span back in time overflows too");
        }

        // A rate of zero, below zero or not a number has no period, and is refused.
        [Test]
        public void ARateThatIsNotAboveZeroHasNoPeriod()
        {
            Assert.Throws<ArgumentOutOfRangeException>(() => Duration.FromHertz(0.0));
            Assert.Throws<ArgumentOutOfRangeException>(() => Duration.FromHertz(-30.0));
            Assert.Throws<ArgumentOutOfRangeException>(() => Duration.FromHertz(double.NaN));
        }

        // A number of seconds a long of nanoseconds cannot hold is refused, and not cast to an arbitrary duration.
        [Test]
        public void SecondsThatNoDurationHoldsAreRefused()
        {
            Assert.Throws<ArgumentOutOfRangeException>(() => Duration.FromSeconds(double.NaN));
            Assert.Throws<ArgumentOutOfRangeException>(() => Duration.FromSeconds(double.PositiveInfinity));
            Assert.Throws<ArgumentOutOfRangeException>(() => Duration.FromSeconds(double.NegativeInfinity));
            Assert.Throws<ArgumentOutOfRangeException>(() => Duration.FromSeconds(1e10), "about 317 years");
            Assert.Throws<ArgumentOutOfRangeException>(() => Duration.FromHertz(1e-11), "a period of about 3171 years");
            Assert.That(Duration.FromSeconds(-9.2e9).Nanoseconds, Is.EqualTo(-9200000000000000000L), "about 292 years back");
        }

        // Durations and time stamps compare, add and subtract as C++'s do.
        [Test]
        public void DurationsAndTimeStampsCompareAndAddAsCppsDo()
        {
            Duration shorter = new Duration(10L);
            Duration longer = new Duration(25L);
            Assert.That(shorter < longer && shorter <= longer && longer > shorter && longer >= shorter, Is.True);
            Assert.That(shorter > longer || longer < shorter || shorter >= longer || longer <= shorter, Is.False);
            Assert.That(shorter <= new Duration(10L) && shorter >= new Duration(10L), Is.True);
            Assert.That(shorter.CompareTo(longer), Is.LessThan(0));
            Assert.That((longer + shorter).Nanoseconds, Is.EqualTo(35L));
            Assert.That((longer - shorter).Nanoseconds, Is.EqualTo(15L));

            TimeStamp earlier = new TimeStamp(1000L);
            TimeStamp later = earlier + longer;
            Assert.That(later.NanosecondsSinceEpoch, Is.EqualTo(1025L));
            Assert.That(earlier < later && later > earlier && earlier <= later && later >= earlier, Is.True);
            Assert.That(earlier > later || later < earlier, Is.False);
            Assert.That(later - earlier, Is.EqualTo(longer), "the time between two instants");
            Assert.That(later - shorter, Is.EqualTo(new TimeStamp(1015L)), "an instant moved back");
            Assert.That(later.SinceEpoch, Is.EqualTo(new Duration(1025L)));
            Assert.That(new TimeStamp(new Duration(1025L)), Is.EqualTo(later));
            Assert.That(earlier.CompareTo(later), Is.LessThan(0));
        }

        // The strings C++'s own tests pin for toUtcString and toUtcStringNs, at the epoch, after it and before it.
        [Test]
        public void ATimeStampPrintsAsCppPrintsIt()
        {
            Assert.That(new TimeStamp(0L).ToUtcString(), Is.EqualTo("1970-01-01 00:00:00 000000"));
            Assert.That(new TimeStamp(1000000000L).ToUtcString(), Is.EqualTo("1970-01-01 00:00:01 000000"));
            Assert.That(new TimeStamp(1500000001L).ToUtcString(), Is.EqualTo("1970-01-01 00:00:01 500000"));
            Assert.That(new TimeStamp(0L).ToUtcStringNs(), Is.EqualTo("1970-01-01T00:00:00.000000000Z"));
            Assert.That(new TimeStamp(1500000001L).ToUtcStringNs(), Is.EqualTo("1970-01-01T00:00:01.500000001Z"));
            Assert.That(new TimeStamp(-1L).ToUtcStringNs(), Is.EqualTo("1969-12-31T23:59:59.999999999Z"),
                        "before the epoch the part below a second is still counted upwards");
            Assert.That(new TimeStamp(-1L).ToUtcString(), Is.EqualTo("1969-12-31 23:59:59 999999"));
            Assert.That(new TimeStamp(1500000001L).ToString(), Is.EqualTo("1970-01-01T00:00:01.500000001Z"));

            string local = new TimeStamp(0L).ToLocalString();
            Assert.That(local.Length, Is.EqualTo(26));
            Assert.That(local.Substring(19, 7), Is.EqualTo(" 000000"));
        }

        // The text of a duration or a time stamp is the same under a culture that writes a decimal comma.
        [Test]
        public void TheTextOfATimeIsTheSameInEveryCulture()
        {
            CultureInfo before = Thread.CurrentThread.CurrentCulture;
            try
            {
                // A culture that writes a decimal comma, built here so it exists on every machine.
                CultureInfo comma = (CultureInfo)CultureInfo.InvariantCulture.Clone();
                comma.NumberFormat.NumberDecimalSeparator = ",";
                comma.DateTimeFormat.DateSeparator = "/";
                comma.DateTimeFormat.TimeSeparator = ".";
                Thread.CurrentThread.CurrentCulture = comma;
                Assert.That(Duration.FromSeconds(0.1).ToString(), Is.EqualTo("0.1s"));
                Assert.That(new Duration(1500000001L).ToString(), Is.EqualTo("1.500000001s"));
                Assert.That(new TimeStamp(1500000001L).ToUtcString(), Is.EqualTo("1970-01-01 00:00:01 500000"));
                Assert.That(new TimeStamp(1500000001L).ToUtcStringNs(), Is.EqualTo("1970-01-01T00:00:01.500000001Z"));
            }
            finally
            {
                Thread.CurrentThread.CurrentCulture = before;
            }
        }
    }
}
