// === dead_reckoner_test.cpp ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/checked_conversions.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/timestamp.h"
#include "sen/util/dr/algorithms.h"
#include "sen/util/dr/detail/dead_reckoner_base.h"
#include "sen/util/dr/detail/dead_reckoner_impl.h"
#include "sen/util/dr/detail/settable_dead_reckoner_impl.h"

// implementation
#include "constants.h"
#include "quat.h"
#include "utils.h"

// gtest
#include <gtest/gtest.h>

// std
#include <algorithm>
#include <chrono>
#include <cmath>

namespace sen::util
{

constexpr f64 absoluteError = 1e-2;

// timestamps used for the extrapolations of the tests
constexpr sen::TimeStamp initialTimeStamp {std::chrono::seconds(0)};
constexpr sen::TimeStamp currentTimeStamp {std::chrono::seconds(2)};

// test helper to check cache accessors of DeadReckonerBase
class TestDeadReckoner: public DeadReckonerBase
{
public:
  using DeadReckonerBase::DeadReckonerBase;
  using DeadReckonerBase::getCachedGeodeticSituation;
  using DeadReckonerBase::getCachedSituation;
  using DeadReckonerBase::isGeodeticSituationCached;
  using DeadReckonerBase::isSituationCached;
};
/// @test
/// Extrapolates the position at constant velocity in the world frame with the FPW algorithm,
/// placing a situation with velocity (10, -20, 35) at (20, -40, 70) two seconds on.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, drFpw)
{
  // situation to extrapolate
  Situation input {false, initialTimeStamp, {}, {}, {10, -20, 35}};

  const auto situation = drFpw(input, currentTimeStamp);

  EXPECT_NEAR(20, situation.worldLocation.x, absoluteError);
  EXPECT_NEAR(-40, situation.worldLocation.y, absoluteError);
  EXPECT_NEAR(70, situation.worldLocation.z, absoluteError);
}

/// @test
/// Extrapolates the position at constant velocity and turns the orientation by the angular
/// velocity with the RPW algorithm, taking a 45 degree yaw to 5 degrees after two seconds at
/// minus 20 degrees per second.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, drRpw)
{
  // situation to extrapolate
  Situation input {false, initialTimeStamp, {}, {toRad(45.0), 0, 0}, {-10, 10, 30}, {0, 0, toRad(-20.0)}};

  const auto situation = drRpw(input, currentTimeStamp);

  EXPECT_NEAR(-20, situation.worldLocation.x, absoluteError);
  EXPECT_NEAR(20, situation.worldLocation.y, absoluteError);
  EXPECT_NEAR(60, situation.worldLocation.z, absoluteError);
  EXPECT_NEAR(5.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.psi.get())), absoluteError);
  EXPECT_NEAR(0.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.theta.get())), absoluteError);
  EXPECT_NEAR(0.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.phi.get())), absoluteError);
}

/// @test
/// Extrapolates the position from velocity plus constant acceleration and turns the orientation
/// by the angular velocity with the RVW algorithm, reaching (-16, 24, 64) and a 5 degree yaw
/// after two seconds.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, drRvw)
{
  // situation to extrapolate
  Situation input {false, initialTimeStamp, {}, {toRad(45.0), 0, 0}, {-10, 10, 30}, {0, 0, toRad(-20.0)}, {2, 2, 2}};

  const auto situation = drRvw(input, currentTimeStamp);

  EXPECT_NEAR(-16, situation.worldLocation.x, absoluteError);
  EXPECT_NEAR(24, situation.worldLocation.y, absoluteError);
  EXPECT_NEAR(64, situation.worldLocation.z, absoluteError);
  EXPECT_NEAR(5.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.psi.get())), absoluteError);
  EXPECT_NEAR(0.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.theta.get())), absoluteError);
  EXPECT_NEAR(0.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.phi.get())), absoluteError);
  EXPECT_NEAR(-6, situation.velocityVector.x, absoluteError);
  EXPECT_NEAR(14, situation.velocityVector.y, absoluteError);
  EXPECT_NEAR(34, situation.velocityVector.z, absoluteError);
}

/// @test
/// Extrapolates the position from velocity plus constant acceleration in the world frame with
/// the FVW algorithm, reaching (-24, 24, 64) two seconds after leaving the origin.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, drFvw)
{
  // situation to extrapolate
  Situation input {false, initialTimeStamp, {}, {toRad(45.0), 0, 0}, {-10, 10, 30}, {}, {-2, 2, 2}};

  const auto situation = drFvw(input, currentTimeStamp);

  EXPECT_NEAR(-24, situation.worldLocation.x, absoluteError);
  EXPECT_NEAR(24, situation.worldLocation.y, absoluteError);
  EXPECT_NEAR(64, situation.worldLocation.z, absoluteError);
  EXPECT_NEAR(-14, situation.velocityVector.x, absoluteError);
  EXPECT_NEAR(14, situation.velocityVector.y, absoluteError);
  EXPECT_NEAR(34, situation.velocityVector.z, absoluteError);
}

/// @test
/// Extrapolates the position at constant body frame velocity with the FPB algorithm, rotating
/// the velocity through the 90 degree yaw so two seconds of travel land at (-20, -20, 60).
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, drFpb)
{
  // situation to extrapolate
  Situation input {false, initialTimeStamp, {}, {toRad(90.0), 0, 0}, {-10, 10, 30}};

  const auto situation = drFpb(input, currentTimeStamp);

  EXPECT_NEAR(-20, situation.worldLocation.x, absoluteError);
  EXPECT_NEAR(-20, situation.worldLocation.y, absoluteError);
  EXPECT_NEAR(60, situation.worldLocation.z, absoluteError);
}

/// @test
/// Extrapolates the position from body frame velocity plus constant acceleration with the FVB
/// algorithm, rotating the displacement through the 90 degree bank into (-16, -64, 24) after two
/// seconds.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, drFvb)
{
  // situation to extrapolate
  Situation input {false, initialTimeStamp, {}, {0, 0, toRad(90.0)}, {-10, 10, 30}, {}, {2, 2, 2}};

  const auto situation = drFvb(input, currentTimeStamp);

  EXPECT_NEAR(-16, situation.worldLocation.x, absoluteError);
  EXPECT_NEAR(-64, situation.worldLocation.y, absoluteError);
  EXPECT_NEAR(24, situation.worldLocation.z, absoluteError);
  EXPECT_NEAR(-6, situation.velocityVector.x, absoluteError);
  EXPECT_NEAR(14, situation.velocityVector.y, absoluteError);
  EXPECT_NEAR(34, situation.velocityVector.z, absoluteError);
}

