// === QuantityTests.cs ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

using NUnit.Framework;

namespace Sen.Model.Tests
{
    // A quantity's unit and bounds are the type's, as Sen's unit registry and the model declare them.
    [TestFixture]
    public sealed class QuantityTests
    {
        // A quantity declared in STL carries the unit, unit name and category of Sen's registry and the model's bounds.
        [Test]
        public void AnStlQuantityCarriesItsUnitAndBounds()
        {
            // quantity<f64, m_per_s> Speed [min: 0.0, max: 700.0], and Sen's registry entry for m_per_s.
            Assert.That(Airfield.Speed.Unit, Is.EqualTo("m_per_s"));
            Assert.That(Airfield.Speed.UnitName, Is.EqualTo("meters_per_second"));
            Assert.That(Airfield.Speed.UnitCategory, Is.EqualTo("velocity"));
            Assert.That(Airfield.Speed.Min, Is.EqualTo(0.0));
            Assert.That(Airfield.Speed.Max, Is.EqualTo(700.0));
        }

        // A quantity imported from a FOM carries the unit Sen's importer mapped its declared unit to.
        [Test]
        public void AFomQuantityCarriesTheUnitTheImporterMapped()
        {
            // RPR-Base's MeterFloat64 declares "meter (m)", which Sen's importer maps to m.
            Assert.That(Rpr.MeterFloat64.Unit, Is.EqualTo("m"));
            Assert.That(Rpr.MeterFloat64.UnitName, Is.EqualTo("meter"));
            Assert.That(Rpr.MeterFloat64.UnitCategory, Is.EqualTo("length"));
        }

        // A quantity's value is the number it was given, with no unit conversion.
        [Test]
        public void AValueIsTheNumberAlone()
        {
            Airfield.Speed speed = 250.5;
            Assert.That(speed.Value, Is.EqualTo(250.5));
        }
    }
}
