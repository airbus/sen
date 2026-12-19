// === document.h ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_BINDINGS_TEST_HARNESS_DOCUMENT_H
#define SEN_BINDINGS_TEST_HARNESS_DOCUMENT_H

// generated code
#include "stl/harness.stl.h"

// sen
#include "sen/core/base/compiler_macros.h"

// std
#include <filesystem>
#include <string>

namespace harness
{

// The run document as JSON, through Sen's own conversion of a struct to a Var and back.
[[nodiscard]] SEN_EXPORT std::string toJson(const RunDocument& document);
[[nodiscard]] SEN_EXPORT RunDocument fromJson(const std::string& json);

SEN_EXPORT void writeDocument(const RunDocument& document, const std::filesystem::path& path);
[[nodiscard]] SEN_EXPORT RunDocument readDocument(const std::filesystem::path& path);

// The host's load average as the kernel sees it, or empty where there is none to read.
[[nodiscard]] SEN_EXPORT std::string readLoadAverage();

// The trajectory every drone follows, as a function of the producer's sequence number. The consumer
// recomputes it, so a value read is a value checked.
[[nodiscard]] SEN_EXPORT float expectedPsi(uint64_t sequence) noexcept;
[[nodiscard]] SEN_EXPORT float expectedTheta(uint64_t sequence) noexcept;
[[nodiscard]] SEN_EXPORT float expectedPhi(uint64_t sequence) noexcept;
[[nodiscard]] SEN_EXPORT float expectedXVelocity(uint64_t sequence) noexcept;

// Fleet cycles between two raises of arrived on every drone. The checker works out the raises a run owes from it and
// the run's length, so a fleet that raises nothing still fails.
constexpr uint64_t raiseEvery = 5;

// The three requests the watcher makes on one drone, in this order, and the words of each refusal. The fleet records
// the commit that first carries the accepted speed; fleet.cpp ties the owner-refused and the accepted speed to the
// C++ owner's hook limit.
constexpr double ownerRefusedSpeed = 600.0;  // within airfield.Speed's range, over the owner's hook limit
constexpr double outOfRangeSpeed = 800.0;    // over airfield.Speed's range
constexpr double acceptedSpeed = 250.0;      // within both, and last, so it is the value that stands
constexpr auto* rangeRefusalText = "is out of the range";
constexpr auto* ownerRefusalText = "invalid value for property";

// Whether the including binary carries a sanitizer, which slows a consumer past the missed fraction's bound.
[[nodiscard]] constexpr bool sanitizedBuild() noexcept
{
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
  return true;
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
  return true;
#  else
  return false;
#  endif
#else
  return false;
#endif
}

}  // namespace harness

#endif  // SEN_BINDINGS_TEST_HARNESS_DOCUMENT_H