/// @test
/// Extrapolates body frame velocity under a constant pitch rate with the RPB algorithm, flying
/// half a loop in two seconds: the entity climbs two turn radii and its attitude flips to the
/// Euler pair equivalent to a 180 degree pitch.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, drRpb)
{
  // situation to extrapolate
  Situation input {false, initialTimeStamp, {}, {}, {10, 0, 0}, {0, toRad(90.0), 0}};

  const auto situation = drRpb(input, currentTimeStamp);

  EXPECT_NEAR(0, situation.worldLocation.x, absoluteError);
  EXPECT_NEAR(0, situation.worldLocation.y, absoluteError);
  EXPECT_NEAR(-(20 / pi) * 2, situation.worldLocation.z, absoluteError);
  EXPECT_NEAR(180.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.psi.get())), absoluteError);
  EXPECT_NEAR(0.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.theta.get())), absoluteError);
  EXPECT_NEAR(180.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.phi.get())), absoluteError);
}

/// @test
/// Extrapolates body frame velocity and acceleration under a constant yaw rate with the RVB
/// algorithm, bending the accelerating path into an arc that ends at the reference location with
/// the yaw turned to 90 degrees after two seconds.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, drRvb)
{
  // situation to extrapolate
  Situation input {false, initialTimeStamp, {}, {}, {8, 0, 0}, {0, 0, toRad(45.0)}, {2, 0, 0}};

  const auto situation = drRvb(input, currentTimeStamp);

  EXPECT_NEAR(48 / pi - 32 / (pi * pi), situation.worldLocation.x, absoluteError);
  EXPECT_NEAR(32 / pi + 32 / (pi * pi), situation.worldLocation.y, absoluteError);
  EXPECT_NEAR(0, situation.worldLocation.z, absoluteError);
  EXPECT_NEAR(90.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.psi.get())), absoluteError);
  EXPECT_NEAR(0.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.theta.get())), absoluteError);
  EXPECT_NEAR(0.0, toDeg(sen::std_util::checkedConversion<f64>(situation.orientation.phi.get())), absoluteError);
  EXPECT_NEAR(12, situation.velocityVector.x, absoluteError);
  EXPECT_NEAR(0, situation.velocityVector.y, absoluteError);
  EXPECT_NEAR(0, situation.velocityVector.z, absoluteError);
}

/// @test
/// Converts an orientation expressed against ECEF axes into one expressed against the local NED
/// axes, matching the reference Euler angles within 1e-2 at two geodetic locations.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, ecefToNedOrientation)
{
  // arrange first check
  const Orientation ecef1 {1.459474, 0.040305, -1.285481};
  const Orientation ned1 {1.623785, 0.000049, 0.991385};
  const GeodeticWorldLocation worldLocation1 {40.415009, -4.406782, 4529.685323};

  // arrange second check
  const Orientation ecef2 {0.561413, -0.260930, -2.480676};
  const Orientation ned2 {1.208138, 0.000109, -0.119408};
  const GeodeticWorldLocation worldLocation2 {43.366036, -72.432330, 5000.074299};

  const auto result1 = impl::ecefToNed(ecef1, worldLocation1);
  const auto result2 = impl::ecefToNed(ecef2, worldLocation2);

  // check expected euler angles with respect to ned
  EXPECT_NEAR(result1.psi, ned1.psi, absoluteError);
  EXPECT_NEAR(result1.theta, ned1.theta, absoluteError);
  EXPECT_NEAR(result1.phi, ned1.phi, absoluteError);
  EXPECT_NEAR(result2.psi, ned2.psi, absoluteError);
  EXPECT_NEAR(result2.theta, ned2.theta, absoluteError);
  EXPECT_NEAR(result2.phi, ned2.phi, absoluteError);
}

/// @test
/// Caches the extrapolated situation under the queried timestamp: nothing is cached before the
/// first situation() call, the cache then holds exactly the returned world location, and a
/// repeated query returns the same values.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, situationCachePopulated)
{
  DrConfig drConfig = {false, 100.0, std::chrono::seconds(15)};
  drConfig.smoothing = false;
  TestDeadReckoner dr(drConfig);

  const sen::TimeStamp t1 {std::chrono::seconds(10)};
  const sen::TimeStamp queryTime = t1 + std::chrono::seconds(2);
  const Situation input {false, t1, {100, 200, 300}, {}, {10, -20, 35}};
  dr.updateSituation(input);

  EXPECT_FALSE(dr.isSituationCached(queryTime));

  const auto result = dr.situation(queryTime);

  EXPECT_TRUE(dr.isSituationCached(queryTime));
  EXPECT_EQ(dr.getCachedSituation().worldLocation.x, result.worldLocation.x);
  EXPECT_EQ(dr.getCachedSituation().worldLocation.y, result.worldLocation.y);
  EXPECT_EQ(dr.getCachedSituation().worldLocation.z, result.worldLocation.z);

  const auto cachedResult = dr.situation(queryTime);

  EXPECT_EQ(cachedResult.worldLocation.x, result.worldLocation.x);
  EXPECT_EQ(cachedResult.worldLocation.y, result.worldLocation.y);
  EXPECT_EQ(cachedResult.worldLocation.z, result.worldLocation.z);
}

/// @test
/// The first update at epoch initializes smoothing and invalidates a previously cached epoch query.
TEST(DeadReckonerTest, firstSituationInitializesSmoothingAtEpoch)
{
  TestDeadReckoner dr;
  EXPECT_FALSE(dr.isSituationCached(initialTimeStamp));
  EXPECT_FALSE(dr.isGeodeticSituationCached(initialTimeStamp));

  const Situation input {false, initialTimeStamp, {100, 200, 300}, {0.5, 0.2, 0.1}, {10, -20, 35}};
  dr.updateSituation(input);
  const auto first = dr.situation(initialTimeStamp);
  EXPECT_EQ(first.worldLocation.x, input.worldLocation.x);
  EXPECT_EQ(first.velocityVector.x, input.velocityVector.x);
  EXPECT_NEAR(first.orientation.psi, input.orientation.psi, absoluteError);
  EXPECT_TRUE(dr.isSituationCached(initialTimeStamp));

  auto next = input;
  next.worldLocation.x = 110;
  dr.updateSituation(next);
  EXPECT_FALSE(dr.isSituationCached(initialTimeStamp));
  const auto result = dr.situation(initialTimeStamp);
  EXPECT_EQ(result.worldLocation.x, input.worldLocation.x);
}

