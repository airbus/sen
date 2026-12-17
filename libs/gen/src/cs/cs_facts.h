// === cs_facts.h ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_GEN_SRC_CS_CS_FACTS_H
#define SEN_LIBS_GEN_SRC_CS_CS_FACTS_H

#include "sen/gen/cs.h"

// sen
#include "sen/core/meta/type.h"

// inja
#include <inja/json.hpp>

// std
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace sen::gen::detail
{

/// What C# makes of a Sen type, as a row holds it: its C# spelling, the expression that decodes it from a cursor
/// named `wire`, and its wire size when every value of the type has the same one. `smallest` is the fewest bytes any
/// value takes, which bounds a sequence's count.
///
/// `keeps` says the decoded value points into the bytes, so the cell must be kept. Such a value holds a managed
/// reference, and only such a value does: a variant whose alternatives keep nothing lays them over each other.
///
/// Every type also has the C# type a caller passes and a statement writing it to a writer named `wire`, with `{v}`
/// for the value.
struct CsFacts
{
  std::string type;
  std::string read;
  bool keeps = false;
  std::optional<std::size_t> size;
  std::size_t smallest = 0U;
  std::string argType;
  std::string write;
};

/// The facts of a type.
[[nodiscard]] CsFacts csFactsOf(const sen::Type& type, const CsOptions& opts);

/// A write pattern with the value put in place of `{v}`.
[[nodiscard]] std::string writeOf(std::string_view pattern, std::string_view value);

/// The facts a template reads of a member's type.
[[nodiscard]] inja::json factsJson(const CsFacts& facts);

/// What an owner's code holds of a value: a string as a C# string, anything else as a row holds it.
[[nodiscard]] std::string valueRead(const CsFacts& facts);

}  // namespace sen::gen::detail

#endif  // SEN_LIBS_GEN_SRC_CS_CS_FACTS_H
