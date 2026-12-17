// === cs_names.h ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_GEN_SRC_CS_CS_NAMES_H
#define SEN_LIBS_GEN_SRC_CS_CS_NAMES_H

#include "sen/gen/cs.h"

// sen
#include "sen/core/meta/custom_type.h"

// std
#include <set>
#include <string>
#include <string_view>

namespace sen::gen::detail
{

/// The C# namespace of a package: its own in .NET casing (`terrain_server` is `TerrainServer`), or the one the
/// mapping with the longest prefix of it gives.
[[nodiscard]] std::string csNamespace(std::string_view package, const CsOptions& opts);

/// The dotted package a type is declared in.
[[nodiscard]] std::string packageOf(const sen::CustomType& type);

/// A type's C# name, qualified from `global::`.
[[nodiscard]] std::string csQualified(const sen::CustomType& type, const CsOptions& opts);

/// A member keeps Sen's spelling with the first letter upper. C# refuses a member named as the type that encloses it,
/// so that one takes "Field"; one the generated type already declares, or System.Object does, takes "Member".
[[nodiscard]] std::string csMember(std::string_view name,
                                   std::string_view enclosing,
                                   const std::set<std::string>& reserved);

/// A member the generator gives a type, such as a class's Base or a struct's ReadFrom. Where the type has the same
/// name, which C# refuses, the member takes "Member", as a model's own member does.
[[nodiscard]] std::string generatedMember(const sen::CustomType& type, const std::string& member);

/// An argument keeps Sen's spelling, escaped where C# reserves the word; `wire`, the decoders' cursor, takes "Value".
[[nodiscard]] std::string csArgument(std::string_view name);

/// An argument as a doc comment's param tag names it: without the @ that escapes a C# keyword.
[[nodiscard]] std::string csParamName(const std::string& argument);

/// A description as an XML documentation comment holds it: one line, with the three characters XML reserves escaped.
[[nodiscard]] std::string csDoc(std::string_view description);

/// A description as csDoc writes it, or the line given when the model has none.
[[nodiscard]] std::string csDocOr(std::string_view description, const std::string& otherwise);

}  // namespace sen::gen::detail

#endif  // SEN_LIBS_GEN_SRC_CS_CS_NAMES_H