/// @test
/// A first query shortly after the initial update starts with the actual position and velocity.
TEST(DeadReckonerTest, firstSmoothedExtrapolationStartsFromInput)
{
  DeadReckonerBase dr;
  const Situation input {false, initialTimeStamp, {100, 200, 300}, {}, {10, 0, 0}};
  dr.updateSituation(input);
  const auto queryTime = initialTimeStamp + std::chrono::milliseconds(20);
  const auto first = dr.situation(queryTime);
  EXPECT_NEAR(first.worldLocation.x, 100.2, absoluteError);
  EXPECT_NEAR(first.velocityVector.x, 10.0, absoluteError);
}

/// @test
/// A frozen initial situation followed by an unfrozen update resumes movement immediately.
TEST(DeadReckonerTest, firstUnfrozenUpdateResumesMovement)
{
  DeadReckonerBase dr;
  const Situation initial {true, initialTimeStamp, {100, 200, 300}};
  dr.updateSituation(initial);
  auto moving = initial;
  moving.isFrozen = false;
  moving.timeStamp += std::chrono::milliseconds(20);
  moving.velocityVector = {10, 0, 0};
  dr.updateSituation(moving);

  const auto result = dr.situation(moving.timeStamp);
  EXPECT_FALSE(result.isFrozen);
  EXPECT_EQ(result.velocityVector.x, moving.velocityVector.x);
}

/// @test
/// Geodetic input at the epoch also initializes the converted smoothing state and cache.
TEST(DeadReckonerTest, firstGeodeticSituationInitializesSmoothingAtEpoch)
{
  TestDeadReckoner dr;
  const GeodeticSituation input {false, initialTimeStamp, {40.0, -70.0, 30.0}, {}, {10, 20, 0}};
  dr.updateGeodeticSituation(input);
  const auto first = dr.geodeticSituation(initialTimeStamp);
  EXPECT_NEAR(first.worldLocation.latitude, input.worldLocation.latitude, 1e-6);
  EXPECT_NEAR(first.worldLocation.longitude, input.worldLocation.longitude, 1e-6);
  EXPECT_NEAR(first.worldLocation.altitude, input.worldLocation.altitude, absoluteError);
  EXPECT_NEAR(first.velocityVector.x, input.velocityVector.x, absoluteError);
  EXPECT_TRUE(dr.isGeodeticSituationCached(initialTimeStamp));
}

/// @test
/// Scopes the situation cache to the timestamp it was computed for, reporting it cached for the
/// queried instant and not cached for a later one.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, situationCacheDifferentTimestamp)
{
  DrConfig drConfig = {};
  drConfig.smoothing = false;
  TestDeadReckoner dr(drConfig);

  const sen::TimeStamp t1 {std::chrono::seconds(10)};
  const sen::TimeStamp queryTime = t1 + std::chrono::seconds(2);
  const sen::TimeStamp queryTime2 = t1 + std::chrono::seconds(4);
  const Situation input {false, t1, {100, 200, 300}, {}, {10, -20, 35}};
  dr.updateSituation(input);

  [[maybe_unused]] const auto result = dr.situation(queryTime);

  EXPECT_TRUE(dr.isSituationCached(queryTime));
  EXPECT_FALSE(dr.isSituationCached(queryTime2));
}

/// @test
/// Caches the extrapolated geodetic situation under the queried timestamp: nothing is cached
/// before the first geodeticSituation() call, the cache then holds exactly the returned
/// coordinates, and a repeated query returns the same values.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, geodeticSituationCachePopulated)
{
  DrConfig drConfig = {};
  drConfig.smoothing = false;
  TestDeadReckoner dr(drConfig);

  const sen::TimeStamp t1 {std::chrono::seconds(10)};
  const sen::TimeStamp queryTime = t1 + std::chrono::seconds(2);
  const GeodeticSituation input {true, t1, {40.741895, -73.989308, 30}, {}, {10, -20, 35}};
  dr.updateGeodeticSituation(input);

  EXPECT_FALSE(dr.isGeodeticSituationCached(queryTime));

  const auto result = dr.geodeticSituation(queryTime);

  EXPECT_TRUE(dr.isGeodeticSituationCached(queryTime));
  EXPECT_EQ(dr.getCachedGeodeticSituation().worldLocation.latitude, result.worldLocation.latitude);
  EXPECT_EQ(dr.getCachedGeodeticSituation().worldLocation.longitude, result.worldLocation.longitude);
  EXPECT_EQ(dr.getCachedGeodeticSituation().worldLocation.altitude, result.worldLocation.altitude);

  const auto cachedResult = dr.geodeticSituation(queryTime);

  EXPECT_EQ(cachedResult.worldLocation.latitude, result.worldLocation.latitude);
  EXPECT_EQ(cachedResult.worldLocation.longitude, result.worldLocation.longitude);
  EXPECT_EQ(cachedResult.worldLocation.altitude, result.worldLocation.altitude);
}

/// @test
/// Scopes the geodetic situation cache to the timestamp it was computed for, reporting it cached
/// for the queried instant and not cached for a later one.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, geodeticSituationCacheDifferentTimestamp)
{
  DrConfig drConfig = {};
  drConfig.smoothing = false;
  TestDeadReckoner dr(drConfig);

  const sen::TimeStamp t1 {std::chrono::seconds(10)};
  const sen::TimeStamp queryTime = t1 + std::chrono::seconds(2);
  const sen::TimeStamp queryTime2 = t1 + std::chrono::seconds(4);
  const GeodeticSituation input {false, t1, {40.741895, -73.989308, 30}, {}, {10, -20, 35}};
  dr.updateGeodeticSituation(input);

  [[maybe_unused]] const auto result = dr.geodeticSituation(queryTime);

  EXPECT_TRUE(dr.isGeodeticSituationCached(queryTime));
  EXPECT_FALSE(dr.isGeodeticSituationCached(queryTime2));
}

