// === unit_registry_test.cpp ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/numbers.h"
#include "sen/core/meta/unit.h"
#include "sen/core/meta/unit_registry.h"

// google test
#include <gtest/gtest.h>

// std
#include <string>
#include <string_view>

using sen::Unit;
using sen::UnitCategory;
using sen::UnitRegistry;

namespace
{

void checkBuiltinUnit(std::string_view abbrev, float64_t val, float64_t toSiVal, float64_t fromSiVal)
{
  auto unit = UnitRegistry::get().searchUnitByAbbreviation(abbrev).value();
  EXPECT_TRUE(unit);
  EXPECT_NEAR(toSiVal, unit->toSI(val), 0.0001);
  EXPECT_NEAR(fromSiVal, unit->fromSI(val), 0.0001);
}

void checkBasicSIUnitWithPrefix(std::string_view abbrev, std::string_view prefix, float64_t factor)
{
  std::string str(prefix);
  str.append(abbrev);

  const auto val = 1234.56789;
  const auto toSi = val * factor;
  const auto fromSi = val / factor;

  checkBuiltinUnit(str, val, toSi, fromSi);
}

void checkSIUnit(std::string_view abbrev)
{
  const auto val = 1234.56789;
  checkBuiltinUnit(abbrev, val, val, val);
}

void checkConversion(float64_t value, std::string_view from, float64_t expectation, std::string_view to)
{
  auto src = UnitRegistry::get().searchUnitByAbbreviation(from).value();
  auto tgt = UnitRegistry::get().searchUnitByAbbreviation(to).value();

  EXPECT_NEAR(expectation, Unit::convert(*src, *tgt, value), 0.000001);
}

void checkUnitInGroup(UnitRegistry::UnitList list, std::string name)
{
  bool found = false;

  for (const auto& unit: list)
  {
    if (unit->getName() == name)
    {
      found = true;
    }
  }

  EXPECT_TRUE(found);
}

}  // namespace

