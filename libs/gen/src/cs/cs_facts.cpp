// === cs_facts.cpp ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "cs/cs_facts.h"

// lib
#include "common/util.h"
#include "cs/cs_names.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/custom_type.h"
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
#include "sen/gen/cs.h"

// inja
#include <inja/json.hpp>

// std
#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>

namespace sen::gen::detail
{

namespace
{

class CsFactsOf final: protected sen::TypeVisitor
{
  SEN_NOCOPY_NOMOVE(CsFactsOf)

public:
  static CsFacts get(const sen::Type& type, const CsOptions& opts)
  {
    CsFactsOf visitor(opts);
    type.accept(visitor);
    return visitor.result_;
  }

protected:
  void apply(const sen::Type& type) final { throwUnsupportedType(type); }

  void apply(const sen::BoolType& type) final { native(type, "bool", "Bool", 1U); }
  void apply(const sen::UInt8Type& type) final { native(type, "byte", "UInt8", 1U); }
  void apply(const sen::Int16Type& type) final { native(type, "short", "Int16", 2U); }
  void apply(const sen::UInt16Type& type) final { native(type, "ushort", "UInt16", 2U); }
  void apply(const sen::Int32Type& type) final { native(type, "int", "Int32", 4U); }
  void apply(const sen::UInt32Type& type) final { native(type, "uint", "UInt32", 4U); }
  void apply(const sen::Int64Type& type) final { native(type, "long", "Int64", 8U); }
  void apply(const sen::UInt64Type& type) final { native(type, "ulong", "UInt64", 8U); }
  void apply(const sen::Float32Type& type) final { native(type, "float", "Float32", 4U); }
  void apply(const sen::Float64Type& type) final { native(type, "double", "Float64", 8U); }
  void apply(const sen::DurationType& type) final { native(type, "global::Sen.Duration", "Duration", 8U); }
  void apply(const sen::TimestampType& type) final { native(type, "global::Sen.TimeStamp", "TimeStamp", 8U); }

  // A row holds a string as a view over its bytes; a caller passes a C# string.
  void apply(const sen::StringType& type) final
  {
    std::ignore = type;
    result_.type = "global::Sen.Utf8Ref";
    result_.read = "wire.ReadUtf8()";
    result_.keeps = true;
    result_.smallest = 4U;
    result_.argType = "string";
    result_.write = "wire.WriteUtf8({v})";
  }

  void apply(const sen::AliasType& type) final { result_ = get(*type.getAliasedType(), opts_); }

  void apply(const sen::EnumType& type) final
  {
    const CsFacts storage = get(type.getStorageType(), opts_);
    result_.type = csQualified(type, opts_);
    result_.read = "(" + result_.type + ")" + storage.read;
    result_.size = storage.size;
    result_.smallest = storage.smallest;
    result_.argType = result_.type;
    result_.write = writeOf(storage.write, "(" + storage.type + ")({v})");
  }

  // The writer writes a quantity's number directly.
  void apply(const sen::QuantityType& type) final
  {
    const CsFacts element = get(*type.getElementType(), opts_);
    custom(type, false, element.size, element.smallest);
    result_.write = writeOf(element.write, "{v}." + generatedMember(type, "Value"));
  }

  void apply(const sen::StructType& type) final
  {
    bool keeps = false;
    std::optional<std::size_t> size = 0U;
    std::size_t smallest = 0U;
    for (const auto* level = &type; level != nullptr;)
    {
      for (const auto& field: level->getFields())
      {
        const CsFacts facts = get(*field.type, opts_);
        keeps = keeps || facts.keeps;
        size = size.has_value() && facts.size.has_value() ? std::optional(*size + *facts.size) : std::nullopt;
        smallest += facts.smallest;
      }
      const auto parent = level->getParent();
      level = parent ? parent.value().type() : nullptr;
    }
    custom(type, keeps, size, smallest);
  }

  void apply(const sen::VariantType& type) final
  {
    bool keeps = false;
    std::size_t smallest = 0U;
    bool first = true;
    for (const auto& field: type.getFields())
    {
      const CsFacts facts = get(*field.type, opts_);
      keeps = keeps || facts.keeps;
      smallest = first ? facts.smallest : std::min(smallest, facts.smallest);
      first = false;
    }
    custom(type, keeps, std::nullopt, 4U + smallest);
  }

  void apply(const sen::SequenceType& type) final
  {
    const CsFacts element = get(*type.getElementType(), opts_);
    if (type.hasFixedSize())
    {
      const std::size_t count = type.getMaxSize().value_or(0U);
      custom(type,
             true,
             element.size.has_value() ? std::optional(count * *element.size) : std::nullopt,
             count * element.smallest);
    }
    else
    {
      custom(type, true, std::nullopt, 4U);
    }
  }

  void apply(const sen::OptionalType& type) final
  {
    const CsFacts inner = get(*type.getType(), opts_);
    custom(type, inner.keeps, std::nullopt, 1U);
  }

private:
  explicit CsFactsOf(const CsOptions& opts): opts_(opts) {}

  ~CsFactsOf() final = default;

  void native(const sen::Type& type, std::string_view spelling, std::string_view wireName, std::size_t size)
  {
    std::ignore = type;
    result_.type = spelling;
    result_.read = "wire.Read" + std::string(wireName) + "()";
    result_.size = size;
    result_.smallest = size;
    result_.argType = spelling;
    result_.write = "wire.Write" + std::string(wireName) + "({v})";
  }

  // Any other construct decodes and encodes itself.
  void custom(const sen::CustomType& type, bool keeps, std::optional<std::size_t> size, std::size_t smallest)
  {
    result_.type = csQualified(type, opts_);
    result_.read = result_.type + "." + generatedMember(type, "ReadFrom") + "(ref wire)";
    result_.keeps = keeps;
    result_.size = size;
    result_.smallest = smallest;
    result_.argType = result_.type;
    result_.write = "{v}." + generatedMember(type, "WriteTo") + "(ref wire)";
  }

private:
  const CsOptions& opts_;
  CsFacts result_;
};

}  // namespace

CsFacts csFactsOf(const sen::Type& type, const CsOptions& opts) { return CsFactsOf::get(type, opts); }

std::string writeOf(std::string_view pattern, std::string_view value)
{
  std::string result;
  std::size_t at = 0U;
  for (std::size_t found = pattern.find("{v}"); found != std::string_view::npos; found = pattern.find("{v}", at))
  {
    result.append(pattern.substr(at, found - at));
    result.append(value);
    at = found + 3U;
  }
  result.append(pattern.substr(at));
  return result;
}

inja::json factsJson(const CsFacts& facts)
{
  inja::json data;
  data["csType"] = facts.type;
  data["read"] = facts.read;
  data["keeps"] = facts.keeps;
  // A bool is held in a byte behind a bool property, so a value can be read from its wire bytes in one block.
  data["isBool"] = facts.type == "bool";
  data["smallest"] = facts.smallest;
  if (facts.size.has_value())
  {
    data["size"] = *facts.size;
  }
  return data;
}

std::string valueRead(const CsFacts& facts)
{
  return facts.type == "global::Sen.Utf8Ref" ? std::string("wire.ReadUtf8().ToString()") : facts.read;
}

}  // namespace sen::gen::detail
