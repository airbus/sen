// === Utf8RefTests.cs =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using System;
using NUnit.Framework;

namespace Sen.Tests
{
    // Utf8Ref's equality: with another Utf8Ref through Equals(object), and with a string through Equals(string) and ==.
    [TestFixture]
    public sealed class Utf8RefTests
    {
        // Equals(object) agrees with GetHashCode: equal only to a Utf8Ref holding the same bytes.
        [Test]
        public void AsAnObjectItEqualsOnlyAUtf8RefWithTheSameBytes()
        {
            Utf8Ref text = new Utf8Ref("text");
            Assert.That(text.Equals((object)new Utf8Ref("text")), Is.True);
            Assert.That(text.GetHashCode(), Is.EqualTo(new Utf8Ref("text").GetHashCode()));
            Assert.That(text.Equals((object)new Utf8Ref("other")), Is.False);
            Assert.That(text.Equals((object)"text"), Is.False,
                        "a string is never equal to a Utf8Ref through Equals(object)");
        }

        // A string is compared by its UTF-8 bytes, which differ from its characters outside ASCII.
        [Test]
        public void ComparedWithAStringItComparesTheStringsUtf8()
        {
            Utf8Ref accented = new Utf8Ref("\u00e9");
            Assert.That(accented.Equals("\u00e9"), Is.True);
            Assert.That(accented == "\u00e9", Is.True);
            Assert.That(accented.Equals("e"), Is.False);
            Assert.That(accented != "e", Is.True);
            Assert.That(accented.Length, Is.EqualTo(2), "two UTF-8 bytes for one character");

            Utf8Ref notUtf8 = new Utf8Ref(new byte[] { 0xFF }, 0, 1);
            Assert.That(notUtf8.ToString(), Is.EqualTo("\uFFFD"), "decoding replaces a byte that is not UTF-8");
            Assert.That(notUtf8 == "\uFFFD", Is.False, "a byte that is not UTF-8 never equals U+FFFD");
        }

        // Every width of UTF-8, and the replacement Encoding.UTF8 writes for a lone surrogate, compare as the string's
        // own encoding does; a string one character longer or shorter does not. The strings are not test cases: an
        // attribute stores its strings as UTF-8, which cannot hold a lone surrogate.
        [Test]
        public void ComparedWithAStringItAgreesWithTheStringsOwnEncoding()
        {
            string[] texts =
            {
                string.Empty, "callsign-7", "\u00e9t\u00e9", "\u20ac 12", "\U0001F680 up", "lone \ud800 high",
                "lone \udc00 low", "ends high \ud800"
            };
            foreach (string text in texts)
            {
                Utf8Ref encoded = new Utf8Ref(text);
                Assert.That(encoded == text, Is.True, "the string it was encoded from: " + Escaped(text));
                Assert.That(encoded == text + "x", Is.False, "a longer string: " + Escaped(text));
                Assert.That(encoded == "x" + text, Is.False, "a string that starts differently: " + Escaped(text));
                if (text.Length > 0)
                {
                    Assert.That(encoded == text.Substring(0, text.Length - 1), Is.False,
                                "a shorter string: " + Escaped(text));
                }
            }
        }

        // A null string given where a Utf8Ref is taken, as a struct's field, is the default Utf8Ref and not a throw.
        [Test]
        public void ANullStringConvertsToTheDefault()
        {
            string none = null;
            Utf8Ref converted = none;
            Assert.That(converted.Length, Is.EqualTo(0));
            Assert.That(converted.Equals(default(Utf8Ref)), Is.True);
            Assert.That(converted == none, Is.True, "the default equals a null string");
            Assert.Throws<ArgumentNullException>(() => new Utf8Ref(none), "the constructor still names the mistake");
        }

        // A filter over many rows compares each row's string with the same text: that comparison allocates nothing.
        [Test]
        public void ComparingWithAStringAllocatesNothing()
        {
            Utf8Ref stored = new Utf8Ref("callsign-\u00e9-7");
            string sameLength = "callsign-\u00e9-8";
            bool any = stored == sameLength;  // the first call's JIT is not what this measures

            long before = GC.GetAllocatedBytesForCurrentThread();
            for (int i = 0; i < 1000; i++)
            {
                any |= stored == sameLength;
            }
            long allocated = GC.GetAllocatedBytesForCurrentThread() - before;

            Assert.That(any, Is.False);
            Assert.That(allocated, Is.EqualTo(0L), "a thousand comparisons of strings of one length");
        }

        private static string Escaped(string text)
        {
            System.Text.StringBuilder escaped = new System.Text.StringBuilder();
            foreach (char each in text)
            {
                escaped.Append(each < 0x80 ? each.ToString() : "\\u" + ((int)each).ToString("x4"));
            }
            return escaped.ToString();
        }
    }
}
