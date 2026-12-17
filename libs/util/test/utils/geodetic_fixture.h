// === geodetic_fixture.h ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_UTIL_TEST_UTILS_GEODETIC_FIXTURE_H
#define SEN_LIBS_UTIL_TEST_UTILS_GEODETIC_FIXTURE_H

// sen
#include "sen/core/base/numbers.h"
#include "sen/util/dr/algorithms.h"

// implementation
#include "constants.h"

namespace sen::util
{

/// A frame error shows up as whole metres or metres per second, so the tolerance only has to exclude float noise.
inline constexpr f64 frameError = 1e-3;

/// A level entity on the equator at the prime meridian, heading east. There north is ECEF z, east is ECEF y and
/// down is minus ECEF x; the body's forward is east and its right is south.
[[nodiscard]] inline GeodeticSituation levelOnTheEquatorHeadingEast()
{
  GeodeticSituation geodetic {};
  geodetic.orientation = {halfPi, 0, 0};
  return geodetic;
}

}  // namespace sen::util

#endif  // SEN_LIBS_UTIL_TEST_UTILS_GEODETIC_FIXTURE_H
