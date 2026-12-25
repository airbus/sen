// === strong_type_type.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/meta/strong_type_type.h"

// implementation
#include "utils.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/type.h"

// std
#include <string_view>
#include <tuple>
#include <utility>

namespace sen
{
//--------------------------------------------------------------------------------------------------------------
// StrongTypeType
//--------------------------------------------------------------------------------------------------------------

StrongTypeType::StrongTypeType(StrongTypeSpec spec, Private notUsable)
  : CustomType(impl::hash<StrongTypeSpec>()(spec)), spec_ {std::move(spec)}
{
  std::ignore = notUsable;
}

TypeHandle<StrongTypeType> StrongTypeType::make(StrongTypeSpec spec)
{
  impl::checkUserTypeName(spec.name);
  impl::checkIdentifier(spec.qualifiedName, true);

  if (!canWrap(*spec.wrappedType))
  {
    throwRuntimeError("unsupported wrapped type");
  }

  return TypeHandle<StrongTypeType> {std::move(spec), Private {}};
}

bool StrongTypeType::canWrap(const Type& type) noexcept
{
  const Type* target = &type;
  while (const auto* alias = target->asAliasType())
  {
    target = alias->getAliasedType().type();
  }

  return target->isNumericType() || target->isEnumType() || target->isBoolType() || target->isStringType();
}

ConstTypeHandle<> StrongTypeType::getWrappedType() const noexcept { return spec_.wrappedType; }

std::string_view StrongTypeType::getQualifiedName() const noexcept { return spec_.qualifiedName; }

std::string_view StrongTypeType::getName() const noexcept { return spec_.name; }

std::string_view StrongTypeType::getDescription() const noexcept { return spec_.description; }

bool StrongTypeType::equals(const Type& other) const noexcept
{
  return &other == this || (other.isStrongTypeType() && spec_ == other.asStrongTypeType()->spec_);
}

bool StrongTypeType::isBounded() const noexcept { return spec_.wrappedType->isBounded(); }

}  // namespace sen