/// @test
/// Invalidates the situation cache when a new situation update arrives, so the instant that was
/// cached before the update no longer reports as cached.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, situationCacheInvalidatedOnUpdate)
{
  DrConfig drConfig = {};
  drConfig.smoothing = false;
  TestDeadReckoner dr(drConfig);

  const sen::TimeStamp t1 {std::chrono::seconds(10)};
  const sen::TimeStamp queryTime = t1 + std::chrono::seconds(2);
  const Situation input1 {false, t1, {100, 200, 300}, {}, {10, -20, 35}};
  dr.updateSituation(input1);
  [[maybe_unused]] const auto result = dr.situation(queryTime);

  EXPECT_TRUE(dr.isSituationCached(queryTime));

  const Situation input2 {false, t1, {100, 200, 300}, {}, {-20, 40, 50}};
  dr.updateSituation(input2);

  EXPECT_FALSE(dr.isSituationCached(queryTime));
}

/// @test
/// Invalidates the geodetic situation cache when a new geodetic update arrives, so the instant
/// that was cached before the update no longer reports as cached.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, geodeticSituationCacheInvalidatedOnUpdate)
{
  DrConfig drConfig = {};
  drConfig.smoothing = false;
  TestDeadReckoner dr(drConfig);

  const sen::TimeStamp t1 {std::chrono::seconds(10)};
  const sen::TimeStamp queryTime = t1 + std::chrono::seconds(2);
  const GeodeticSituation input1 {false, t1, {40.741895, -73.989308, 30}, {}, {10, -20, 35}};
  dr.updateGeodeticSituation(input1);
  [[maybe_unused]] const auto result = dr.geodeticSituation(queryTime);

  EXPECT_TRUE(dr.isGeodeticSituationCached(queryTime));

  const GeodeticSituation input2 {false, t1, {-37.828098, 144.974496, 30}, {}, {-10, 20, -35}};
  dr.updateGeodeticSituation(input2);

  EXPECT_FALSE(dr.isGeodeticSituationCached(queryTime));
}

namespace
{

// The conversions as they read before the rotation was shared, so bit exactness is checked.
GeodeticSituation referenceGeodeticSituation(const Situation& value)
{
  const auto geoLocation = impl::toLla(value.worldLocation);
  return GeodeticSituation {value.isFrozen,
                            value.timeStamp,
                            geoLocation,
                            impl::ecefToNed(value.orientation, geoLocation),
                            impl::ecefToNed(value.velocityVector, geoLocation),
                            value.angularVelocity,
                            impl::ecefToNed(value.accelerationVector, geoLocation),
                            value.angularAcceleration};
}

Situation referenceSituation(const GeodeticSituation& value)
{
  return Situation {value.isFrozen,
                    value.timeStamp,
                    impl::toEcef(value.worldLocation),
                    impl::nedToEcef(value.orientation, value.worldLocation),
                    impl::nedToEcef(value.velocityVector, value.worldLocation),
                    value.angularVelocity,
                    impl::nedToEcef(value.accelerationVector, value.worldLocation),
                    value.angularAcceleration};
}

// Equator, two mid latitudes and both poles beside the date line, to take both branches in toEcef.
// Behind a function so the samples are built on first use: Quantity range-checks in its
// constructor, so at namespace scope this would be dynamic initialisation that can throw.
const auto& geodeticSamples()
{
  static const GeodeticSituation samples[] = {
    {false,
     initialTimeStamp,
     {0.0, 0.0, 0.0},
     {0.1, 0.2, 0.3},
     {10, -20, 35},
     {0.01, 0.02, 0.03},
     {1.0, -2.0, 0.5},
     {0.001, 0.002, 0.003}},
    {false,
     initialTimeStamp,
     {48.8566, 2.3522, 35.0},
     {1.2, -0.4, 2.9},
     {-120, 45, -8},
     {0.2, 0.0, -0.1},
     {-1.5, 0.25, 3.0},
     {0.03, -0.01, 0.0}},
    {false,
     initialTimeStamp,
     {-33.8688, 151.2093, 120.0},
     {-2.0, 0.9, -1.1},
     {300, 0, 12},
     {0.0, 0.5, 0.0},
     {0.0, 0.0, -9.81},
     {0.0, 0.2, 0.0}},
    {false,
     initialTimeStamp,
     {89.5, -179.5, 11000.0},
     {0.5, 0.5, 0.5},
     {5, 5, 5},
     {0.1, 0.1, 0.1},
     {1.0, 1.0, 1.0},
     {0.01, 0.01, 0.01}},
    {false,
     initialTimeStamp,
     {-89.9, 179.9, -50.0},
     {3.0, -1.5, 0.2},
     {-7, 3, 90},
     {-0.3, 0.0, 0.4},
     {2.0, -2.0, 0.0},
     {0.0, -0.05, 0.02}},
  };

  return samples;
}

void expectSameOrientation(const Orientation& expected, const Orientation& actual)
{
  EXPECT_EQ(expected.psi.get(), actual.psi.get());
  EXPECT_EQ(expected.theta.get(), actual.theta.get());
  EXPECT_EQ(expected.phi.get(), actual.phi.get());
}

// gtest's EXPECT_ macros expand to branches, so this flat list of per-field assertions
// trips the complexity threshold with no control flow of its own.
// NOLINTNEXTLINE(readability-function-size)
void expectSameSituation(const Situation& expected, const Situation& actual)
{
  EXPECT_EQ(expected.isFrozen, actual.isFrozen);
  EXPECT_EQ(expected.timeStamp, actual.timeStamp);
  EXPECT_EQ(expected.worldLocation.x.get(), actual.worldLocation.x.get());
  EXPECT_EQ(expected.worldLocation.y.get(), actual.worldLocation.y.get());
  EXPECT_EQ(expected.worldLocation.z.get(), actual.worldLocation.z.get());
  expectSameOrientation(expected.orientation, actual.orientation);
  EXPECT_EQ(expected.velocityVector.x.get(), actual.velocityVector.x.get());
  EXPECT_EQ(expected.velocityVector.y.get(), actual.velocityVector.y.get());
  EXPECT_EQ(expected.velocityVector.z.get(), actual.velocityVector.z.get());
  EXPECT_EQ(expected.accelerationVector.x.get(), actual.accelerationVector.x.get());
  EXPECT_EQ(expected.accelerationVector.y.get(), actual.accelerationVector.y.get());
  EXPECT_EQ(expected.accelerationVector.z.get(), actual.accelerationVector.z.get());
  EXPECT_EQ(expected.angularVelocity.x.get(), actual.angularVelocity.x.get());
  EXPECT_EQ(expected.angularVelocity.y.get(), actual.angularVelocity.y.get());
  EXPECT_EQ(expected.angularVelocity.z.get(), actual.angularVelocity.z.get());
  EXPECT_EQ(expected.angularAcceleration.x.get(), actual.angularAcceleration.x.get());
  EXPECT_EQ(expected.angularAcceleration.y.get(), actual.angularAcceleration.y.get());
  EXPECT_EQ(expected.angularAcceleration.z.get(), actual.angularAcceleration.z.get());
}

// gtest's EXPECT_ macros expand to branches, so this flat list of per-field assertions
// trips the complexity threshold with no control flow of its own.
// NOLINTNEXTLINE(readability-function-size)
void expectSameGeodeticSituation(const GeodeticSituation& expected, const GeodeticSituation& actual)
{
  EXPECT_EQ(expected.isFrozen, actual.isFrozen);
  EXPECT_EQ(expected.timeStamp, actual.timeStamp);
  EXPECT_EQ(expected.worldLocation.latitude.get(), actual.worldLocation.latitude.get());
  EXPECT_EQ(expected.worldLocation.longitude.get(), actual.worldLocation.longitude.get());
  EXPECT_EQ(expected.worldLocation.altitude.get(), actual.worldLocation.altitude.get());
  expectSameOrientation(expected.orientation, actual.orientation);
  EXPECT_EQ(expected.velocityVector.x.get(), actual.velocityVector.x.get());
  EXPECT_EQ(expected.velocityVector.y.get(), actual.velocityVector.y.get());
  EXPECT_EQ(expected.velocityVector.z.get(), actual.velocityVector.z.get());
  EXPECT_EQ(expected.accelerationVector.x.get(), actual.accelerationVector.x.get());
  EXPECT_EQ(expected.accelerationVector.y.get(), actual.accelerationVector.y.get());
  EXPECT_EQ(expected.accelerationVector.z.get(), actual.accelerationVector.z.get());
  EXPECT_EQ(expected.angularVelocity.x.get(), actual.angularVelocity.x.get());
  EXPECT_EQ(expected.angularVelocity.y.get(), actual.angularVelocity.y.get());
  EXPECT_EQ(expected.angularVelocity.z.get(), actual.angularVelocity.z.get());
  EXPECT_EQ(expected.angularAcceleration.x.get(), actual.angularAcceleration.x.get());
  EXPECT_EQ(expected.angularAcceleration.y.get(), actual.angularAcceleration.y.get());
  EXPECT_EQ(expected.angularAcceleration.z.get(), actual.angularAcceleration.z.get());
}

}  // namespace

