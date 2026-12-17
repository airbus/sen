// === dr.h ============================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_DR_H
#define SEN_C_DR_H

#include "sen/c/sen.h"

// sen
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/util/dr/algorithms.h"

// std
#include <cstddef>
#include <string>

namespace sen::c::impl
{

/// The size in bytes of a situation block (SEN_DR_SITUATION_BYTES).
constexpr std::size_t situationBlockBytes = SEN_DR_SITUATION_BYTES;

/// One block into Sen's struct and back, through Sen's own streams so the bytes are its wire encoding by
/// construction. The stream must hold a whole block: every entry checks the length before it reads.
void readSituation(sen::InputStream& in, sen::util::Situation& out);
void writeSituation(sen::OutputStream& out, const sen::util::Situation& value);

/// The geodetic block. Latitude and longitude are checked against the ranges Sen's quantities enforce before
/// anything of Sen's is constructed: false with the reason, and out untouched, when one is out of range.
[[nodiscard]] bool readGeodeticSituation(sen::InputStream& in, sen::util::GeodeticSituation& out, std::string& reason);
void writeGeodeticSituation(sen::OutputStream& out, const sen::util::GeodeticSituation& value);

}  // namespace sen::c::impl

#endif  // SEN_C_DR_H
