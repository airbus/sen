// === dr.cpp ==========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "dr.h"

#include "sen/c/sen.h"

// implementation
#include "bounded_writer.h"
#include "last_error.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/util/dr/algorithms.h"
#include "sen/util/dr/settable_dead_reckoner.h"

// std
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>

namespace sen::c::impl
{

namespace
{

/// The fields after the position, which the two blocks share by name.
template <typename T>
void readCommon(sen::InputStream& in, T& out)
{
  f32 value = 0.0F;
  in.readFloat32(value);
  out.orientation.psi = value;
  in.readFloat32(value);
  out.orientation.theta = value;
  in.readFloat32(value);
  out.orientation.phi = value;
  in.readFloat32(value);
  out.velocityVector.x = value;
  in.readFloat32(value);
  out.velocityVector.y = value;
  in.readFloat32(value);
  out.velocityVector.z = value;
  in.readFloat32(value);
  out.angularVelocity.x = value;
  in.readFloat32(value);
  out.angularVelocity.y = value;
  in.readFloat32(value);
  out.angularVelocity.z = value;
  in.readFloat32(value);
  out.accelerationVector.x = value;
  in.readFloat32(value);
  out.accelerationVector.y = value;
  in.readFloat32(value);
  out.accelerationVector.z = value;
  in.readFloat32(value);
  out.angularAcceleration.x = value;
  in.readFloat32(value);
  out.angularAcceleration.y = value;
  in.readFloat32(value);
  out.angularAcceleration.z = value;
}

template <typename T>
void writeCommon(sen::OutputStream& out, const T& value)
{
  out.writeFloat32(value.orientation.psi.get());
  out.writeFloat32(value.orientation.theta.get());
  out.writeFloat32(value.orientation.phi.get());
  out.writeFloat32(value.velocityVector.x.get());
  out.writeFloat32(value.velocityVector.y.get());
  out.writeFloat32(value.velocityVector.z.get());
  out.writeFloat32(value.angularVelocity.x.get());
  out.writeFloat32(value.angularVelocity.y.get());
  out.writeFloat32(value.angularVelocity.z.get());
  out.writeFloat32(value.accelerationVector.x.get());
  out.writeFloat32(value.accelerationVector.y.get());
  out.writeFloat32(value.accelerationVector.z.get());
  out.writeFloat32(value.angularAcceleration.x.get());
  out.writeFloat32(value.angularAcceleration.y.get());
  out.writeFloat32(value.angularAcceleration.z.get());
}

}  // namespace

void readSituation(sen::InputStream& in, sen::util::Situation& out)
{
  uint8_t frozen = 0U;
  in.readUInt8(frozen);
  out.isFrozen = frozen != 0U;
  in.readTimeStamp(out.timeStamp);
  f64 value = 0.0;
  in.readFloat64(value);
  out.worldLocation.x = value;
  in.readFloat64(value);
  out.worldLocation.y = value;
  in.readFloat64(value);
  out.worldLocation.z = value;
  readCommon(in, out);
}

void writeSituation(sen::OutputStream& out, const sen::util::Situation& value)
{
  out.writeUInt8(value.isFrozen ? 1U : 0U);
  out.writeTimestamp(value.timeStamp);
  out.writeFloat64(value.worldLocation.x.get());
  out.writeFloat64(value.worldLocation.y.get());
  out.writeFloat64(value.worldLocation.z.get());
  writeCommon(out, value);
}

bool readGeodeticSituation(sen::InputStream& in, sen::util::GeodeticSituation& out, std::string& reason)
{
  sen::util::GeodeticSituation read;
  uint8_t frozen = 0U;
  in.readUInt8(frozen);
  read.isFrozen = frozen != 0U;
  in.readTimeStamp(read.timeStamp);
  f64 latitude = 0.0;
  f64 longitude = 0.0;
  f64 altitude = 0.0;
  in.readFloat64(latitude);
  in.readFloat64(longitude);
  in.readFloat64(altitude);
  if (std::isnan(latitude) || latitude < sen::util::LatitudeDegrees::min || latitude > sen::util::LatitudeDegrees::max)
  {
    reason = "latitude must lie in [-90, 90] degrees";
    return false;
  }
  if (std::isnan(longitude) || longitude < sen::util::LongitudeDegrees::min ||
      longitude > sen::util::LongitudeDegrees::max)
  {
    reason = "longitude must lie in [-180, 180] degrees";
    return false;
  }
  read.worldLocation.latitude = latitude;
  read.worldLocation.longitude = longitude;
  read.worldLocation.altitude = altitude;
  readCommon(in, read);
  out = read;
  return true;
}

void writeGeodeticSituation(sen::OutputStream& out, const sen::util::GeodeticSituation& value)
{
  out.writeUInt8(value.isFrozen ? 1U : 0U);
  out.writeTimestamp(value.timeStamp);
  out.writeFloat64(value.worldLocation.latitude.get());
  out.writeFloat64(value.worldLocation.longitude.get());
  out.writeFloat64(value.worldLocation.altitude.get());
  writeCommon(out, value);
}

}  // namespace sen::c::impl

