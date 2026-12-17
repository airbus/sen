// === contract_token.cpp ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "common/contract_token.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/lang/stl_resolver.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/callable.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/time_types.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_visitor.h"
#include "sen/core/meta/variant_type.h"

// std
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

namespace sen::gen::detail
{

namespace
{

// FNV-1a over 64 bits: fed bytes whose order and widths are fixed here, never a host's sizeof or layout.
class Fnv64 final
{
public:
  void bytes(const void* data, std::size_t size) noexcept
  {
    const auto* at = static_cast<const uint8_t*>(data);
    for (std::size_t i = 0U; i < size; ++i)
    {
      state_ ^= at[i];  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
      state_ *= prime;
    }
  }

  void u64(uint64_t value) noexcept
  {
    for (uint32_t shift = 0U; shift < 64U; shift += 8U)
    {
      const auto byte = static_cast<uint8_t>(value >> shift);
      bytes(&byte, 1U);
    }
  }

  void text(std::string_view value) noexcept
  {
    u64(value.size());
    bytes(value.data(), value.size());
  }

  void real(double value) noexcept
  {
    uint64_t bits = 0U;
    std::memcpy(&bits, &value, sizeof(bits));
    u64(bits);
  }

  [[nodiscard]] uint64_t value() const noexcept { return state_; }

private:
  static constexpr uint64_t prime = 0x100000001b3ULL;
  uint64_t state_ = 0xcbf29ce484222325ULL;
};

// The layout of a value of the type, recursively: what decides its bytes and what decides what they mean.
class ShapeOf final: protected sen::TypeVisitor
{
  SEN_NOCOPY_NOMOVE(ShapeOf)

public:
  static void feed(const sen::Type& type, Fnv64& hash)
  {
    ShapeOf visitor(hash);
    type.accept(visitor);
  }

protected:
  using sen::TypeVisitor::apply;

  void apply(const sen::Type& type) override
  {
    hash_.text("type");
    hash_.text(type.getName());
  }

  void apply(const sen::NativeType& type) override { native(type); }

  // Sen derives these two from its quantity type, but they cross as a native 64-bit count.
  void apply(const sen::DurationType& type) override { native(type); }
  void apply(const sen::TimestampType& type) override { native(type); }

  void apply(const sen::EnumType& type) override
  {
    hash_.text("enum");
    feed(type.getStorageType(), hash_);
    for (const auto& enumerator: type.getEnums())
    {
      hash_.u64(enumerator.key);
      hash_.text(enumerator.name);
    }
  }

  void apply(const sen::StructType& type) override
  {
    hash_.text("struct");
    if (const auto parent = type.getParent(); parent)
    {
      feed(*parent.value(), hash_);
    }
    hash_.u64(type.getFields().size());
    for (const auto& field: type.getFields())
    {
      hash_.text(field.name);
      feed(*field.type, hash_);
    }
  }

  void apply(const sen::VariantType& type) override
  {
    hash_.text("variant");
    hash_.u64(type.getFields().size());
    for (const auto& field: type.getFields())
    {
      hash_.u64(field.key);
      feed(*field.type, hash_);
    }
  }

  void apply(const sen::SequenceType& type) override
  {
    hash_.text("sequence");
    hash_.u64(type.hasFixedSize() ? 1U : 0U);
    hash_.u64(type.getMaxSize().has_value() ? 1U + *type.getMaxSize() : 0U);
    feed(*type.getElementType(), hash_);
  }

  void apply(const sen::OptionalType& type) override
  {
    hash_.text("optional");
    feed(*type.getType(), hash_);
  }

  void apply(const sen::QuantityType& type) override
  {
    hash_.text("quantity");
    feed(*type.getElementType(), hash_);
    hash_.u64(type.getMinValue().has_value() ? 1U : 0U);
    hash_.real(type.getMinValue().value_or(0.0));
    hash_.u64(type.getMaxValue().has_value() ? 1U : 0U);
    hash_.real(type.getMaxValue().value_or(0.0));
  }

  void apply(const sen::AliasType& type) override { feed(*type.getAliasedType(), hash_); }

  void apply(const sen::ClassType& type) override
  {
    hash_.text("class");
    hash_.text(type.getQualifiedName());
  }

private:
  explicit ShapeOf(Fnv64& hash) noexcept: hash_(hash) {}

  void native(const sen::Type& type)
  {
    hash_.text("native");
    hash_.text(type.getName());
  }
  ~ShapeOf() override = default;

private:
  Fnv64& hash_;
};

void feedArgs(const sen::Callable& callable, Fnv64& hash)
{
  hash.u64(callable.getArgs().size());
  for (const auto& arg: callable.getArgs())
  {
    ShapeOf::feed(*arg.type, hash);
  }
}

void feedClass(const sen::ClassType& type, Fnv64& hash)
{
  constexpr auto all = sen::ClassType::SearchMode::includeParents;

  hash.text(type.getQualifiedName());
  hash.u64(type.getId().get());
  hash.u64(type.isAbstract() ? 1U : 0U);
  hash.u64(type.isInterface() ? 1U : 0U);

  const auto properties = type.getProperties(all);
  hash.u64(properties.size());
  for (const auto& prop: properties)
  {
    hash.u64(prop->getId().get());
    hash.u64(static_cast<uint64_t>(prop->getCategory()));
    hash.u64(prop->getCheckedSet() ? 1U : 0U);
    ShapeOf::feed(*prop->getType(), hash);
  }

  const auto methods = type.getMethods(all);
  hash.u64(methods.size());
  for (const auto& method: methods)
  {
    hash.u64(method->getId().get());
    hash.u64(static_cast<uint64_t>(method->getConstness()));
    hash.u64(method->getDeferred() ? 1U : 0U);
    hash.u64(method->getLocalOnly() ? 1U : 0U);
    ShapeOf::feed(*method->getReturnType(), hash);
    feedArgs(*method, hash);
  }

  const auto events = type.getEvents(all);
  hash.u64(events.size());
  for (const auto& event: events)
  {
    hash.u64(event->getId().get());
    feedArgs(*event, hash);
  }
}

}  // namespace

uint64_t contractToken(const std::vector<const sen::lang::TypeSet*>& typeSets)
{
  std::vector<const sen::ClassType*> classes;
  for (const auto* set: typeSets)
  {
    for (const auto& type: set->types)
    {
      if (type->isClassType())
      {
        classes.push_back(type->asClassType());
      }
    }
  }
  std::sort(classes.begin(),
            classes.end(),
            [](const auto* lhs, const auto* rhs) { return lhs->getQualifiedName() < rhs->getQualifiedName(); });

  Fnv64 hash;
  hash.text("sen-contract-1");
  hash.u64(classes.size());
  for (const auto* type: classes)
  {
    feedClass(*type, hash);
  }
  return hash.value();
}

}  // namespace sen::gen::detail
