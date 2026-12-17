// === cs_collisions.h =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_GEN_SRC_CS_CS_COLLISIONS_H
#define SEN_LIBS_GEN_SRC_CS_CS_COLLISIONS_H

#include "sen/gen/cs.h"

// sen
#include "sen/core/lang/stl_resolver.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/custom_type.h"

// inja
#include <inja/json.hpp>

// std
#include <map>
#include <string>
#include <vector>

namespace sen::gen::detail
{

/// Throws for a type whose generated C# would declare two members of one name, naming both.
[[noreturn]] void refuseClash(const sen::CustomType& type,
                              const std::string& first,
                              const std::string& second,
                              const std::string& name,
                              const std::string& why = {});

/// The names one scope of a type's generated C# declares, each with the member it comes from. A name added twice
/// cannot be written in C#, and the type is refused.
class NameScope
{
public:
  explicit NameScope(const sen::CustomType& type): type_(type) {}

  /// Adds a member, refusing the type when the name is taken.
  void add(const std::string& name, const std::string& what);

  /// The member that holds the name, or null.
  [[nodiscard]] const std::string* find(const std::string& name) const;

private:
  const sen::CustomType& type_;
  std::map<std::string, std::string> names_;
};

/// Refuses a type named Equals or GetHashCode: its generated type overrides both, and C# refuses a member named as
/// the type that declares it.
void refuseObjectMemberName(const sen::CustomType& type);

/// Refuses a type named like a namespace of the same assembly, `fleet.Ship` beside a package `fleet.ship`, which C#
/// cannot write. The namespaces are each input's own and every one above it.
void refuseNamespaceClashes(const std::vector<const sen::lang::TypeSet*>& typeSets, const CsOptions& opts);

/// Refuses a class whose generated C# declares two members of one name in a scope, or a Base member named like one
/// a parent's Base declares. `data` is the class's template data.
void refuseClassClashes(const sen::ClassType& type, const inja::json& data, const CsOptions& opts);

}  // namespace sen::gen::detail

#endif  // SEN_LIBS_GEN_SRC_CS_CS_COLLISIONS_H
