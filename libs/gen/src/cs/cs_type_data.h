// === cs_type_data.h ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_GEN_SRC_CS_CS_TYPE_DATA_H
#define SEN_LIBS_GEN_SRC_CS_CS_TYPE_DATA_H

#include "sen/gen/cs.h"

// sen
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/variant_type.h"

// inja
#include <inja/json.hpp>

namespace sen::gen::detail
{

// What each value type's template reads beside the shared data. Each puts its generated members, as C# spells them
// for the type, under `csOwn`, and refuses a type whose members C# cannot tell apart.

/// A struct's fields, parents' first, as the wire carries them.
[[nodiscard]] inja::json structData(const sen::StructType& type, const CsOptions& opts);

/// An enumeration's storage type and enumerators.
[[nodiscard]] inja::json enumData(const sen::EnumType& type, const CsOptions& opts);

/// A variant's alternatives, each named by its type, and by its type and key where the type repeats: an alternative
/// has a key and a type and no name of its own in Sen.
[[nodiscard]] inja::json variantData(const sen::VariantType& type, const CsOptions& opts);

/// A sequence's element and bounds.
[[nodiscard]] inja::json sequenceData(const sen::SequenceType& type, const CsOptions& opts);

/// An optional's element.
[[nodiscard]] inja::json optionalData(const sen::OptionalType& type, const CsOptions& opts);

/// A quantity's element, unit and bounds.
[[nodiscard]] inja::json quantityData(const sen::QuantityType& type, const CsOptions& opts);

}  // namespace sen::gen::detail

#endif  // SEN_LIBS_GEN_SRC_CS_CS_TYPE_DATA_H