namespace
{

using sen::c::impl::BoundedWriter;
using sen::c::impl::fail;
using sen::c::impl::guard;
using sen::c::impl::situationBlockBytes;
using sen::util::DrConfig;
using sen::util::GeodeticSituation;
using sen::util::ReferenceSystem;
using sen::util::Situation;
using sen::util::SpatialAlgorithm;

[[nodiscard]] bool algorithmInRange(int32_t value) noexcept
{
  return value >= static_cast<int32_t>(SEN_DR_STATIC) && value <= static_cast<int32_t>(SEN_DR_FVB);
}

[[nodiscard]] bool toReferenceSystem(int32_t value, ReferenceSystem& out) noexcept
{
  switch (value)
  {
    case SEN_DR_WORLD:
      out = ReferenceSystem::world;
      return true;
    case SEN_DR_BODY:
      out = ReferenceSystem::body;
      return true;
    default:
      return false;
  }
}

[[nodiscard]] int32_t fromReferenceSystem(ReferenceSystem value) noexcept
{
  return value == ReferenceSystem::body ? SEN_DR_BODY : SEN_DR_WORLD;
}

[[nodiscard]] sen::Duration nanoseconds(int64_t value) noexcept
{
  return sen::Duration {std::chrono::nanoseconds(value)};
}

/// The fields the published smoothing reads; the rest of Sen's struct stays at its defaults.
[[nodiscard]] DrConfig toDrConfig(const sen_dr_config& config)
{
  DrConfig result;
  result.maxDistance = config.max_distance_m;
  result.maxDeltaTime = nanoseconds(config.max_delta_ns);
  result.smoothingInterval = nanoseconds(config.smoothing_interval_ns);
  result.positionConvergenceTime = nanoseconds(config.position_convergence_ns);
  result.positionDamping = config.position_damping;
  result.orientationConvergenceTime = nanoseconds(config.orientation_convergence_ns);
  result.orientationDamping = config.orientation_damping;
  return result;
}

[[nodiscard]] sen::InputStream over(const uint8_t* bytes, size_t len) noexcept
{
  // The stream's constructor is explicit, so the braced return the check asks for does not compile.
  return sen::InputStream(sen::Span<const uint8_t>(bytes, len));  // NOLINT(modernize-return-braced-init-list)
}

/// One block's length, checked before any read.
[[nodiscard]] bool oneBlock(size_t len) noexcept { return len == situationBlockBytes; }

/// Whether len is exactly count blocks. A count too large for its blocks' length to be a size_t is refused before the
/// product is taken: wrapped, it could equal a short len.
[[nodiscard]] bool countBlocks(size_t len, size_t count) noexcept
{
  return count <= std::numeric_limits<size_t>::max() / situationBlockBytes && len == count * situationBlockBytes;
}

}  // namespace

