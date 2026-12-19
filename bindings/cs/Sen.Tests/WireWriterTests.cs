// === WireWriterTests.cs ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using NUnit.Framework;
using Sen;
using Sen.Impl;

namespace Sen.Tests
{
    // The writer against the cursor the generated decoders read with, and against Sen's layout written out by hand.
    [TestFixture]
    public sealed class WireWriterTests
    {
        // Every kind of value the writer writes reads back through the cursor, in order, with nothing left over.
        [Test]
        public void EveryValueReadsBackThroughTheCursor()
        {
            WireWriter wire = new WireWriter(1);
            wire.WriteBool(true);
            wire.WriteUInt8(0xAB);
            wire.WriteInt16(-2);
            wire.WriteUInt16(0xBEEF);
            wire.WriteInt32(-3);
            wire.WriteUInt32(0xDEADBEEFU);
            wire.WriteInt64(-4L);
            wire.WriteUInt64(0x0123456789ABCDEFUL);
            wire.WriteFloat32(1.5F);
            wire.WriteFloat64(800.0);
            wire.WriteDuration(new Duration(5L));
            wire.WriteTimeStamp(new TimeStamp(6L));
            wire.WriteUtf8("héllo");
            wire.WriteUtf8(string.Empty);
            byte[] bytes = wire.ToArray();

            WireCursor cursor = new WireCursor(bytes, 0, bytes.Length);
            Assert.That(cursor.ReadBool(), Is.True);
            Assert.That(cursor.ReadUInt8(), Is.EqualTo((byte)0xAB));
            Assert.That(cursor.ReadInt16(), Is.EqualTo((short)-2));
            Assert.That(cursor.ReadUInt16(), Is.EqualTo((ushort)0xBEEF));
            Assert.That(cursor.ReadInt32(), Is.EqualTo(-3));
            Assert.That(cursor.ReadUInt32(), Is.EqualTo(0xDEADBEEFU));
            Assert.That(cursor.ReadInt64(), Is.EqualTo(-4L));
            Assert.That(cursor.ReadUInt64(), Is.EqualTo(0x0123456789ABCDEFUL));
            Assert.That(cursor.ReadFloat32(), Is.EqualTo(1.5F));
            Assert.That(cursor.ReadFloat64(), Is.EqualTo(800.0));
            Assert.That(cursor.ReadDuration().Nanoseconds, Is.EqualTo(5L));
            Assert.That(cursor.ReadTimeStamp().NanosecondsSinceEpoch, Is.EqualTo(6L));
            Assert.That(cursor.ReadUtf8().ToString(), Is.EqualTo("héllo"));
            Assert.That(cursor.ReadUtf8().ToString(), Is.EqualTo(string.Empty));
            Assert.That(cursor.Remaining, Is.EqualTo(0));
        }

        // The bytes written are Sen's layout: little-endian numbers, a bool in one byte, a string as its byte count and
        // its UTF-8.
        [Test]
        public void TheBytesAreSensLittleEndianLayout()
        {
            WireWriter wire = new WireWriter(0);
            wire.WriteFloat64(800.0);
            wire.WriteInt16(-2);
            wire.WriteBool(true);
            wire.WriteUtf8("é");
            Assert.That(wire.ToArray(), Is.EqualTo(new byte[]
            {
                0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x89, 0x40,  // 800.0, an f64
                0xFE, 0xFF,                                      // -2, an i16
                0x01,                                            // true
                0x02, 0x00, 0x00, 0x00, 0xC3, 0xA9               // a two-byte count, then the UTF-8 of e-acute
            }));
        }
    }
}