/// @test
/// Produces a geodetic conversion bit for bit equal to the per-field reference even though the
/// position rotation is built once and shared, across samples at the equator, mid latitudes and
/// both poles beside the date line.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, geodeticConversionUnchangedBySharedRotation)
{
  for (const auto& sample: geodeticSamples())
  {
    const auto ecefSample = referenceSituation(sample);
    expectSameGeodeticSituation(referenceGeodeticSituation(ecefSample), impl::toGeodeticSituation(ecefSample));
  }
}

/// @test
/// Produces an ECEF conversion bit for bit equal to the per-field reference through both
/// toSituation overloads, including the one taking a precomputed position and orientation, for
/// every geodetic sample.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, ecefConversionUnchangedBySharedRotation)
{
  for (const auto& sample: geodeticSamples())
  {
    const auto expected = referenceSituation(sample);
    expectSameSituation(expected, impl::toSituation(sample));
    expectSameSituation(
      expected,
      impl::toSituation(
        sample, impl::toEcef(sample.worldLocation), impl::nedToEcef(sample.orientation, sample.worldLocation)));
  }
}

/// @test
/// Carries the angular acceleration of a geodetic situation through the conversion to ECEF
/// exactly, component for component.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, angularAccelerationSurvivesEcefConversion)
{
  const GeodeticSituation input {
    false, initialTimeStamp, {40.741895, -73.989308, 30.0}, {}, {10, -20, 35}, {}, {}, {0.25, -0.5, 0.75}};

  const auto result = impl::toSituation(input);

  EXPECT_EQ(0.25, result.angularAcceleration.x.get());
  EXPECT_EQ(-0.5, result.angularAcceleration.y.get());
  EXPECT_EQ(0.75, result.angularAcceleration.z.get());
}

namespace
{

// The orientation conversions as they read before becoming a quaternion composition.
Orientation referenceEcefToNed(const Orientation& value, const GeodeticWorldLocation& latLonAlt)
{
  const auto [x0, y0, z0] = getNedTrihedron(latLonAlt);
  const Quatd inputOrientation {
    static_cast<double>(value.psi.get()), static_cast<double>(value.theta.get()), static_cast<double>(value.phi.get())};
  const auto xf = inputOrientation * Vec3d {1, 0, 0};
  const auto yf = inputOrientation * Vec3d {0, 1, 0};
  return eulerAnglesFromTrihedrons(x0, y0, z0, xf, yf);
}

Orientation referenceNedToEcef(const Orientation& value, const GeodeticWorldLocation& latLonAlt)
{
  const auto [x0, y0, z0] = getNedTrihedron(latLonAlt);
  const auto xf =
    Quatd {static_cast<double>(value.theta.get()), y0} * Quatd {static_cast<double>(value.psi.get()), z0} * x0;
  const auto yf =
    Quatd {static_cast<double>(value.phi.get()), x0} * Quatd {static_cast<double>(value.psi.get()), z0} * y0;
  return eulerAnglesFromTrihedrons(Vec3d {1, 0, 0}, Vec3d {0, 1, 0}, Vec3d {0, 0, 1}, xf, yf);
}

// Euler angles are degenerate at a right-angle pitch, so two correct answers can differ there. The
// rotation they denote must not: this is the angle between two of them.
double rotationGap(const Orientation& lhs, const Orientation& rhs)
{
  const Quatd a {
    static_cast<double>(lhs.psi.get()), static_cast<double>(lhs.theta.get()), static_cast<double>(lhs.phi.get())};
  const Quatd b {
    static_cast<double>(rhs.psi.get()), static_cast<double>(rhs.theta.get()), static_cast<double>(rhs.phi.get())};
  return 2.0 * std::acos(std::min(1.0, std::abs(a.dot(b))));
}

// A millimetre at a kilometre of lever arm, and sixteen times the last bit of the f32 storing it.
constexpr double orientationTolerance = 1e-6;

}  // namespace