/// @test
/// Finds builtin units by abbreviation and converts sample values to and from SI within
/// tolerance. Covers base SI units under their specific allowed metric prefixes, identity for
/// derived SI units, and non-SI time, length, angle, temperature, speed, and mass units such
/// as hour, ft, deg, degF, kph, and lb.
/// @requirements(SEN-894)
TEST(UnitRegistry, builtinUnits)
{
  // meters
  checkBasicSIUnitWithPrefix("m", "", 1.0);
  checkBasicSIUnitWithPrefix("m", "n", 1.0e-9);
  checkBasicSIUnitWithPrefix("m", "u", 1.0e-6);
  checkBasicSIUnitWithPrefix("m", "m", 1.0e-3);
  checkBasicSIUnitWithPrefix("m", "c", 1.0e-2);
  checkBasicSIUnitWithPrefix("m", "k", 1.0e3);

  // seconds
  checkBasicSIUnitWithPrefix("s", "", 1.0);
  checkBasicSIUnitWithPrefix("s", "f", 1.0e-15);
  checkBasicSIUnitWithPrefix("s", "p", 1.0e-12);
  checkBasicSIUnitWithPrefix("s", "n", 1.0e-9);
  checkBasicSIUnitWithPrefix("s", "u", 1.0e-6);
  checkBasicSIUnitWithPrefix("s", "m", 1.0e-3);

  // radians
  checkBasicSIUnitWithPrefix("rad", "", 1.0);
  checkBasicSIUnitWithPrefix("rad", "u", 1.0e-6);
  checkBasicSIUnitWithPrefix("rad", "m", 1.0e-3);

  // kelvin
  checkBasicSIUnitWithPrefix("K", "", 1.0);

  // grams
  checkBasicSIUnitWithPrefix("g", "", 1.0);
  checkBasicSIUnitWithPrefix("g", "u", 1.0e-6);
  checkBasicSIUnitWithPrefix("g", "m", 1.0e-3);
  checkBasicSIUnitWithPrefix("g", "k", 1.0e3);

  // pascals
  checkBasicSIUnitWithPrefix("Pa", "", 1.0);
  checkBasicSIUnitWithPrefix("Pa", "h", 1.0e2);
  checkBasicSIUnitWithPrefix("Pa", "k", 1.0e3);
  checkBasicSIUnitWithPrefix("Pa", "M", 1.0e6);
  checkBasicSIUnitWithPrefix("Pa", "G", 1.0e9);

  // force
  checkBasicSIUnitWithPrefix("N", "", 1.0);
  checkBasicSIUnitWithPrefix("N", "k", 1.0e3);
  checkBasicSIUnitWithPrefix("N", "M", 1.0e6);

  // frequency
  checkBasicSIUnitWithPrefix("Hz", "", 1.0);
  checkBasicSIUnitWithPrefix("Hz", "k", 1.0e3);
  checkBasicSIUnitWithPrefix("Hz", "M", 1.0e6);
  checkBasicSIUnitWithPrefix("Hz", "G", 1.0e9);

  // Non-prefixed basic units
  checkBasicSIUnitWithPrefix("rad_per_s", "", 1.0);
  checkBasicSIUnitWithPrefix("g_per_cm3", "", 1.0);
  checkBasicSIUnitWithPrefix("m_sq", "", 1.0);

  checkSIUnit("m_per_s");
  checkSIUnit("rad_per_s");
  checkSIUnit("m_per_s_sq");
  checkSIUnit("rad_per_s_sq");

  // min
  {
    checkBuiltinUnit("min", 1.0, 60.0, 0.01666);
    checkBuiltinUnit("min", 32.45, 1947.0, 0.54083);
  }

  // hour
  {
    checkBuiltinUnit("hour", 1.0, 3600.0, 2.7777e-4);
    checkBuiltinUnit("hour", 3.5, 12600.0, 9.7222e-4);
  }

  // day
  {
    checkBuiltinUnit("day", 1.0, 86400.0, 1.1574e-5);
    checkBuiltinUnit("day", 0.08, 6912.0, 9.2592e-9);
  }

  // week
  {
    checkBuiltinUnit("week", 1.0, 604800.0, 1.65343e-6);
    checkBuiltinUnit("week", 60480.0, 36578304000.0, 0.1);
  }

  // month
  {
    checkBuiltinUnit("month", 1.0, 2.628e+6, 3.80517e-10);
    checkBuiltinUnit("month", 2300.62, 6046029360, 0.0008754252202);
  }

  // year
  {
    checkBuiltinUnit("year", 1.0, 3.154e+7, 3.17057e-11);
    checkBuiltinUnit("year", 0.0, 0.0, 0.0);
  }

  // feet
  {
    checkBuiltinUnit("ft", 1.0, 0.3048, 3.28083);
    checkBuiltinUnit("ft", 345.678, 105.36265, 1134.11417);
  }

  // miles
  {
    checkBuiltinUnit("mi", 1.0, 1609.344, 0.000621);
    checkBuiltinUnit("mi", 345.678, 556314.81523, 0.21479);
  }

  // nautical miles
  {
    checkBuiltinUnit("nmi", 1.0, 1852.0, 1.0 / 1852.0);
    checkBuiltinUnit("nmi", 345.678, 640195.656, 0.18665);
  }

  // degrees
  {
    checkBuiltinUnit("deg", 1.0, 0.0174532, 57.295779);
    checkBuiltinUnit("deg", 180.0, 3.1415926, 10313.240312);
  }

  // arc minutes
  {
    checkBuiltinUnit("arcmin", 1.0, 0.00029, 3437.74677);
  }

  // arc second
  {
    checkBuiltinUnit("arcsec", 1.0, 4.84813e-06, 206264.80624);
  }

  // centigrades
  {
    checkBuiltinUnit("degC", 0.0, 273.15, -273.15);
    checkBuiltinUnit("degC", 100.0, 373.15, -173.15);
  }

  // fahrenheit
  {
    checkBuiltinUnit("degF", 0.0, 255.3722, -459.67);
    checkBuiltinUnit("degF", 100.0, 310.92777, -279.6699);
  }

  // km per hour
  {
    checkBuiltinUnit("kph", 100.0, 27.7778, 360.0);
  }

  // miles per hour
  {
    checkBuiltinUnit("mph", 100.0, 44.704, 223.69362);
  }

  // degrees per second
  {
    checkBuiltinUnit("deg_per_s", 9.0, 0.15708, 515.66202);
  }

  // revolutions per minute
  {
    checkBuiltinUnit("rpm", 9.0, 0.94248, 85.94367);
  }

  // pounds
  {
    checkBuiltinUnit("lb", 2.0, 907.18474, 0.0044);
  }
}

