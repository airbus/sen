// === strong_alias_type.h =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_CORE_META_STRONG_ALIAS_TYPE_H
#define SEN_CORE_META_STRONG_ALIAS_TYPE_H

// sen
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/type.h"

// std
#include <string_view>

namespace sen
{

/// \addtogroup types
/// @{

/// A type declared with `strong_type<T>`: a distinct type in the generated code that holds a value of T.
/// On the wire it is its wrapped value, and other participants see it as an alias of T, so it hashes as one.
class StrongAliasType final: public CustomType
{
  SEN_META_TYPE(StrongAliasType)
  SEN_PRIVATE_TAG

public:  // special members
  /// Copies the spec into a member. The aliased type of the spec is the wrapped type.
  StrongAliasType(AliasSpec spec, Private notUsable);
  ~StrongAliasType() override = default;

public:
  /// Factory function that validates the spec and creates a strong alias type.
  /// Throws std::exception if the spec is not valid.
  [[nodiscard]] static TypeHandle<StrongAliasType> make(AliasSpec spec);

  /// Gets the wrapped type.
  [[nodiscard]] ConstTypeHandle<> getWrappedType() const noexcept;

public:  // Type
  [[nodiscard]] std::string_view getQualifiedName() const noexcept override;
  [[nodiscard]] std::string_view getName() const noexcept override;
  [[nodiscard]] std::string_view getDescription() const noexcept override;
  [[nodiscard]] bool equals(const Type& other) const noexcept override;
  [[nodiscard]] bool isBounded() const noexcept override;

private:
  AliasSpec spec_;
};

/// @}

}  // namespace sen

#endif  // SEN_CORE_META_STRONG_ALIAS_TYPE_H