extern "C"
{

sen_status sen_dr_defaults(sen_dr_config* config, sen_dr_threshold* threshold)
{
  return guard(
    [&]() -> sen_status
    {
      if (config != nullptr && config->size != sizeof(sen_dr_config))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "config.size is not this library's sizeof(sen_dr_config)");
      }
      if (threshold != nullptr && threshold->size != sizeof(sen_dr_threshold))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "threshold.size is not this library's sizeof(sen_dr_threshold)");
      }

      if (config != nullptr)
      {
        const DrConfig defaults {};
        config->reserved0 = 0U;
        config->max_distance_m = defaults.maxDistance.get();
        config->max_delta_ns = defaults.maxDeltaTime.getNanoseconds();
        config->smoothing_interval_ns = defaults.smoothingInterval.getNanoseconds();
        config->position_convergence_ns = defaults.positionConvergenceTime.getNanoseconds();
        config->position_damping = defaults.positionDamping.get();
        config->orientation_convergence_ns = defaults.orientationConvergenceTime.getNanoseconds();
        config->orientation_damping = defaults.orientationDamping.get();
      }
      if (threshold != nullptr)
      {
        const sen::util::DrThreshold defaults {};
        threshold->reserved0 = 0U;
        threshold->distance_m = defaults.distanceThreshold.get();
        threshold->orientation_rad = defaults.orientationThreshold.get();
        threshold->reference_system = fromReferenceSystem(defaults.referenceSystem);
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_dr_extrapolate(const int32_t* algorithms,
                              const uint8_t* situations,
                              size_t situations_len,
                              size_t count,
                              sen_timestamp_ns at,
                              uint8_t* out,
                              size_t cap,
                              size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      if (algorithms == nullptr || situations == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "algorithms, situations, out and needed are required");
      }
      *needed = 0U;
      if (count == 0U)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "count must be at least one");
      }
      if (!countBlocks(situations_len, count))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "situations must be exactly count blocks");
      }
      for (size_t block = 0U; block < count; ++block)
      {
        if (!algorithmInRange(algorithms[block]))  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        {
          return fail(SEN_E_INVALID_ARGUMENT, "an algorithm is outside 0 to 8");
        }
      }
      *needed = count * situationBlockBytes;
      if (cap < *needed)
      {
        return fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for count blocks");
      }

      sen::InputStream in = over(situations, situations_len);
      BoundedWriter writer(out, cap);
      sen::OutputStream stream(writer);
      const sen::TimeStamp instant {nanoseconds(at)};
      for (size_t block = 0U; block < count; ++block)
      {
        Situation value;
        sen::c::impl::readSituation(in, value);
        const auto algorithm = static_cast<SpatialAlgorithm>(algorithms[block]);  // NOLINT
        sen::c::impl::writeSituation(stream, sen::util::extrapolate(algorithm, value, instant));
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_dr_smooth(const int32_t* algorithms,
                         uint8_t* smoothed,
                         size_t smoothed_len,
                         size_t count,
                         const uint8_t* updates,
                         size_t updates_len,
                         const sen_dr_config* config,
                         sen_bool* answers)
{
  return guard(
    [&]() -> sen_status
    {
      if (algorithms == nullptr || smoothed == nullptr || updates == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "algorithms, smoothed and updates are required");
      }
      if (count == 0U)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "count must be at least one");
      }
      if (!countBlocks(smoothed_len, count))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "smoothed must be exactly count blocks");
      }
      if (!countBlocks(updates_len, count))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "updates must be exactly count blocks");
      }
      for (size_t at = 0U; at < count; ++at)
      {
        if (!algorithmInRange(algorithms[at]))  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        {
          return fail(SEN_E_INVALID_ARGUMENT, "an algorithm is outside 0 to 8");
        }
      }
      if (config != nullptr && config->size != sizeof(sen_dr_config))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "config.size is not this library's sizeof(sen_dr_config)");
      }
      const DrConfig settings = config == nullptr ? DrConfig {} : toDrConfig(*config);

      for (size_t at = 0U; at < count; ++at)
      {
        uint8_t* slot = smoothed + at * situationBlockBytes;                   // NOLINT
        const uint8_t* update = updates + at * situationBlockBytes;            // NOLINT
        const auto algorithm = static_cast<SpatialAlgorithm>(algorithms[at]);  // NOLINT
        if (sen::util::isBodyReferenced(algorithm))
        {
          std::memcpy(slot, update, situationBlockBytes);
          if (answers != nullptr)
          {
            answers[at] = 0U;  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
          }
          continue;
        }
        Situation state;
        sen::InputStream stateIn = over(slot, situationBlockBytes);
        sen::c::impl::readSituation(stateIn, state);
        Situation fresh;
        sen::InputStream updateIn = over(update, situationBlockBytes);
        sen::c::impl::readSituation(updateIn, fresh);
        const bool smoothedHere = sen::util::smooth(state, fresh, settings);
        if (answers != nullptr)
        {
          answers[at] = smoothedHere ? 1U : 0U;  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        }
        BoundedWriter writer(slot, situationBlockBytes);
        sen::OutputStream stream(writer);
        sen::c::impl::writeSituation(stream, state);
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_dr_exceeds(const uint8_t* truth,
                          size_t truth_len,
                          const uint8_t* extrapolated,
                          size_t extrapolated_len,
                          double distance_m,
                          double orientation_cos,
                          sen_bool* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (truth == nullptr || extrapolated == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "truth, extrapolated and out are required");
      }
      if (!oneBlock(truth_len) || !oneBlock(extrapolated_len))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "truth and extrapolated must each be one block");
      }
      if (distance_m < 0.0)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "distance_m cannot be negative");
      }
      if (std::isnan(orientation_cos) || orientation_cos < -1.0 || orientation_cos > 1.0)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "orientation_cos must lie in [-1, 1]");
      }

      Situation data;
      sen::InputStream truthIn = over(truth, truth_len);
      sen::c::impl::readSituation(truthIn, data);
      Situation guess;
      sen::InputStream guessIn = over(extrapolated, extrapolated_len);
      sen::c::impl::readSituation(guessIn, guess);
      const bool exceeded = sen::util::exceedsThreshold(
        data.worldLocation, data.orientation, guess.worldLocation, guess.orientation, distance_m, orientation_cos);
      *out = exceeded ? 1U : 0U;

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_dr_classify(const uint8_t* situation, size_t situation_len, int32_t reference_system, int32_t* algorithm)
{
  return guard(
    [&]() -> sen_status
    {
      if (situation == nullptr || algorithm == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "situation and algorithm are required");
      }
      if (!oneBlock(situation_len))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "situation must be one block");
      }
      ReferenceSystem frame = ReferenceSystem::world;
      if (!toReferenceSystem(reference_system, frame))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "reference_system must be SEN_DR_WORLD or SEN_DR_BODY");
      }

      Situation value;
      sen::InputStream in = over(situation, situation_len);
      sen::c::impl::readSituation(in, value);
      *algorithm = static_cast<int32_t>(sen::util::classify(value, frame));

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_dr_to_geodetic(int32_t algorithm,
                              const uint8_t* situation,
                              size_t situation_len,
                              uint8_t* out,
                              size_t cap,
                              size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      if (situation == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "situation, out and needed are required");
      }
      *needed = 0U;
      if (!oneBlock(situation_len))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "situation must be one block");
      }
      if (!algorithmInRange(algorithm))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "the algorithm is outside 0 to 8");
      }
      *needed = situationBlockBytes;
      if (cap < *needed)
      {
        return fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for one block");
      }

      Situation value;
      sen::InputStream in = over(situation, situation_len);
      sen::c::impl::readSituation(in, value);
      BoundedWriter writer(out, cap);
      sen::OutputStream stream(writer);
      sen::c::impl::writeGeodeticSituation(
        stream, sen::util::toGeodeticSituation(static_cast<SpatialAlgorithm>(algorithm), value));

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_dr_from_geodetic(const uint8_t* geodetic,
                                size_t geodetic_len,
                                int32_t reference_system,
                                uint8_t* out,
                                size_t cap,
                                size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      if (geodetic == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "geodetic, out and needed are required");
      }
      *needed = 0U;
      if (!oneBlock(geodetic_len))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "geodetic must be one block");
      }
      ReferenceSystem frame = ReferenceSystem::world;
      if (!toReferenceSystem(reference_system, frame))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "reference_system must be SEN_DR_WORLD or SEN_DR_BODY");
      }
      *needed = situationBlockBytes;
      if (cap < *needed)
      {
        return fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for one block");
      }

      GeodeticSituation value;
      std::string reason;
      sen::InputStream in = over(geodetic, geodetic_len);
      if (!sen::c::impl::readGeodeticSituation(in, value, reason))
      {
        return fail(SEN_E_INVALID_ARGUMENT, reason);
      }
      BoundedWriter writer(out, cap);
      sen::OutputStream stream(writer);
      sen::c::impl::writeSituation(stream, sen::util::toSituation(value, frame));

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
