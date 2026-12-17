// === dr_test.cpp =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// test support
#include "test_support.h"

// implementation
#include "counts.h"
#include "dr.h"

// sen
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/util/dr/algorithms.h"
#include "sen/util/dr/dead_reckoner.h"
#include "sen/util/dr/dead_reckoner_base.h"
#include "sen/util/dr/settable_dead_reckoner.h"

// google test
#include <gtest/gtest.h>

// std
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <thread>
#include <utility>
#include <vector>

namespace
{

using sen::util::DrConfig;
using sen::util::DrThreshold;
using sen::util::GeodeticSituation;
using sen::util::ReferenceSystem;
using sen::util::Situation;
using sen::util::SpatialAlgorithm;

using sen_c_fixture::oneMillisecond;

constexpr size_t blockBytes = SEN_DR_SITUATION_BYTES;
constexpr int64_t oneSecond = 1'000'000'000;
constexpr int64_t anInstant = 1'782'000'000 * oneSecond;
constexpr uint8_t untouched = 0xAAU;
constexpr int32_t firstAlgorithm = SEN_DR_STATIC;
constexpr int32_t lastAlgorithm = SEN_DR_FVB;

[[nodiscard]] sen::TimeStamp at(int64_t nanoseconds)
{
  return sen::TimeStamp {sen::Duration {std::chrono::nanoseconds(nanoseconds)}};
}

/// A situation whose fields are all distinct, so a field landing in another's slot is seen.
[[nodiscard]] Situation seeded(bool frozen = false)
{
  Situation value;
  value.isFrozen = frozen;
  value.timeStamp = at(anInstant);
  value.worldLocation = {4'000'000.0, 3'000'000.0, 3'500'000.0};
  value.orientation = {0.1F, 0.2F, 0.3F};
  value.velocityVector = {10.0F, -20.0F, 35.0F};
  value.angularVelocity = {0.11F, 0.12F, 0.13F};
  value.accelerationVector = {0.5F, -0.6F, 0.7F};
  value.angularAcceleration = {0.01F, 0.02F, 0.03F};
  return value;
}

/// The C library's own encoder, checked once against Sen's stream below and never taken as the expected bytes.
[[nodiscard]] std::vector<uint8_t> libraryEncode(const Situation& value)
{
  std::vector<uint8_t> bytes;
  sen::ResizableBufferWriter<> writer(bytes);
  sen::OutputStream out(writer);
  sen::c::impl::writeSituation(out, value);
  return bytes;
}

[[nodiscard]] std::vector<uint8_t> libraryEncode(const GeodeticSituation& value)
{
  std::vector<uint8_t> bytes;
  sen::ResizableBufferWriter<> writer(bytes);
  sen::OutputStream out(writer);
  sen::c::impl::writeGeodeticSituation(out, value);
  return bytes;
}

[[nodiscard]] Situation decode(const std::vector<uint8_t>& bytes)
{
  sen::InputStream in(sen::Span<const uint8_t>(bytes.data(), bytes.size()));
  Situation value;
  sen::c::impl::readSituation(in, value);
  return value;
}

/// Sen's own stream writing the fields after the position one by one. With encode() below, it gives the expected
/// bytes every entry and the C library's encoder are checked against, and shares no code with the C library.
template <typename T>
void writeTail(sen::OutputStream& out, const T& value)
{
  for (const auto& number: {value.orientation.psi.get(),
                            value.orientation.theta.get(),
                            value.orientation.phi.get(),
                            value.velocityVector.x.get(),
                            value.velocityVector.y.get(),
                            value.velocityVector.z.get(),
                            value.angularVelocity.x.get(),
                            value.angularVelocity.y.get(),
                            value.angularVelocity.z.get(),
                            value.accelerationVector.x.get(),
                            value.accelerationVector.y.get(),
                            value.accelerationVector.z.get(),
                            value.angularAcceleration.x.get(),
                            value.angularAcceleration.y.get(),
                            value.angularAcceleration.z.get()})
  {
    out.writeFloat32(number);
  }
}

[[nodiscard]] std::vector<uint8_t> encode(const Situation& value)
{
  std::vector<uint8_t> bytes;
  sen::ResizableBufferWriter<> writer(bytes);
  sen::OutputStream out(writer);
  out.writeUInt8(value.isFrozen ? 1U : 0U);
  out.writeTimestamp(value.timeStamp);
  out.writeFloat64(value.worldLocation.x.get());
  out.writeFloat64(value.worldLocation.y.get());
  out.writeFloat64(value.worldLocation.z.get());
  writeTail(out, value);
  return bytes;
}

[[nodiscard]] std::vector<uint8_t> encode(const GeodeticSituation& value)
{
  std::vector<uint8_t> bytes;
  sen::ResizableBufferWriter<> writer(bytes);
  sen::OutputStream out(writer);
  out.writeUInt8(value.isFrozen ? 1U : 0U);
  out.writeTimestamp(value.timeStamp);
  out.writeFloat64(value.worldLocation.latitude.get());
  out.writeFloat64(value.worldLocation.longitude.get());
  out.writeFloat64(value.worldLocation.altitude.get());
  writeTail(out, value);
  return bytes;
}

[[nodiscard]] std::vector<uint8_t> concat(const std::vector<std::vector<uint8_t>>& blocks)
{
  std::vector<uint8_t> bytes;
  for (const auto& block: blocks)
  {
    bytes.insert(bytes.end(), block.begin(), block.end());
  }
  return bytes;
}

[[nodiscard]] std::vector<uint8_t> slot(const std::vector<uint8_t>& bytes, size_t index)
{
  return {bytes.begin() + static_cast<std::ptrdiff_t>(index * blockBytes),
          bytes.begin() + static_cast<std::ptrdiff_t>((index + 1U) * blockBytes)};
}

[[nodiscard]] sen_dr_config defaultsConfig()
{
  sen_dr_config config {};
  config.size = sizeof(sen_dr_config);
  EXPECT_EQ(sen_dr_defaults(&config, nullptr), SEN_OK) << sen_last_error();
  return config;
}

/// The C library's counts, read from the atomics sen_counts_read reads.
[[nodiscard]] std::array<uint64_t, 7> countsNow()
{
  const auto& counts = sen::c::impl::counts();
  return {counts.heldUsers.load(),
          counts.ownedObjects.load(),
          counts.subscriptions.load(),
          counts.registrations.load(),
          counts.pendingCalls.load(),
          counts.mappedBytes.load(),
          counts.detachedHandles.load()};
}

/// Sen's own function for each moving algorithm, in the enum's order from 1.
using DrFunction = Situation (*)(const Situation&, sen::TimeStamp) noexcept;
constexpr std::array<DrFunction, 8> drFunctions {sen::util::drFpw,
                                                 sen::util::drRpw,
                                                 sen::util::drRvw,
                                                 sen::util::drFvw,
                                                 sen::util::drFpb,
                                                 sen::util::drRpb,
                                                 sen::util::drRvb,
                                                 sen::util::drFvb};

/// Exposes the base reckoner's protected smoothing, so the smoothing test compares against it too.
class ExposedReckoner: public sen::util::DeadReckonerBase
{
public:
  using DeadReckonerBase::DeadReckonerBase;
  using DeadReckonerBase::getSmoothSituation;
  using DeadReckonerBase::smooth;
};

[[nodiscard]] std::vector<uint8_t> extrapolateOne(int32_t algorithm, const std::vector<uint8_t>& block, int64_t when)
{
  std::vector<uint8_t> out(blockBytes, untouched);
  size_t needed = 0U;
  EXPECT_EQ(sen_dr_extrapolate(&algorithm, block.data(), block.size(), 1U, when, out.data(), out.size(), &needed),
            SEN_OK)
    << sen_last_error();
  EXPECT_EQ(needed, blockBytes);
  return out;
}

//--------------------------------------------------------------------------------------------------------------
// Layouts and defaults
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the defaults are the numbers Sen's DrConfig and DrThreshold default-construct to, that NULL skips a
/// struct, and that a short struct is refused with nothing written to either.
TEST(SenCDrDefaults, TheNumbersAreSensOwn)
{
  sen_dr_config config {};
  config.size = sizeof(sen_dr_config);
  sen_dr_threshold threshold {};
  threshold.size = sizeof(sen_dr_threshold);
  ASSERT_EQ(sen_dr_defaults(&config, &threshold), SEN_OK) << sen_last_error();

  const DrConfig sensConfig {};
  EXPECT_EQ(config.max_distance_m, sensConfig.maxDistance.get());
  EXPECT_EQ(config.max_delta_ns, sensConfig.maxDeltaTime.getNanoseconds());
  EXPECT_EQ(config.smoothing_interval_ns, sensConfig.smoothingInterval.getNanoseconds());
  EXPECT_EQ(config.position_convergence_ns, sensConfig.positionConvergenceTime.getNanoseconds());
  EXPECT_EQ(config.position_damping, sensConfig.positionDamping.get());
  EXPECT_EQ(config.orientation_convergence_ns, sensConfig.orientationConvergenceTime.getNanoseconds());
  EXPECT_EQ(config.orientation_damping, sensConfig.orientationDamping.get());
  EXPECT_EQ(config.size, sizeof(sen_dr_config));

  const DrThreshold sensThreshold {};
  EXPECT_EQ(threshold.distance_m, sensThreshold.distanceThreshold.get());
  EXPECT_EQ(threshold.orientation_rad, sensThreshold.orientationThreshold.get());
  EXPECT_EQ(threshold.reference_system,
            sensThreshold.referenceSystem == ReferenceSystem::body ? SEN_DR_BODY : SEN_DR_WORLD);

  EXPECT_EQ(sen_dr_defaults(nullptr, nullptr), SEN_OK) << sen_last_error();

  sen_dr_config shortOne {};
  shortOne.size = 8U;
  shortOne.max_distance_m = -1.0;
  sen_dr_threshold other {};
  other.size = sizeof(sen_dr_threshold);
  other.distance_m = -1.0;
  EXPECT_EQ(sen_dr_defaults(&shortOne, &other), SEN_E_INVALID_ARGUMENT);
  EXPECT_STRNE(sen_last_error(), "");
  EXPECT_EQ(shortOne.max_distance_m, -1.0);
  EXPECT_EQ(other.distance_m, -1.0);
}

//--------------------------------------------------------------------------------------------------------------
// The block
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the C library's encoder writes a situation as Sen's own stream writes it, in SEN_DR_SITUATION_BYTES, and
/// reads it back.
TEST(SenCDrCodec, TheBlockIsSensWireEncoding)
{
  const Situation value = seeded();
  const std::vector<uint8_t> bytes = encode(value);
  EXPECT_EQ(bytes.size(), blockBytes);
  EXPECT_EQ(libraryEncode(value), bytes);
  EXPECT_EQ(libraryEncode(decode(bytes)), bytes);

  GeodeticSituation geodetic;
  geodetic.worldLocation = {40.4, -3.7, 650.0};
  geodetic.velocityVector = {10.0F, -20.0F, 35.0F};
  EXPECT_EQ(libraryEncode(geodetic), encode(geodetic));

  // Any non-zero flag is true on the way in and one on the way out.
  std::vector<uint8_t> flagged = bytes;
  flagged[0] = 7U;
  EXPECT_TRUE(decode(flagged).isFrozen);
  EXPECT_EQ(libraryEncode(decode(flagged))[0], 1U);

  // A zeroed block is Sen's default-constructed situation.
  EXPECT_EQ(encode(Situation {}), std::vector<uint8_t>(blockBytes, 0U));
}

//--------------------------------------------------------------------------------------------------------------
// sen_dr_extrapolate
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies each algorithm, on a moving and on a frozen situation, answers bit for bit what Sen's own extrapolate
/// answers, and each moving algorithm what its own dr function answers.
TEST(SenCDrExtrapolate, EachAlgorithmAgreesWithSensOwnFunction)
{
  const int64_t later = anInstant + 2 * oneSecond;
  for (const bool frozen: {false, true})
  {
    const Situation value = seeded(frozen);
    const std::vector<uint8_t> block = encode(value);
    for (int32_t algorithm = firstAlgorithm; algorithm <= lastAlgorithm; ++algorithm)
    {
      const std::vector<uint8_t> answer = extrapolateOne(algorithm, block, later);
      const Situation expected = sen::util::extrapolate(static_cast<SpatialAlgorithm>(algorithm), value, at(later));
      EXPECT_EQ(answer, encode(expected)) << "algorithm " << algorithm << (frozen ? " frozen" : "");
      if (algorithm != firstAlgorithm)
      {
        EXPECT_EQ(answer, encode(drFunctions.at(static_cast<size_t>(algorithm - 1))(value, at(later))))
          << "dr function for " << algorithm;
      }
    }
  }
}

/// @test
/// Verifies a batch of one situation per algorithm answers each slot as a call with that situation alone does,
/// and that an instant before the block's own extrapolates backwards as Sen does.
TEST(SenCDrExtrapolate, ABatchAndAnEarlierInstant)
{
  std::vector<int32_t> algorithms;
  std::vector<Situation> values;
  std::vector<std::vector<uint8_t>> blocks;
  for (int32_t algorithm = firstAlgorithm; algorithm <= lastAlgorithm; ++algorithm)
  {
    algorithms.push_back(algorithm);
    Situation value = seeded();
    value.velocityVector.x = static_cast<float>(algorithm);
    values.push_back(value);
    blocks.push_back(encode(value));
  }
  const std::vector<uint8_t> in = concat(blocks);
  const int64_t later = anInstant + 500 * oneMillisecond;

  std::vector<uint8_t> out(in.size(), untouched);
  size_t needed = 0U;
  ASSERT_EQ(sen_dr_extrapolate(algorithms.data(), in.data(), in.size(), 9U, later, out.data(), out.size(), &needed),
            SEN_OK)
    << sen_last_error();
  EXPECT_EQ(needed, in.size());
  for (size_t index = 0U; index < 9U; ++index)
  {
    EXPECT_EQ(slot(out, index), extrapolateOne(algorithms[index], blocks[index], later)) << "slot " << index;
  }

  const int64_t earlier = anInstant - 300 * oneMillisecond;
  EXPECT_EQ(extrapolateOne(SEN_DR_RVW, blocks[3], earlier),
            encode(sen::util::extrapolate(SpatialAlgorithm::drRVW, values[3], at(earlier))));
}

/// @test
/// Verifies the entry refuses, with nothing written: a zero count, an algorithm out of range in any element, a
/// length off by one, a short buffer with needed set, and the required pointers.
TEST(SenCDrExtrapolate, TheChecksRefuseBeforeAnythingIsWritten)
{
  const std::vector<uint8_t> block = encode(seeded());
  const std::vector<uint8_t> two = concat({block, block});
  std::vector<uint8_t> out(two.size(), untouched);
  const std::vector<uint8_t> pristine = out;
  size_t needed = 99U;
  int32_t algorithms[2] = {SEN_DR_RVW, SEN_DR_RVW};

  EXPECT_EQ(sen_dr_extrapolate(algorithms, two.data(), two.size(), 0U, anInstant, out.data(), out.size(), &needed),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(needed, 0U);
  algorithms[1] = 9;
  EXPECT_EQ(sen_dr_extrapolate(algorithms, two.data(), two.size(), 2U, anInstant, out.data(), out.size(), &needed),
            SEN_E_INVALID_ARGUMENT);
  algorithms[1] = -1;
  EXPECT_EQ(sen_dr_extrapolate(algorithms, two.data(), two.size(), 2U, anInstant, out.data(), out.size(), &needed),
            SEN_E_INVALID_ARGUMENT);
  algorithms[1] = SEN_DR_FVB;
  EXPECT_EQ(sen_dr_extrapolate(algorithms, two.data(), two.size() - 1U, 2U, anInstant, out.data(), out.size(), &needed),
            SEN_E_INVALID_ARGUMENT);
  const std::vector<uint8_t> three = concat({block, block, block});
  EXPECT_EQ(sen_dr_extrapolate(algorithms, three.data(), three.size(), 2U, anInstant, out.data(), out.size(), &needed),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_extrapolate(algorithms, two.data(), two.size(), 2U, anInstant, out.data(), out.size() - 1U, &needed),
            SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(needed, two.size());
  EXPECT_STRNE(sen_last_error(), "");
  EXPECT_EQ(out, pristine);

  EXPECT_EQ(sen_dr_extrapolate(nullptr, two.data(), two.size(), 2U, anInstant, out.data(), out.size(), &needed),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_extrapolate(algorithms, nullptr, two.size(), 2U, anInstant, out.data(), out.size(), &needed),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_extrapolate(algorithms, two.data(), two.size(), 2U, anInstant, nullptr, out.size(), &needed),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_extrapolate(algorithms, two.data(), two.size(), 2U, anInstant, out.data(), out.size(), nullptr),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(out, pristine);
}

/// @test
/// Verifies a count whose blocks' length is more than SIZE_MAX and wraps to the length given is refused by both entries
/// for its length, before an algorithm past the first is read.
TEST(SenCDrExtrapolate, ACountWhoseLengthWrapsToTheOneGivenIsRefused)
{
  // The block size's inverse modulo SIZE_MAX + 1, by Newton's iteration, each step doubling the low bits that are right
  // from three: that many blocks wrap to exactly one byte.
  size_t count = blockBytes;
  for (int step = 0; step < 6; ++step)
  {
    count *= 2U - blockBytes * count;
  }
  ASSERT_EQ(count * blockBytes, 1U);

  uint8_t oneByte[1] = {untouched};
  uint8_t otherByte[1] = {untouched};
  int32_t algorithms[1] = {SEN_DR_RVW};
  size_t needed = 99U;
  EXPECT_EQ(sen_dr_extrapolate(algorithms, oneByte, 1U, count, anInstant, otherByte, 1U, &needed),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_STREQ(sen_last_error(), "situations must be exactly count blocks");
  EXPECT_EQ(needed, 0U);

  EXPECT_EQ(sen_dr_smooth(algorithms, oneByte, 1U, count, otherByte, 1U, nullptr, nullptr), SEN_E_INVALID_ARGUMENT);
  EXPECT_STREQ(sen_last_error(), "smoothed must be exactly count blocks");
  EXPECT_EQ(oneByte[0], untouched);
}

//--------------------------------------------------------------------------------------------------------------
// sen_dr_smooth
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a zeroed state takes the first update whole, that a sequence of gaps advances the state bit for bit as
/// Sen's own smooth does, through the free function and the base reckoner, with Sen's answer for each, and that a
/// gap past the configured maximum takes the guard.
TEST(SenCDrSmooth, TheSequenceAgreesWithSensOwnSmooth)
{
  const int32_t algorithm = SEN_DR_RVW;
  std::vector<uint8_t> state(blockBytes, 0U);
  Situation sensState {};
  ExposedReckoner reckoner;
  const Situation origin = seeded();
  int64_t clock = anInstant;

  auto feed = [&](int64_t gap)
  {
    clock += gap;
    const Situation update = sen::util::drRvw(origin, at(clock));
    const std::vector<uint8_t> updateBytes = encode(update);
    sen_bool answer = untouched;
    EXPECT_EQ(sen_dr_smooth(
                &algorithm, state.data(), state.size(), 1U, updateBytes.data(), updateBytes.size(), nullptr, &answer),
              SEN_OK)
      << sen_last_error();
    const bool sensAnswer = sen::util::smooth(sensState, update, DrConfig {});
    reckoner.smooth(update);
    EXPECT_EQ(answer, sensAnswer ? 1U : 0U) << "gap " << gap;
    EXPECT_EQ(state, encode(sensState)) << "gap " << gap;
    EXPECT_EQ(state, encode(reckoner.getSmoothSituation())) << "base reckoner, gap " << gap;
    return updateBytes;
  };

  // The first update lands on a state whose instant is the epoch: the gap guard replaces it whole.
  const std::vector<uint8_t> first = feed(0);
  EXPECT_EQ(state, first);

  for (const int64_t gap: {16, 40, 100, 200, 500, 1000})
  {
    feed(gap * oneMillisecond);
  }
  const std::vector<uint8_t> past = feed(2000 * oneMillisecond);
  EXPECT_EQ(state, past);
}

/// @test
/// Verifies a repeated instant leaves the state, a frozen update replaces it, a body-referenced algorithm copies
/// the update byte for byte and answers 0, and a NULL config answers as Sen's defaults do.
TEST(SenCDrSmooth, ARepeatedInstantAFrozenUpdateABodyKeyAndTheDefaults)
{
  int32_t algorithm = SEN_DR_RVW;
  const Situation origin = seeded();
  std::vector<uint8_t> state = encode(origin);
  const std::vector<uint8_t> update = encode(sen::util::drRvw(origin, at(anInstant + 100 * oneMillisecond)));

  ASSERT_EQ(sen_dr_smooth(&algorithm, state.data(), state.size(), 1U, update.data(), update.size(), nullptr, nullptr),
            SEN_OK)
    << sen_last_error();
  const std::vector<uint8_t> once = state;
  ASSERT_EQ(sen_dr_smooth(&algorithm, state.data(), state.size(), 1U, update.data(), update.size(), nullptr, nullptr),
            SEN_OK)
    << sen_last_error();
  EXPECT_EQ(state, once);

  Situation frozen = sen::util::drRvw(origin, at(anInstant + 200 * oneMillisecond));
  frozen.isFrozen = true;
  const std::vector<uint8_t> frozenBytes = encode(frozen);
  ASSERT_EQ(
    sen_dr_smooth(&algorithm, state.data(), state.size(), 1U, frozenBytes.data(), frozenBytes.size(), nullptr, nullptr),
    SEN_OK)
    << sen_last_error();
  EXPECT_EQ(state, frozenBytes);

  algorithm = SEN_DR_RVB;
  state = encode(origin);
  sen_bool answer = untouched;
  ASSERT_EQ(sen_dr_smooth(&algorithm, state.data(), state.size(), 1U, update.data(), update.size(), nullptr, &answer),
            SEN_OK)
    << sen_last_error();
  EXPECT_EQ(state, update);
  EXPECT_EQ(answer, 0U);

  algorithm = SEN_DR_RVW;
  const sen_dr_config config = defaultsConfig();
  std::vector<uint8_t> withNull = encode(origin);
  std::vector<uint8_t> withConfig = encode(origin);
  ASSERT_EQ(
    sen_dr_smooth(&algorithm, withNull.data(), withNull.size(), 1U, update.data(), update.size(), nullptr, nullptr),
    SEN_OK);
  ASSERT_EQ(
    sen_dr_smooth(&algorithm, withConfig.data(), withConfig.size(), 1U, update.data(), update.size(), &config, nullptr),
    SEN_OK);
  EXPECT_EQ(withNull, withConfig);
  EXPECT_NE(withNull, encode(origin));
}

/// @test
/// Verifies the entry refuses before any state or answer is touched: a zero count, an algorithm out of range in
/// the second element, either length off by one, a short config, and the required pointers.
TEST(SenCDrSmooth, TheChecksRefuseBeforeAnyStateIsTouched)
{
  const Situation origin = seeded();
  std::vector<uint8_t> states = concat({encode(origin), encode(origin)});
  const std::vector<uint8_t> pristine = states;
  const std::vector<uint8_t> update = encode(sen::util::drRvw(origin, at(anInstant + 100 * oneMillisecond)));
  const std::vector<uint8_t> updates = concat({update, update});
  int32_t algorithms[2] = {SEN_DR_RVW, 9};
  std::vector<sen_bool> answers(2U, untouched);

  EXPECT_EQ(sen_dr_smooth(
              algorithms, states.data(), states.size(), 2U, updates.data(), updates.size(), nullptr, answers.data()),
            SEN_E_INVALID_ARGUMENT);
  algorithms[1] = SEN_DR_RVW;
  EXPECT_EQ(sen_dr_smooth(
              algorithms, states.data(), states.size(), 0U, updates.data(), updates.size(), nullptr, answers.data()),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(
    sen_dr_smooth(
      algorithms, states.data(), states.size(), 2U, updates.data(), updates.size() + 1U, nullptr, answers.data()),
    SEN_E_INVALID_ARGUMENT);
  sen_dr_config shortOne = defaultsConfig();
  shortOne.size = 8U;
  EXPECT_EQ(sen_dr_smooth(
              algorithms, states.data(), states.size(), 2U, updates.data(), updates.size(), &shortOne, answers.data()),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(
    sen_dr_smooth(
      algorithms, states.data(), states.size() + 1U, 2U, updates.data(), updates.size(), nullptr, answers.data()),
    SEN_E_INVALID_ARGUMENT)
    << "the state buffer's length is checked as the updates' is";
  EXPECT_EQ(
    sen_dr_smooth(
      algorithms, states.data(), states.size() - 1U, 2U, updates.data(), updates.size(), nullptr, answers.data()),
    SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(
    sen_dr_smooth(nullptr, states.data(), states.size(), 2U, updates.data(), updates.size(), nullptr, answers.data()),
    SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(
    sen_dr_smooth(algorithms, nullptr, 2U * blockBytes, 2U, updates.data(), updates.size(), nullptr, answers.data()),
    SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(
    sen_dr_smooth(algorithms, states.data(), states.size(), 2U, nullptr, updates.size(), nullptr, answers.data()),
    SEN_E_INVALID_ARGUMENT);
  EXPECT_STRNE(sen_last_error(), "");
  EXPECT_EQ(states, pristine);
  EXPECT_EQ(answers, std::vector<uint8_t>(2U, untouched));
}

//--------------------------------------------------------------------------------------------------------------
// sen_dr_exceeds
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the entry answers what Sen's own staging test answers: a displacement on each axis alone, a rotation
/// alone, both, neither, and a displacement exactly at the threshold, whichever way Sen answers it.
TEST(SenCDrExceeds, AgreesWithSensOwnStagingTest)
{
  const Situation truth = seeded();
  const std::vector<uint8_t> truthBytes = encode(truth);
  const double distance = 1.0;
  const double orientationCos = std::cos(0.05 * 0.5);

  auto check = [&](const Situation& guess)
  {
    const std::vector<uint8_t> guessBytes = encode(guess);
    sen_bool answer = 7U;
    EXPECT_EQ(
      sen_dr_exceeds(
        truthBytes.data(), truthBytes.size(), guessBytes.data(), guessBytes.size(), distance, orientationCos, &answer),
      SEN_OK)
      << sen_last_error();
    const bool expected = sen::util::exceedsThreshold(
      truth.worldLocation, truth.orientation, guess.worldLocation, guess.orientation, distance, orientationCos);
    EXPECT_EQ(answer, expected ? 1U : 0U);
    return expected;
  };

  EXPECT_FALSE(check(truth));
  for (const int axis: {0, 1, 2})
  {
    Situation moved = truth;
    if (axis == 0)
    {
      moved.worldLocation.x = truth.worldLocation.x.get() + 2.0;
    }
    else if (axis == 1)
    {
      moved.worldLocation.y = truth.worldLocation.y.get() - 2.0;
    }
    else
    {
      moved.worldLocation.z = truth.worldLocation.z.get() + 2.0;
    }
    EXPECT_TRUE(check(moved)) << "axis " << axis;
  }
  Situation turned = truth;
  turned.orientation.psi = truth.orientation.psi.get() + 0.2F;
  EXPECT_TRUE(check(turned));
  Situation both = turned;
  both.worldLocation.x = truth.worldLocation.x.get() + 2.0;
  EXPECT_TRUE(check(both));
  Situation nudged = truth;
  nudged.worldLocation.x = truth.worldLocation.x.get() + 0.5;
  EXPECT_FALSE(check(nudged));

  // Exactly at the threshold, the entry agrees with Sen whichever way Sen answers.
  Situation edge = truth;
  edge.worldLocation.x = truth.worldLocation.x.get() + distance;
  static_cast<void>(check(edge));
}

/// @test
/// Verifies a negative distance, a cosine outside [-1, 1], a NaN cosine, a wrong length and a missing out are
/// refused.
TEST(SenCDrExceeds, TheChecksRefuse)
{
  const std::vector<uint8_t> block = encode(seeded());
  sen_bool answer = 7U;
  EXPECT_EQ(sen_dr_exceeds(block.data(), block.size(), block.data(), block.size(), -1.0, 0.5, &answer),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_exceeds(block.data(), block.size(), block.data(), block.size(), 1.0, 1.5, &answer),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_exceeds(block.data(), block.size(), block.data(), block.size(), 1.0, -1.5, &answer),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(
    sen_dr_exceeds(
      block.data(), block.size(), block.data(), block.size(), 1.0, std::numeric_limits<double>::quiet_NaN(), &answer),
    SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_exceeds(block.data(), block.size() - 1U, block.data(), block.size(), 1.0, 0.5, &answer),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_exceeds(block.data(), block.size(), block.data(), block.size(), 1.0, 0.5, nullptr),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_STRNE(sen_last_error(), "");
  EXPECT_EQ(answer, 7U);
}

//--------------------------------------------------------------------------------------------------------------
// sen_dr_classify
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a still, a moving, a rotating and an accelerating situation, under each frame, and an entity turning on
/// the spot, are classified as Sen's own classify classifies them.
TEST(SenCDrClassify, TheOutcomesAgreeWithSensOwnClassify)
{
  auto check = [](const Situation& value, int32_t frame, ReferenceSystem sensFrame)
  {
    const std::vector<uint8_t> bytes = encode(value);
    int32_t answer = -1;
    EXPECT_EQ(sen_dr_classify(bytes.data(), bytes.size(), frame, &answer), SEN_OK) << sen_last_error();
    EXPECT_EQ(answer, static_cast<int32_t>(sen::util::classify(value, sensFrame)));
  };

  Situation still;
  still.worldLocation = {4'000'000.0, 3'000'000.0, 3'500'000.0};
  Situation moving = still;
  moving.velocityVector = {1.0F, 0.0F, 0.0F};
  Situation rotating = moving;
  rotating.angularVelocity = {0.0F, 0.0F, 0.5F};
  Situation accelerating = still;
  accelerating.accelerationVector = {0.0F, 1.0F, 0.0F};
  Situation both = accelerating;
  both.angularVelocity = {0.5F, 0.0F, 0.0F};
  Situation turningOnTheSpot = still;
  turningOnTheSpot.angularVelocity = {0.0F, 0.0F, 0.5F};

  for (const auto& [frame, sensFrame]:
       {std::pair {SEN_DR_WORLD, ReferenceSystem::world}, std::pair {SEN_DR_BODY, ReferenceSystem::body}})
  {
    for (const Situation* value: {&still, &moving, &rotating, &accelerating, &both, &turningOnTheSpot})
    {
      check(*value, frame, sensFrame);
    }
  }
}

/// @test
/// Verifies the unknown frame, a frame past SEN_DR_BODY, a wrong length and the required pointers are refused.
TEST(SenCDrClassify, TheChecksRefuse)
{
  const std::vector<uint8_t> block = encode(seeded());
  int32_t answer = -1;
  EXPECT_EQ(sen_dr_classify(block.data(), block.size(), SEN_DR_UNKNOWN, &answer), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_classify(block.data(), block.size(), 3, &answer), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_classify(block.data(), block.size() + 1U, SEN_DR_WORLD, &answer), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_classify(nullptr, block.size(), SEN_DR_WORLD, &answer), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_classify(block.data(), block.size(), SEN_DR_WORLD, nullptr), SEN_E_INVALID_ARGUMENT);
  EXPECT_STRNE(sen_last_error(), "");
  EXPECT_EQ(answer, -1);
}

//--------------------------------------------------------------------------------------------------------------
// sen_dr_to_geodetic and sen_dr_from_geodetic
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the conversion to geodetic answers what Sen's public conversion answers for every algorithm, bit for
/// bit; that the same vectors under a body key and a world key answer differently, read in the body axes and in
/// Earth-centred ones; and refuses an algorithm outside 0 to 8, a wrong length and a short buffer with nothing written.
TEST(SenCDrGeodetic, ToGeodeticIsSensPublicConversion)
{
  const Situation value = seeded();
  const std::vector<uint8_t> block = encode(value);
  size_t needed = 0U;
  for (int32_t algorithm = firstAlgorithm; algorithm <= lastAlgorithm; ++algorithm)
  {
    std::vector<uint8_t> out(blockBytes, untouched);
    ASSERT_EQ(sen_dr_to_geodetic(algorithm, block.data(), block.size(), out.data(), out.size(), &needed), SEN_OK)
      << sen_last_error();
    EXPECT_EQ(needed, blockBytes);
    EXPECT_EQ(out, encode(sen::util::toGeodeticSituation(static_cast<SpatialAlgorithm>(algorithm), value)))
      << "algorithm " << algorithm;
  }

  std::vector<uint8_t> world(blockBytes, untouched);
  std::vector<uint8_t> body(blockBytes, untouched);
  ASSERT_EQ(sen_dr_to_geodetic(SEN_DR_FPW, block.data(), block.size(), world.data(), world.size(), &needed), SEN_OK);
  ASSERT_EQ(sen_dr_to_geodetic(SEN_DR_FPB, block.data(), block.size(), body.data(), body.size(), &needed), SEN_OK);
  EXPECT_NE(body, world);

  std::vector<uint8_t> untouchedOut(blockBytes, untouched);
  for (const int32_t algorithm: {firstAlgorithm - 1, lastAlgorithm + 1})
  {
    EXPECT_EQ(
      sen_dr_to_geodetic(algorithm, block.data(), block.size(), untouchedOut.data(), untouchedOut.size(), &needed),
      SEN_E_INVALID_ARGUMENT);
    EXPECT_EQ(needed, 0U);
  }
  EXPECT_EQ(
    sen_dr_to_geodetic(SEN_DR_RVW, block.data(), block.size() - 1U, untouchedOut.data(), untouchedOut.size(), &needed),
    SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_dr_to_geodetic(SEN_DR_RVW, block.data(), block.size(), untouchedOut.data(), blockBytes - 1U, &needed),
            SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(needed, blockBytes);
  EXPECT_EQ(untouchedOut, std::vector<uint8_t>(blockBytes, untouched));
}

/// @test
/// Verifies the conversion from geodetic answers what Sen's public conversion answers under each frame, that the two
/// frames answer differently, accepts the boundary values, and refuses a frame other than world or body and a
/// latitude or longitude outside its range with no exception and nothing written.
TEST(SenCDrGeodetic, FromGeodeticIsSensPublicConversionAndRefusesOutOfRange)
{
  GeodeticSituation value;
  value.timeStamp = at(anInstant);
  value.worldLocation = {40.4, -3.7, 650.0};
  value.orientation = {0.1F, 0.2F, 0.3F};
  value.velocityVector = {10.0F, -20.0F, 35.0F};
  value.angularVelocity = {0.11F, 0.12F, 0.13F};
  value.accelerationVector = {0.5F, -0.6F, 0.7F};
  value.angularAcceleration = {0.01F, 0.02F, 0.03F};
  const std::vector<uint8_t> block = encode(value);
  std::vector<uint8_t> world(blockBytes, untouched);
  size_t needed = 0U;
  ASSERT_EQ(sen_dr_from_geodetic(block.data(), block.size(), SEN_DR_WORLD, world.data(), world.size(), &needed), SEN_OK)
    << sen_last_error();
  EXPECT_EQ(needed, blockBytes);
  EXPECT_EQ(world, encode(sen::util::toSituation(value, ReferenceSystem::world)));
  EXPECT_EQ(world, encode(sen::util::toSituation(value)));
  std::vector<uint8_t> body(blockBytes, untouched);
  ASSERT_EQ(sen_dr_from_geodetic(block.data(), block.size(), SEN_DR_BODY, body.data(), body.size(), &needed), SEN_OK)
    << sen_last_error();
  EXPECT_EQ(body, encode(sen::util::toSituation(value, ReferenceSystem::body)));
  EXPECT_NE(body, world);

  std::vector<uint8_t> out(blockBytes, untouched);
  for (const auto& [latitude, longitude]: {std::pair {90.0, 180.0}, std::pair {-90.0, -180.0}})
  {
    GeodeticSituation edge = value;
    edge.worldLocation = {latitude, longitude, 0.0};
    const std::vector<uint8_t> edgeBytes = encode(edge);
    EXPECT_EQ(sen_dr_from_geodetic(edgeBytes.data(), edgeBytes.size(), SEN_DR_WORLD, out.data(), out.size(), &needed),
              SEN_OK)
      << sen_last_error();
  }

  std::vector<uint8_t> pristine(blockBytes, untouched);
  for (const int32_t frame: {static_cast<int32_t>(SEN_DR_UNKNOWN), static_cast<int32_t>(SEN_DR_BODY) + 1})
  {
    EXPECT_EQ(sen_dr_from_geodetic(block.data(), block.size(), frame, pristine.data(), pristine.size(), &needed),
              SEN_E_INVALID_ARGUMENT);
    EXPECT_EQ(needed, 0U);
  }

  // The out-of-range values are written into the bytes, since Sen's quantities refuse to hold them.
  std::vector<uint8_t> bad = block;
  const double latitude = 91.0;
  std::memcpy(bad.data() + 9, &latitude, sizeof latitude);
  EXPECT_EQ(sen_dr_from_geodetic(bad.data(), bad.size(), SEN_DR_WORLD, pristine.data(), pristine.size(), &needed),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_STRNE(sen_last_error(), "");
  bad = block;
  const double longitude = -181.0;
  std::memcpy(bad.data() + 17, &longitude, sizeof longitude);
  EXPECT_EQ(sen_dr_from_geodetic(bad.data(), bad.size(), SEN_DR_WORLD, pristine.data(), pristine.size(), &needed),
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(pristine, std::vector<uint8_t>(blockBytes, untouched));
}

//--------------------------------------------------------------------------------------------------------------
// Any thread, nothing held
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies every entry answers the same bytes from another thread as from this one, and that a batch of every
/// entry moves none of the C library's counts.
TEST(SenCDrAnyThread, EveryEntryAnswersTheSameOffThisThreadAndHoldsNothing)
{
  const std::array<uint64_t, 7> before = countsNow();
  const Situation value = seeded();
  const std::vector<uint8_t> block = encode(value);
  const int64_t later = anInstant + oneSecond;

  auto batch = [&]()
  {
    std::vector<uint8_t> result;
    int32_t algorithm = SEN_DR_RVW;
    std::vector<uint8_t> out(blockBytes, 0U);
    size_t needed = 0U;
    EXPECT_EQ(sen_dr_extrapolate(&algorithm, block.data(), block.size(), 1U, later, out.data(), out.size(), &needed),
              SEN_OK);
    result.insert(result.end(), out.begin(), out.end());
    std::vector<uint8_t> state = block;
    EXPECT_EQ(sen_dr_smooth(&algorithm, state.data(), state.size(), 1U, out.data(), out.size(), nullptr, nullptr),
              SEN_OK);
    result.insert(result.end(), state.begin(), state.end());
    sen_bool exceeded = 0U;
    EXPECT_EQ(sen_dr_exceeds(block.data(), block.size(), out.data(), out.size(), 1.0, 0.99, &exceeded), SEN_OK);
    result.push_back(exceeded);
    int32_t staged = -1;
    EXPECT_EQ(sen_dr_classify(block.data(), block.size(), SEN_DR_BODY, &staged), SEN_OK);
    result.push_back(static_cast<uint8_t>(staged));
    std::vector<uint8_t> geodetic(blockBytes, 0U);
    EXPECT_EQ(sen_dr_to_geodetic(SEN_DR_RVB, block.data(), block.size(), geodetic.data(), geodetic.size(), &needed),
              SEN_OK);
    result.insert(result.end(), geodetic.begin(), geodetic.end());
    std::vector<uint8_t> back(blockBytes, 0U);
    EXPECT_EQ(sen_dr_from_geodetic(geodetic.data(), geodetic.size(), SEN_DR_BODY, back.data(), back.size(), &needed),
              SEN_OK);
    result.insert(result.end(), back.begin(), back.end());
    sen_dr_config config {};
    config.size = sizeof config;
    EXPECT_EQ(sen_dr_defaults(&config, nullptr), SEN_OK);
    result.push_back(static_cast<uint8_t>(config.max_delta_ns / oneSecond));
    return result;
  };

  const std::vector<uint8_t> here = batch();
  std::vector<uint8_t> there;
  std::thread other([&]() { there = batch(); });
  other.join();
  EXPECT_EQ(there, here);
  EXPECT_EQ(countsNow(), before);
}

}  // namespace
