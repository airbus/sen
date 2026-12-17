// === netn_values.cpp =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "netn_values.h"

// generated code
#include "hla.stl.h"
#include "netn/netn-base.xml.h"
#include "rpr/rpr-base_v2.0.xml.h"

// std
#include <array>
#include <cstdint>
#include <string>
#include <utility>

namespace harness
{

namespace
{

constexpr uint64_t activityEnumerators = 348;

[[nodiscard]] rpr::WorldLocationStruct location(uint64_t x, uint64_t y, uint64_t z)
{
  rpr::WorldLocationStruct point;
  point.x = static_cast<double>(x);
  point.y = static_cast<double>(y);
  point.z = static_cast<double>(z);
  return point;
}

}  // namespace

netn::UuidArrayOfHLAbyte16 expectedUuid(uint64_t a, uint64_t b)
{
  std::array<uint8_t, 16> bytes {};
  for (unsigned k = 0; k < 8; ++k)
  {
    bytes.at(k) = static_cast<uint8_t>(a >> (56U - 8U * k));
    bytes.at(8U + k) = static_cast<uint8_t>(b >> (56U - 8U * k));
  }
  return {bytes.begin(), bytes.end()};
}

netn::ActiveStatusEnum8 expectedStatus(uint64_t s) noexcept { return static_cast<netn::ActiveStatusEnum8>(s % 3U); }

netn::MaybeUuidArrayOfHLAbyte16 expectedSourceUnit(uint64_t s, uint64_t i)
{
  netn::MaybeUuidArrayOfHLAbyte16 value;
  if (s % 2U != 0)
  {
    value.emplace(expectedUuid(s, i));
  }
  return value;
}

netn::MaybeArrayOfUuid expectedEmbeddedUnitList(uint64_t s)
{
  netn::MaybeArrayOfUuid value;
  if (s % 3U != 0)
  {
    netn::ArrayOfUuid list;
    for (uint64_t k = 0; k < s % 4U; ++k)
    {
      list.push_back(expectedUuid(s, k));
    }
    value.emplace(list);
  }
  return value;
}

std::string expectedCallsign(uint64_t p, uint64_t i) { return "NETN-" + std::to_string(p) + "-" + std::to_string(i); }

netn::AggregateMissionEnum16 expectedActivityEnumerator(uint64_t s) noexcept
{
  return static_cast<netn::AggregateMissionEnum16>(s % activityEnumerators);
}

netn::MaybeAggregateMissionEnum16 expectedActivity(uint64_t s)
{
  netn::MaybeAggregateMissionEnum16 value;
  if (s % 5U != 0)
  {
    value.emplace(expectedActivityEnumerator(s));
  }
  return value;
}

netn::MaybePathVariantStruct expectedRoute(uint64_t s, uint64_t i)
{
  netn::MaybePathVariantStruct value;
  if (s % 7U == 0)
  {
    return value;
  }
  if (s % 2U == 0)
  {
    netn::ArrayOfWorldLocationStruct waypoints;
    for (uint64_t k = 0; k < s % 3U + 1U; ++k)
    {
      waypoints.push_back(location(s, k, i));
    }
    value.emplace(netn::PathVariantStruct {std::in_place_index<0>, waypoints});
  }
  else
  {
    value.emplace(netn::PathVariantStruct {std::in_place_index<1>, expectedUuid(s, i)});
  }
  return value;
}

netn::MaybePointVariantStruct expectedDestination(uint64_t s, uint64_t i, uint64_t p)
{
  netn::MaybePointVariantStruct value;
  if (s % 11U == 0)
  {
    return value;
  }
  if ((s + 1U) % 2U == 0)
  {
    value.emplace(netn::PointVariantStruct {std::in_place_index<0>, location(s, i, p)});
  }
  else
  {
    value.emplace(netn::PointVariantStruct {std::in_place_index<1>, expectedUuid(i, s)});
  }
  return value;
}

hla::MaybeString expectedSymbolId(uint64_t s, uint64_t i)
{
  hla::MaybeString value;
  if (s % 13U != 0)
  {
    value.emplace("S" + std::to_string(s) + "-" + std::to_string(i));
  }
  return value;
}

}  // namespace harness
