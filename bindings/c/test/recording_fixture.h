// === recording_fixture.h =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_TEST_RECORDING_FIXTURE_H
#define SEN_C_TEST_RECORDING_FIXTURE_H

// std
#include <cstdint>
#include <filesystem>
#include <string_view>

namespace sen::c::test
{

/// The folder writeRecording makes inside the folder it is given.
inline constexpr std::string_view recordingName = "recorded";

/// The second of the epoch the recording starts at; each entry is a whole number of seconds after it.
inline constexpr int64_t recordingStart = 1700000000;

/// Writes, through Sen's db library, alpha (a Recorded) and beta (a RecordedChild): created and indexed at +0 s,
/// keyframes at +1 s and +5 s, alpha's label "relabelled" at +2 s, its moved({3, 4}, "north") at +3 s, beta's deletion
/// at +4 s; and annotations: an f64 0.5 at +2 s, a Point {7, 8} at +3 s, and at +4 s a Choice holding Mode 7, which
/// has no enumerator, and a Height of 500, above its maximum. The .cpp sets the values.
void writeRecording(const std::filesystem::path& folder);

}  // namespace sen::c::test

#endif  // SEN_C_TEST_RECORDING_FIXTURE_H