/// @test
/// Reproduces the trihedron construction that the ECEF to NED quaternion composition replaced,
/// staying within 1e-6 radians of the reference rotation and free of NaN over a grid of
/// locations and attitudes away from the pitch limit where yaw and bank cannot be separated.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, orientationConversionMatchesTrihedronConstruction)
{
  double worst = 0.0;

  for (int lat = -90; lat <= 90; lat += 15)
  {
    for (int lon = -180; lon <= 180; lon += 45)
    {
      for (int yaw = -180; yaw <= 180; yaw += 45)
      {
        for (const double pitch: {-85.0, -60.0, -30.0, 0.0, 30.0, 60.0, 85.0})
        {
          for (int bank = -180; bank <= 180; bank += 90)
          {
            const GeodeticWorldLocation position {static_cast<double>(lat), static_cast<double>(lon), 250.0};
            const Orientation input {static_cast<float>(yaw * pi / 180.0),
                                     static_cast<float>(pitch * pi / 180.0),
                                     static_cast<float>(bank * pi / 180.0)};

            const auto converted = impl::ecefToNed(input, position);
            ASSERT_FALSE(std::isnan(converted.psi.get()) || std::isnan(converted.theta.get()) ||
                         std::isnan(converted.phi.get()));
            worst = std::max(worst, rotationGap(referenceEcefToNed(input, position), converted));
          }
        }
      }
    }
  }

  EXPECT_LT(worst, orientationTolerance);
}

/// @test
/// Reproduces the trihedron construction that the NED to ECEF quaternion composition replaced,
/// staying within 1e-6 radians of the reference rotation and free of NaN over a grid of
/// locations and attitudes away from the pitch limit.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, nedToEcefOrientationConversionMatchesTrihedronConstruction)
{
  double worst = 0.0;

  for (int lat = -90; lat <= 90; lat += 15)
  {
    for (int lon = -180; lon <= 180; lon += 45)
    {
      for (int yaw = -180; yaw <= 180; yaw += 45)
      {
        for (const double pitch: {-85.0, -60.0, -30.0, 0.0, 30.0, 60.0, 85.0})
        {
          for (int bank = -180; bank <= 180; bank += 90)
          {
            const GeodeticWorldLocation position {static_cast<double>(lat), static_cast<double>(lon), 250.0};
            const Orientation input {static_cast<float>(yaw * pi / 180.0),
                                     static_cast<float>(pitch * pi / 180.0),
                                     static_cast<float>(bank * pi / 180.0)};

            const auto converted = impl::nedToEcef(input, position);
            ASSERT_FALSE(std::isnan(converted.psi.get()) || std::isnan(converted.theta.get()) ||
                         std::isnan(converted.phi.get()));
            worst = std::max(worst, rotationGap(referenceNedToEcef(input, position), converted));
          }
        }
      }
    }
  }

  EXPECT_LT(worst, orientationTolerance);
}

/// @test
/// Returns the rotation it started from when an orientation is converted from ECEF to NED and
/// back, within 1e-6 radians and free of NaN, over a grid of locations and attitudes that
/// includes the exact right angle pitch.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, orientationConversionRoundTrips)
{
  double worst = 0.0;

  for (int lat = -90; lat <= 90; lat += 15)
  {
    for (int lon = -180; lon <= 180; lon += 45)
    {
      for (int yaw = -180; yaw <= 180; yaw += 45)
      {
        for (const double pitch: {-90.0, -89.99, -45.0, 0.0, 45.0, 89.99, 90.0})
        {
          for (int bank = -180; bank <= 180; bank += 90)
          {
            const GeodeticWorldLocation position {static_cast<double>(lat), static_cast<double>(lon), 0.0};
            const Orientation input {static_cast<float>(yaw * pi / 180.0),
                                     static_cast<float>(pitch * pi / 180.0),
                                     static_cast<float>(bank * pi / 180.0)};

            const auto back = impl::nedToEcef(impl::ecefToNed(input, position), position);
            ASSERT_FALSE(std::isnan(back.psi.get()) || std::isnan(back.theta.get()) || std::isnan(back.phi.get()));
            worst = std::max(worst, rotationGap(input, back));
          }
        }
      }
    }
  }

  EXPECT_LT(worst, orientationTolerance);
}

/// @test
/// Holds the orientation still when extrapolating with zero angular velocity, staying within
/// 1e-6 radians of the input and free of NaN, including at the exact right angle pitch.
/// @requirements(SEN-1058)
TEST(DeadReckonerTest, orientationExtrapolationHoldsStillAtThePitchLimit)
{
  const sen::Duration step {std::chrono::milliseconds(16)};

  for (const double pitchDeg: {-90.0, -89.999, -45.0, 0.0, 45.0, 89.999, 90.0})
  {
    for (int yawDeg = -180; yawDeg <= 180; yawDeg += 45)
    {
      for (int bankDeg = -165; bankDeg <= 165; bankDeg += 35)
      {
        const Orientation input {static_cast<float>(yawDeg * pi / 180.0),
                                 static_cast<float>(pitchDeg * pi / 180.0),
                                 static_cast<float>(bankDeg * pi / 180.0)};

        const auto held = extrapolateOrientation(input, step, AngularVelocity {});

        ASSERT_FALSE(std::isnan(held.psi.get()) || std::isnan(held.theta.get()) || std::isnan(held.phi.get()))
          << "yaw " << yawDeg << " pitch " << pitchDeg << " bank " << bankDeg;
        EXPECT_LT(rotationGap(input, held), orientationTolerance)
          << "yaw " << yawDeg << " pitch " << pitchDeg << " bank " << bankDeg;
      }
    }
  }
}