/// @test
/// Verify that deprecated aliases return the correctly resolved Unit pointer
/// and trigger the intended internal code-path without failure.
/// @requirements(SEN-894)
TEST(UnitRegistry, deprecatedAliases)
{
  auto checkDeprecated = [](std::string_view deprecated, std::string_view correct)
  {
    auto unitOld = UnitRegistry::get().searchUnitByAbbreviation(deprecated);
    auto unitNew = UnitRegistry::get().searchUnitByAbbreviation(correct);
    ASSERT_TRUE(unitOld.has_value());
    ASSERT_TRUE(unitNew.has_value());
    EXPECT_EQ(unitOld.value(), unitNew.value());
  };

  checkDeprecated("k", "K");
  checkDeprecated("pa", "Pa");
  checkDeprecated("kpa", "kPa");
  checkDeprecated("hz", "Hz");
  checkDeprecated("khz", "kHz");
  checkDeprecated("nw", "N");
  checkDeprecated("knw", "kN");
}

/// @test
/// Converts values directly between units of the same category through Unit::convert, ft to
/// nmi, kph to mph, m to ft, and m_per_s to kn, ft_per_s, and ft_per_min all land on the
/// expected values.
/// @requirements(SEN-894)
TEST(UnitRegistry, conversion)
{
  checkConversion(42.5, "ft", 0.0069946, "nmi");
  checkConversion(90.0, "kph", 55.923407, "mph");

  checkConversion(25.0, "m", 82.02099738, "ft");

  checkConversion(90.0, "m_per_s", 174.94600432, "kn");
  checkConversion(90.0, "m_per_s", 295.27559055, "ft_per_s");
  checkConversion(90.0, "m_per_s", 17716.53543307, "ft_per_min");
}

/// @test
/// Converts between the units of an angular velocity: 6 degrees per second are one revolution per minute.
/// @requirements(SEN-894)
TEST(UnitRegistry, angularVelocityConversion)
{
  checkConversion(180.0, "deg_per_s", 3.14159265, "rad_per_s");
  checkConversion(3.14159265, "rad_per_s", 180.0, "deg_per_s");
  checkConversion(60.0, "rpm", 6.28318531, "rad_per_s");
  checkConversion(1.0, "rpm", 6.0, "deg_per_s");
  checkConversion(6.0, "deg_per_s", 1.0, "rpm");
}

/// @test
/// The hash of these two units is the one of earlier versions, whose factor was the inverse. Programs of both versions
/// know the same class by its hash.
/// @requirements(SEN-894)
TEST(UnitRegistry, angularVelocityUnitsKeepTheirHash)
{
  constexpr float64_t pi = 3.14159265358979323846264338327950288419716939937510;
  const auto hashOf = [](const std::string& name, const std::string& abbreviation, float64_t factor)
  {
    const sen::UnitSpec spec {UnitCategory::angularVelocity, name, name, abbreviation, factor, 0.0, 0.0};
    return sen::impl::hash<sen::UnitSpec>()(spec);
  };
  const auto& units = UnitRegistry::get();
  EXPECT_EQ(units.searchUnitByAbbreviation("deg_per_s").value()->getHash(),
            hashOf("degrees_per_second", "deg_per_s", 180.0 / pi));
  EXPECT_EQ(units.searchUnitByAbbreviation("rpm").value()->getHash(),
            hashOf("revolutions_per_min", "rpm", 60.0 / (2.0 * pi)));
}

