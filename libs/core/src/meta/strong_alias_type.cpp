// === strong_alias_type.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/meta/strong_alias_type.h"

// implementation
#include "utils.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/type.h"

// std
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

namespace sen
{

namespace
{

/// A numeric type, an enum, a bool or a string, possibly behind plain aliases.
[[nodiscard]] bool canWrap(const Type& type) noexcept
{
  const Type* target = &type;
  while (const auto* alias = target->asAliasType())
  {
    target = alias->getAliasedType().type();
  }

  return target->isNumericType() || target->isEnumType() || target->isBoolType() || target->isStringType();
}

}  // namespace

StrongAliasType::StrongAliasType(AliasSpec spec, Private notUsable)
  : CustomType(impl::hash<AliasSpec>()(spec)), spec_ {std::move(spec)}
{
  std::ignore = notUsable;
}

TypeHandle<StrongAliasType> StrongAliasType::make(AliasSpec spec)
{
  impl::checkUserTypeName(spec.name);
  impl::checkIdentifier(spec.qualifiedName, true);

  if (!canWrap(*spec.aliasedType))
  {
    std::string err;
    err.append("strong type '");
    err.append(spec.qualifiedName);
    err.append("' wraps '");
    err.append(spec.aliasedType->getName());
    err.append("', but a strong type can only wrap a numeric type, an enum, a bool or a string");
    throwRuntimeError(err);
  }

  return TypeHandle<StrongAliasType> {std::move(spec), Private {}};
}

ConstTypeHandle<> StrongAliasType::getWrappedType() const noexcept { return spec_.aliasedType; }

std::string_view StrongAliasType::getQualifiedName() const noexcept { return spec_.qualifiedName; }

std::string_view StrongAliasType::getName() const noexcept { return spec_.name; }

std::string_view StrongAliasType::getDescription() const noexcept { return spec_.description; }

bool StrongAliasType::equals(const Type& other) const noexcept
{
  return &other == this || (other.isStrongAliasType() && spec_ == other.asStrongAliasType()->spec_);
}

bool StrongAliasType::isBounded() const noexcept { return spec_.aliasedType->isBounded(); }

}  // namespace sen