/// @test
/// After an update three seconds on, the smoothed situation converges to the updated position
/// and orientation.
TEST(DeadReckonerTest, testSmoothingConvergenceWithLongDeltas)
{
  DeadReckonerBase deadReckoner {};

  // initialize your baseline state at t=0
  Situation situation;
  situation.timeStamp = TimeStamp {std::chrono::seconds(0)};
  situation.worldLocation = {0.0, 0.0, 0.0};
  situation.velocityVector = {100.0, 0.0, 0.0};
  situation.accelerationVector = {0.0, 0.0, 0.0};

  // baseline orientation: facing forward (0 rad) spinning at 1.0 rad/s around Z-axis (Yaw)
  situation.orientation = impl::nedToEcef(Orientation {0.0, 0.0, 0.0}, impl::toLla(situation.worldLocation));
  situation.angularVelocity = toAngularVelocity({0.0, 0.0, 1.0});
  situation.angularAcceleration = {0.0, 0.0, 0.0};

  deadReckoner.updateSituation(situation);

  // simulate an update at t=3 with adjustments in both position and orientation
  Situation update;
  update.timeStamp = TimeStamp {std::chrono::seconds(3)};
  update.worldLocation = {300.56, 0.0, 0.0};  // Slid off-axis due to a sudden turn
  update.velocityVector = {56.0, 0.0, 0.0};   // Now moving along Y axis
  update.accelerationVector = {0.0, 0.0, 0.0};
  update.orientation = impl::nedToEcef(Orientation {2.5, 0.2, 0.0}, impl::toLla(situation.worldLocation));
  ;
  update.angularVelocity = toAngularVelocity({0.0, 0.0, 0.5});
  update.angularAcceleration = {0.0, 0.0, 0.0};

  deadReckoner.updateSituation(update);

  // verify convergence of the smooth situation
  const auto currentSituation = deadReckoner.situation(TimeStamp {std::chrono::seconds(3)});
  EXPECT_NEAR(currentSituation.worldLocation.x, update.worldLocation.x, 1e-4);
  EXPECT_NEAR(currentSituation.worldLocation.y, update.worldLocation.y, 1e-4);
  EXPECT_NEAR(currentSituation.velocityVector.x, update.velocityVector.x, 1e-4);
  EXPECT_NEAR(currentSituation.velocityVector.y, update.velocityVector.y, 1e-4);
  EXPECT_NEAR(currentSituation.accelerationVector.x, 0.0, 1e-4);
  EXPECT_NEAR(currentSituation.accelerationVector.y, 0.0, 1e-4);
  EXPECT_NEAR(currentSituation.accelerationVector.z, 0.0, 1e-4);

  // compute the quaternion delta between the smooth orientation and the update orientation
  const auto currentQ = fromOrientationToQuat(currentSituation.orientation);
  const auto targetQ = fromOrientationToQuat(update.orientation);
  const auto deltaQ = currentQ.inverse() * targetQ;

  double errorAngle = 0.0;
  Vec3d errorAxis {};
  deltaQ.getRotate(errorAngle, errorAxis);

  if (constexpr double pid = 3.14159265358979323846; errorAngle > pid)
  {
    errorAngle = 2.0 * pid - errorAngle;
  }

  EXPECT_NEAR(errorAngle, 0.0, 1e-4);
  EXPECT_NEAR(currentSituation.angularVelocity.x, update.angularVelocity.x, 1e-4);
  EXPECT_NEAR(currentSituation.angularVelocity.y, update.angularVelocity.y, 1e-4);
  EXPECT_NEAR(currentSituation.angularVelocity.z, update.angularVelocity.z, 1e-4);
  EXPECT_NEAR(currentSituation.angularAcceleration.x, 0.0, 1e-4);
  EXPECT_NEAR(currentSituation.angularAcceleration.y, 0.0, 1e-4);
  EXPECT_NEAR(currentSituation.angularAcceleration.z, 0.0, 1e-4);
}

/// @test
/// An update less than a microsecond after the previous one leaves the position unchanged and
/// takes the new timestamp.
TEST(DeadReckonerTest, testSubMicrosecondThresholdGuard)
{
  DeadReckonerBase deadReckoner {};

  Situation situation;
  situation.timeStamp = TimeStamp {std::chrono::nanoseconds(0)};
  situation.worldLocation = {0.0, 0.0, 0.0};
  deadReckoner.updateSituation(situation);

  // Create an update exactly 0.5 microseconds ahead (500 nanoseconds)
  // This is strictly LESS than your 1e-6 threshold guard.
  Situation microUpdate = situation;
  microUpdate.timeStamp = TimeStamp {std::chrono::nanoseconds(500)};
  microUpdate.worldLocation = {1.0, 1.0, 1.0};  // Drastic change to check snap behavior

  // The while loop will skip entirely.
  // It will execute: situation.timeStamp = update.timeStamp;
  deadReckoner.updateSituation(microUpdate);

  auto result = deadReckoner.situation(microUpdate.timeStamp);
  EXPECT_EQ(result.timeStamp, microUpdate.timeStamp);

  // check that the situation does not update
  EXPECT_NEAR(result.worldLocation.x, 0.0, 1e-4);
}