/// @test
/// Lists meter, foot, mile, and nauticalMile among the length units returned by
/// getUnitsByCategory.
/// @requirements(SEN-894)
TEST(UnitRegistry, getLengthUnits)
{
  const auto units = UnitRegistry::get().getUnitsByCategory(UnitCategory::length);

  checkUnitInGroup(units, "meter");
  checkUnitInGroup(units, "foot");
  checkUnitInGroup(units, "mile");
  checkUnitInGroup(units, "nauticalMile");
}

/// @test
/// Lists gram and pound among the mass units returned by getUnitsByCategory.
/// @requirements(SEN-894)
TEST(UnitRegistry, getMassUnits)
{
  const auto units = UnitRegistry::get().getUnitsByCategory(UnitCategory::mass);

  checkUnitInGroup(units, "gram");
  checkUnitInGroup(units, "pound");
}

/// @test
/// Lists meters_per_second, km_per_hour, and miles_per_hour among the velocity units returned
/// by getUnitsByCategory.
/// @requirements(SEN-894)
TEST(UnitRegistry, getVelUnits)
{
  const auto units = UnitRegistry::get().getUnitsByCategory(UnitCategory::velocity);

  checkUnitInGroup(units, "meters_per_second");
  checkUnitInGroup(units, "km_per_hour");
  checkUnitInGroup(units, "miles_per_hour");
}

/// @test
/// Lists fahrenheit, centigrade, and kelvin among the temperature units returned by
/// getUnitsByCategory.
/// @requirements(SEN-894)
TEST(UnitRegistry, getTempUnits)
{
  const auto units = UnitRegistry::get().getUnitsByCategory(UnitCategory::temperature);

  checkUnitInGroup(units, "fahrenheit");
  checkUnitInGroup(units, "centigrade");
  checkUnitInGroup(units, "kelvin");
}

/// @test
/// Lists second, min, hour, and day among the time units returned by getUnitsByCategory.
/// @requirements(SEN-894)
TEST(UnitRegistry, getTimeUnits)
{
  const auto units = UnitRegistry::get().getUnitsByCategory(UnitCategory::time);

  checkUnitInGroup(units, "second");
  checkUnitInGroup(units, "min");
  checkUnitInGroup(units, "hour");
  checkUnitInGroup(units, "day");
}

/// @test
/// Lists radian and degree among the angle units returned by getUnitsByCategory.
/// @requirements(SEN-894)
TEST(UnitRegistry, getAngleUnits)
{
  const auto units = UnitRegistry::get().getUnitsByCategory(UnitCategory::angle);

  checkUnitInGroup(units, "radian");
  checkUnitInGroup(units, "degree");
}

/// @test
/// Lists radians_per_second, revolutions_per_min, and degrees_per_second among the angular
/// velocity units returned by getUnitsByCategory.
/// @requirements(SEN-894)
TEST(UnitRegistry, getAngVelUnits)
{
  const auto units = UnitRegistry::get().getUnitsByCategory(UnitCategory::angularVelocity);

  checkUnitInGroup(units, "radians_per_second");
  checkUnitInGroup(units, "revolutions_per_min");
  checkUnitInGroup(units, "degrees_per_second");
}

/// @test
/// Lists radians_per_second_squared among the angular acceleration units returned by
/// getUnitsByCategory.
/// @requirements(SEN-894)
TEST(UnitRegistry, getAngAccUnits)
{
  const auto units = UnitRegistry::get().getUnitsByCategory(UnitCategory::angularAcceleration);

  checkUnitInGroup(units, "radians_per_second_squared");
}

/// @test
/// Lists hertz among the frequency units returned by getUnitsByCategory.
/// @requirements(SEN-894)
TEST(UnitRegistry, getFrequencyUnits)
{
  const auto units = UnitRegistry::get().getUnitsByCategory(UnitCategory::frequency);

  checkUnitInGroup(units, "hertz");
}

/// @test
/// Lists newton_meter among the torque units returned by getUnitsByCategory.
/// @requirements(SEN-894)
TEST(UnitRegistry, getTorqueUnits)
{
  const auto units = UnitRegistry::get().getUnitsByCategory(UnitCategory::torque);

  checkUnitInGroup(units, "newton_meter");
}
