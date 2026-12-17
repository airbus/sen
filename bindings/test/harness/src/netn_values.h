// === netn_values.h ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_BINDINGS_TEST_HARNESS_NETN_VALUES_H
#define SEN_BINDINGS_TEST_HARNESS_NETN_VALUES_H

// generated code
#include "netn/netn-base.xml.h"

// sen
#include "sen/core/base/compiler_macros.h"

// std
#include <cstdint>
#include <string>

namespace harness
{

// The values every NETN aircraft carries, as functions of the sequence s, the aircraft's index i and the
// producer p. The fleet publishes them and the watcher recomputes them, so a value read is a value checked.
// Each optional is absent on its own modulus of s, so a run reads every one of them both ways.
[[nodiscard]] SEN_EXPORT netn::UuidArrayOfHLAbyte16 expectedUuid(uint64_t a, uint64_t b);
[[nodiscard]] SEN_EXPORT netn::ActiveStatusEnum8 expectedStatus(uint64_t s) noexcept;
[[nodiscard]] SEN_EXPORT netn::MaybeUuidArrayOfHLAbyte16 expectedSourceUnit(uint64_t s, uint64_t i);
[[nodiscard]] SEN_EXPORT netn::MaybeArrayOfUuid expectedEmbeddedUnitList(uint64_t s);
[[nodiscard]] SEN_EXPORT std::string expectedCallsign(uint64_t p, uint64_t i);
[[nodiscard]] SEN_EXPORT netn::AggregateMissionEnum16 expectedActivityEnumerator(uint64_t s) noexcept;
[[nodiscard]] SEN_EXPORT netn::MaybeAggregateMissionEnum16 expectedActivity(uint64_t s);
[[nodiscard]] SEN_EXPORT netn::MaybePathVariantStruct expectedRoute(uint64_t s, uint64_t i);
[[nodiscard]] SEN_EXPORT netn::MaybePointVariantStruct expectedDestination(uint64_t s, uint64_t i, uint64_t p);
[[nodiscard]] SEN_EXPORT hla::MaybeString expectedSymbolId(uint64_t s, uint64_t i);

}  // namespace harness

#endif  // SEN_BINDINGS_TEST_HARNESS_NETN_VALUES_H