/// @test
/// Returns the documented defaults from getConfig on a freshly built reckoner and reflects every
/// field of a replacement configuration after setConfig.
TEST(DeadReckonerTest, setConfig)
{
  TestDeadReckoner dr {};
  auto defaultConfig = dr.getConfig();

  EXPECT_TRUE(defaultConfig.smoothing);
  EXPECT_NEAR(defaultConfig.maxDistance, 100000.0, 0.005);
  EXPECT_EQ(defaultConfig.maxDeltaTime, std::chrono::seconds(1));
  EXPECT_EQ(defaultConfig.smoothingInterval, std::chrono::milliseconds(20));
  EXPECT_EQ(defaultConfig.positionConvergenceTime, std::chrono::milliseconds(500));
  EXPECT_NEAR(defaultConfig.positionDamping, 1.0, 0.005);
  EXPECT_EQ(defaultConfig.orientationConvergenceTime, std::chrono::milliseconds(50));
  EXPECT_NEAR(defaultConfig.orientationDamping, 20.0, 0.005);

  DrConfig newConfig {false, 150000.0, 1, 15};

  dr.setConfig(newConfig);

  auto valueConfig = dr.getConfig();

  EXPECT_EQ(valueConfig.smoothing, newConfig.smoothing);
  EXPECT_EQ(valueConfig.maxDistance, newConfig.maxDistance);
  EXPECT_EQ(valueConfig.maxDeltaTime, newConfig.maxDeltaTime);
  EXPECT_EQ(valueConfig.smoothingInterval, newConfig.smoothingInterval);
  EXPECT_EQ(valueConfig.positionConvergenceTime, newConfig.positionConvergenceTime);
  EXPECT_EQ(valueConfig.positionDamping, newConfig.positionDamping);
  EXPECT_EQ(valueConfig.orientationConvergenceTime, newConfig.orientationConvergenceTime);
  EXPECT_EQ(valueConfig.orientationDamping, newConfig.orientationDamping);
}

/// @test
/// Publishes the smoothed result through the cache: with smoothing active and neither the time
/// nor the distance limit exceeded, a query returns exactly the situation the cache then holds.
TEST(DeadReckonerTest, stuckInTheAir)
{
  DrConfig drConfig = {true, 100000.0, std::chrono::seconds(3)};
  TestDeadReckoner dr(drConfig);

  const sen::TimeStamp t1 {std::chrono::seconds(0)};
  const sen::TimeStamp t2 = t1 + std::chrono::seconds(2);
  const sen::TimeStamp queryTime = t2 + std::chrono::seconds(3);
  const Situation input {false, t1, {100, 200, 200}};

  dr.updateSituation(input);

  [[maybe_unused]] const auto firstSmooth = dr.situation(t2);
  const auto secondSmooth = dr.situation(queryTime);

  EXPECT_EQ(dr.getCachedSituation().worldLocation.x, secondSmooth.worldLocation.x);
  EXPECT_EQ(dr.getCachedSituation().worldLocation.y, secondSmooth.worldLocation.y);
  EXPECT_EQ(dr.getCachedSituation().worldLocation.z, secondSmooth.worldLocation.z);
}

/// @test
/// Reports a zero velocity as not moving and a velocity with components above the 0.1 metre per
/// second floor as moving.
TEST(DeadReckonerTest, isMoving)
{
  const Situation zeroVelocity {false, {}, {}, {}, {}};

  EXPECT_FALSE(impl::isMoving(zeroVelocity.velocityVector));

  const Situation velocity {false, {}, {}, {}, {1.0, 3.0, 4.0}};

  EXPECT_TRUE(impl::isMoving(velocity.velocityVector));
}

/// @test
/// Reports a zero acceleration as not accelerating and an acceleration with components above
/// the 0.1 metre per second squared floor as accelerating.
TEST(DeadReckonerTest, isAccelerating)
{
  const Situation zeroAcceleration {false, {}, {}, {}, {}, {}, {}};

  EXPECT_FALSE(impl::isAccelerating(zeroAcceleration.accelerationVector));

  const Situation acceleration {false, {}, {}, {}, {}, {}, {1.0, 0.01, 2.0}};

  EXPECT_TRUE(impl::isAccelerating(acceleration.accelerationVector));
}

/// @test
/// Reports a zero angular velocity as not rotating and an angular velocity with components
/// above the 0.001 radian per second floor as rotating.
TEST(DeadReckonerTest, isRotating)
{
  const Situation zeroAngularVelocity {false, {}, {}, {}, {}, {}};

  EXPECT_FALSE(impl::isRotating(zeroAngularVelocity.angularVelocity));

  const Situation angularVelocity {false, {}, {}, {}, {}, {3.14, 4.5, 0.02}};

  EXPECT_TRUE(impl::isRotating(angularVelocity.angularVelocity));
}

/// @test
/// Reports the distance threshold as exceeded when any axis of the separation between two
/// locations reaches the threshold, and as not exceeded while all three axes stay below it.
TEST(DeadReckonerTest, maxDistanceExceeded)
{
  Situation initial {false, initialTimeStamp, {4848.75273e3, -291.95876e3, 4120.47542e3}};
  Situation nonExceeded {false, currentTimeStamp, {4853.167e3, -314.163e3, 4113.752e3}};
  Situation exceededX {false, currentTimeStamp, {4651.83742e3, -245.11823e3, 4348.85846e3}};
  Situation exceededY {false, currentTimeStamp, {4756.98798e3, -393.12945e3, 4217.26254e3}};
  Situation exceededZ {false, currentTimeStamp, {4769.75409e3, -307.61021e3, 4225.60801e3}};
  auto threshold = 100000.0;

  EXPECT_FALSE(impl::maxDistanceExceeded(initial.worldLocation, nonExceeded.worldLocation, threshold));
  EXPECT_TRUE(impl::maxDistanceExceeded(initial.worldLocation, exceededX.worldLocation, threshold));
  EXPECT_TRUE(impl::maxDistanceExceeded(initial.worldLocation, exceededY.worldLocation, threshold));
  EXPECT_TRUE(impl::maxDistanceExceeded(initial.worldLocation, exceededZ.worldLocation, threshold));
}

/// @test
/// Reports the rotation threshold as exceeded when the quaternion dot product of the two
/// orientations falls below the threshold: identical orientations never trip a zero threshold,
/// a widely separated pair does.
TEST(DeadReckonerTest, maxRotationExceeded)
{
  Situation initial {false, initialTimeStamp, {}, {}, {10, -20, 35}};
  Situation nonExceeded {false, currentTimeStamp, {}, {}};
  Situation exceeded {false, currentTimeStamp, {}, {90.0, 0, -20.3}};
  auto threshold = 0.00;

  EXPECT_FALSE(impl::maxRotationExceeded(initial.orientation, nonExceeded.orientation, threshold));
  EXPECT_TRUE(impl::maxRotationExceeded(initial.orientation, exceeded.orientation, threshold));
}

}  // namespace sen::util
