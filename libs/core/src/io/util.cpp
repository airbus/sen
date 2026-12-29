// === util.cpp ========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/io/util.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/result.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/time_types.h"
#include "sen/core/meta/type_traits.h"
#include "sen/core/meta/type_visitor.h"
#include "sen/core/meta/unit.h"
#include "sen/core/meta/var.h"
#include "sen/core/meta/variant_type.h"

// spdlog
#include <spdlog/logger.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

// std
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>

namespace sen::impl
{

namespace
{

std::shared_ptr<spdlog::logger> getLogger()
{
  static auto logger = []
  {
    constexpr auto loggerName = "sen.io";
    auto logger = spdlog::get(loggerName);
    return logger ? logger : spdlog::stdout_color_mt(loggerName);
  }();
  return logger;
}

constexpr std::string_view boolSuggestionMsg = "a boolean value.";
constexpr std::string_view durationSuggestionMsg = R"(a duration string (e.g. "0s") or a number.)";
constexpr std::string_view enumSuggestionMsg = "a valid enumerator.";
constexpr std::string_view numericSuggestionMsg = "a valid numeric value.";
constexpr std::string_view optionalSuggestionMsg = "'null' to leave the optional empty.";
constexpr std::string_view sequenceSuggestionMsg = "a valid list '[]' with its corresponding elements.";
constexpr std::string_view stringSuggestionMsg = "a valid string.";
constexpr std::string_view structSuggestionMsg = "a valid object map '{}' with its corresponding fields.";
constexpr std::string_view timestampSuggestionMsg =
  R"(a valid timestamp string (e.g. "1970-01-01 00:00:00") or a number.)";
constexpr std::string_view variantSuggestionMsg = R"(a valid variant object '{}' with "type" and "value" fields.)";

/// How much a map or a list holds, nothing for any other value.
[[nodiscard]] std::optional<std::size_t> sizeOfMapOrList(const Var& var) noexcept
{
  if (const auto* map = var.getIf<VarMap>(); map != nullptr)
  {
    return map->size();
  }
  if (const auto* list = var.getIf<VarList>(); list != nullptr)
  {
    return list->size();
  }
  return std::nullopt;
}

/// The type behind the aliases.
[[nodiscard]] const Type& getActualType(const Type& type)
{
  const Type* actual = &type;
  while (const auto* alias = actual->asAliasType())
  {
    actual = alias->getAliasedType().type();
  }
  return *actual;
}

/// Whether a value is an optional without a value, and the type needs one. A text needs none, it is empty then.
[[nodiscard]] bool lacksItsValue(const Var& var, const Type& originType, const Type& type)
{
  const auto& actual = getActualType(type);
  return var.isEmpty() && getActualType(originType).asOptionalType() != nullptr && actual.asOptionalType() == nullptr &&
         !actual.isStringType();
}

//--------------------------------------------------------------------------------------------------------------
// VariantAdapter
//--------------------------------------------------------------------------------------------------------------

class VariantAdapter: public FullTypeVisitor
{
  SEN_NOCOPY_NOMOVE(VariantAdapter)

public:
  explicit VariantAdapter(Var& var, const Type* originType = nullptr, bool useStrings = false)
    : var_(var), originType_(originType), useStrings_(useStrings), result_(sen::Ok())
  {
  }
  ~VariantAdapter() override = default;

public:
  [[nodiscard]] const Result<void, std::string>& getResult() const noexcept { return result_; }

  /// Why the value, or one inside it, is not of the kind that its type needs. One that was cut to a limit is.
  [[nodiscard]] const std::optional<std::string>& getMisfit() const noexcept { return misfit_; }

public:
  void apply(const Type& type) override { std::ignore = type; }

  void apply(const VoidType& type) override { std::ignore = type; }

  // native types
  void apply(const NativeType& type) override { apply(static_cast<const Type&>(type)); }

  void apply(const EnumType& type) override
  {
    checkDeprecatedInit(&type, enumSuggestionMsg);

    // handle possible enum inside an optional
    if (var_.holds<std::monostate>())
    {
      return;
    }

    // var is a string
    if (var_.holds<std::string>())
    {
      if (useStrings_)
      {
        return;
      }

      const auto& enumeratorName = var_.get<std::string>();

      // if the enumeratorName is empty and the originType is a string, replace it with the first enum key (0)
      if (originType_ != nullptr && originType_->isStringType() && enumeratorName.empty())
      {
        const auto* first = type.getEnumFromKey(0U);
        var_ = first != nullptr ? first->key : type.getEnums().begin()->key;
        return;
      }

      const auto* enumerator = type.getEnumFromName(enumeratorName);
      if (enumerator == nullptr)
      {
        std::string err;
        err.append("invalid enumerator '");
        err.append(enumeratorName);
        err.append("' for enum ");
        err.append(type.getQualifiedName());
        getLogger()->warn(err);

        if (!enumeratorName.empty())
        {
          markMisfit(err);
        }
        result_ = Err(std::move(err));
        return;
      }
      var_ = enumerator->key;
      return;
    }

    checkIsSingleValue(type);

    // var was generated from an enum (is an integer)
    const auto key = var_.getCopyAs<uint32_t>();
    auto* enumerator = type.getEnumFromKey(key);

    // translate the enum using the name in case the origin type is provided
    if (originType_ != nullptr)
    {
      if (const auto* enumType = originType_->asEnumType(); enumType)
      {
        // get the origin enumerator and take the target enumerator that has the same name
        const auto* originEnum = enumType->getEnumFromKey(key);
        enumerator = originEnum != nullptr ? type.getEnumFromName(originEnum->name) : nullptr;
      }
    }

    if (enumerator == nullptr)
    {
      std::string err;
      err.append("invalid enumerator key '");
      err.append(std::to_string(key));
      err.append("' for enum ");
      err.append(type.getQualifiedName());
      getLogger()->warn(err);

      // the number of an enumerator that only the other class has can stand for another one in this
      if (originType_ != nullptr)
      {
        markMisfit(err);
      }
      result_ = Err(std::move(err));
      return;
    }

    if (useStrings_)
    {
      var_ = enumerator->name;
    }
    else
    {
      var_ = enumerator->key;
    }
  }

  void apply(const BoolType& type) override { adaptNative<bool>(type, boolSuggestionMsg); }

  void apply(const NumericType& type) override
  {
    if (auto* integral = type.asIntegralType())
    {
      apply(*integral);
    }
    else if (auto* real = type.asRealType())
    {
      apply(*real);
    }
    else
    {
      SEN_ASSERT(false && "Could not match underlying type.");
    }
  }

  void apply(const IntegralType& type) override
  {
    // Dispatch to correct sized type
    if (auto* b = type.asBoolType())
    {
      apply(*b);
    }
    else if (auto* uint8 = type.asUInt8Type())
    {
      apply(*uint8);
    }
    else if (auto* uint16 = type.asUInt16Type())
    {
      apply(*uint16);
    }
    else if (auto* int16 = type.asInt16Type())
    {
      apply(*int16);
    }
    else if (auto* uint32 = type.asUInt32Type())
    {
      apply(*uint32);
    }
    else if (auto* int32 = type.asInt32Type())
    {
      apply(*int32);
    }
    else if (auto* uint64 = type.asUInt64Type())
    {
      apply(*uint64);
    }
    else if (auto* int64 = type.asInt64Type())
    {
      apply(*int64);
    }
    else
    {
      SEN_ASSERT(false && "Could not match sized integral type.");
    }
  }

  void apply(const RealType& type) override
  {
    // Dispatch to correct sized type
    if (auto* f32 = type.asFloat32Type())
    {
      apply(*f32);
    }
    else if (auto* f64 = type.asFloat64Type())
    {
      apply(*f64);
    }
    else
    {
      SEN_ASSERT(false && "Could not match sized floating point type.");
    }
  }

  void apply(const UInt8Type& type) override { adaptNative<uint8_t>(type, numericSuggestionMsg); }
  void apply(const Int16Type& type) override { adaptNative<int16_t>(type, numericSuggestionMsg); }
  void apply(const UInt16Type& type) override { adaptNative<uint16_t>(type, numericSuggestionMsg); }
  void apply(const Int32Type& type) override { adaptNative<int32_t>(type, numericSuggestionMsg); }
  void apply(const UInt32Type& type) override { adaptNative<uint32_t>(type, numericSuggestionMsg); }
  void apply(const Int64Type& type) override { adaptNative<int64_t>(type, numericSuggestionMsg); }
  void apply(const UInt64Type& type) override { adaptNative<uint64_t>(type, numericSuggestionMsg); }
  void apply(const Float32Type& type) override { adaptNative<float32_t>(type, numericSuggestionMsg); }
  void apply(const Float64Type& type) override { adaptNative<float64_t>(type, numericSuggestionMsg); }

  void apply(const DurationType& type) override { adaptNative<Duration>(type, durationSuggestionMsg); }

  void apply(const TimestampType& type) override { adaptNative<TimeStamp>(type, timestampSuggestionMsg); }

  void apply(const StringType& type) override
  {
    checkDeprecatedInit(&type, stringSuggestionMsg);

    // check if the origin type is an enum, in that case adapt to the name of the enumerator, unless it is that already
    if (originType_ != nullptr && !var_.holds<std::string>())
    {
      if (const auto* enumType = originType_->asEnumType(); enumType != nullptr)
      {
        if (const auto* enumerator = enumType->getEnumFromKey(var_.getCopyAs<uint32_t>()); enumerator != nullptr)
        {
          var_ = enumerator->name;
        }
      }
    }
  }

  // custom types
  void apply(const CustomType& type) override { apply(static_cast<const Type&>(type)); }

  void apply(const StructType& type) override
  {
    checkDeprecatedInit(&type, structSuggestionMsg);

    // handle possible struct inside an optional
    if (var_.holds<std::monostate>())
    {
      return;
    }

    if (!var_.holds<VarMap>())
    {
      std::string err;
      err.append("Invalid format (not a map) for structure of type ");
      err.append(type.getQualifiedName());

      markMisfit(err);
      result_ = Err(std::move(err));
      return;
    }

    adaptStruct(var_.get<VarMap>(), type);
  }

  void apply(const VariantType& type) override
  {
    checkDeprecatedInit(&type, variantSuggestionMsg);

    // handle possible variant inside an optional
    if (var_.holds<std::monostate>())
    {
      return;
    }

    if (var_.holds<KeyedVar>())
    {
      auto& keyedVar = var_.get<KeyedVar>();
      auto fieldKey = std::get<0>(keyedVar);
      const auto* variantField = type.getFieldFromKey(fieldKey);
      if (variantField == nullptr)
      {
        std::string err;
        err.append("missing type with key ");
        err.append(std::to_string(fieldKey));
        err.append(" while adapting variant to ");
        err.append(type.getQualifiedName());

        getLogger()->warn(err);
        markMisfit(err);
        result_ = Err(std::move(err));
        return;
      }

      // KeyedVar's inner Var is held via shared_ptr; outer copies share the storage
      // (Var copy is shallow over KeyedVar), so we must adapt in place - moving out
      // would empty the inner for every other holder of the same outer KeyedVar.
      result_ = adaptInner(*variantField->type, *std::get<1>(keyedVar));
      if (result_.isError())
      {
        return;
      }

      if (useStrings_)
      {
        // JSON wire form: `{type: "<qualifiedName>", value: <encoded>}`. Qualified name
        // keeps tags unique across packages. Inner is copied (shared-pointee, as above).
        const auto* custom = variantField->type->asCustomType();
        std::string typeTag =
          custom != nullptr ? std::string {custom->getQualifiedName()} : std::string {variantField->type->getName()};
        VarMap map;
        map.try_emplace("type", std::move(typeTag));
        map.try_emplace("value", *std::get<1>(keyedVar));
        var_ = std::move(map);
      }
      // Binary path: KeyedVar already adapted in place; no rewrap needed.
      return;
    }

    if (!var_.holds<VarMap>())
    {
      std::string err;
      err.append("Invalid format for variant of type ");
      err.append(type.getQualifiedName());
      err.append(R"(. Use { "type": "<type>", "value": <value> })");
      getLogger()->warn(err);

      markMisfit(err);
      result_ = Err(err);
      return;
    }

    auto& map = var_.get<VarMap>();

    auto typeIterator = map.find("type");
    if (typeIterator == map.end())
    {
      std::string err;
      err.append("Missing 'type' field for variant of type ");
      err.append(type.getQualifiedName());
      err.append(R"(. Use { "type": "<type>", "value": <value> })");
      markMisfit(err);
      result_ = Err(err);
      return;
    }

    MaybeConstTypeHandle<> fieldType;
    uint32_t fieldKey = 0;

    if (typeIterator->second.holds<std::string>())
    {
      const auto fieldTypeName = typeIterator->second.get<std::string>();
      for (const auto& variantField: type.getFields())
      {
        const auto* custom = variantField.type->asCustomType();
        if (variantField.type->getName() == fieldTypeName ||
            (custom != nullptr && custom->getQualifiedName() == fieldTypeName))
        {
          typeIterator->second = variantField.key;
          fieldType = variantField.type;
          fieldKey = variantField.key;
          break;
        }
      }

      if (!fieldType)
      {
        std::string err;
        err.append("Invalid 'type' field '");
        err.append(fieldTypeName);
        err.append("' for variant of type ");
        err.append(type.getQualifiedName());
        err.append(". Valid types are: ");
        for (const auto& variantField: type.getFields())
        {
          err.append("'");
          err.append(variantField.type->getName());
          err.append("' ");
        }

        getLogger()->warn(err);
        markMisfit(err);
        result_ = Err(std::move(err));
        return;
      }
    }
    else
    {
      fieldKey = typeIterator->second.getCopyAs<uint32_t>();
      const auto* variantField = type.getFieldFromKey(fieldKey);
      if (variantField == nullptr)
      {
        std::string err;
        err.append("Invalid 'type' field '");
        err.append(std::to_string(fieldKey));
        err.append("' for variant of type ");
        err.append(type.getQualifiedName());
        getLogger()->warn(err);

        markMisfit(err);
        result_ = Err(std::move(err));
        return;
      }
      fieldType = variantField->type;
    }

    // ensure that 'type' holds an int
    map["type"] = fieldKey;

    if (auto valueItr = map.find("value"); valueItr == map.end())
    {
      std::string err;
      err.append("Missing 'value' field for variant of type ");
      err.append(type.getQualifiedName());
      err.append(R"(. Use { "type": "<type>", "value": <value> })");
      getLogger()->warn(err);

      result_ = Err(std::move(err));
      return;
    }

    SEN_ASSERT(fieldType.has_value() && "fieldType is required to adapt the variant.");
    result_ = adaptInner(*fieldType.value(), map["value"]);
  }

  void apply(const SequenceType& type) override
  {
    checkDeprecatedInit(&type, sequenceSuggestionMsg);

    if (var_.isEmpty())
    {
      return;
    }

    if (!var_.holds<VarList>())
    {
      std::string err;
      err.append("Invalid format for list of type ");
      err.append(type.getQualifiedName());
      getLogger()->warn(err);

      markMisfit(err);
      result_ = Err(std::move(err));
      return;
    }

    auto& list = var_.get<VarList>();

    if (type.isBounded())
    {
      const auto targetSize = type.getMaxSize().value();
      const auto varSize = list.size();

      if (varSize > targetSize)
      {
        getLogger()->warn(
          "elements will be discarded while adapting to target sequence {} of size {}. The source sequence was "
          "longer.",
          type.getQualifiedName(),
          targetSize);
      }

      // resize if we need to truncate
      if (type.hasFixedSize() || targetSize < varSize)
      {
        list.resize(targetSize);
      }

      for (auto& elem: list)
      {
        // adapt the element variant, and hold the first error as our result
        auto elementResult = adaptInner(*type.getElementType(), elem);
        if (elementResult.isError() && result_.isOk())
        {
          result_ = elementResult;
        }
      }
    }
    else
    {
      for (auto& elem: list)
      {
        // adapt the element variant, and hold the first error as our result
        auto elementResult = adaptInner(*type.getElementType(), elem);
        if (elementResult.isError() && result_.isOk())
        {
          result_ = elementResult;
        }
      }
    }
  }

  void apply(const ClassType& type) override { apply(static_cast<const CustomType&>(type)); }

  void apply(const QuantityType& type) override
  {
    checkDeprecatedInit(&type, numericSuggestionMsg);

    // durations are fine
    if (var_.holds<Duration>())
    {
      return;
    }

    // timestamps are fine
    if (var_.holds<TimeStamp>())
    {
      return;
    }

    checkIsSingleValue(type);

    // check if the origin type is a quantity (even if it was in an optional) and convert the units
    if (originType_ != nullptr)
    {
      auto originType = originType_;
      if (const auto* optionalType = originType_->asOptionalType(); optionalType != nullptr)
      {
        originType = optionalType->getType().type();
      }

      // going to the SI unit and back can change a value, so the same unit is left alone. With a unit on one side only
      // they do not fit
      if (const auto* originQuantity = originType->asQuantityType();
          originQuantity != nullptr && !haveSameUnit(*originQuantity, type))
      {
        const auto converted = Unit::convert(
          originQuantity->getUnit(Unit::ensurePresent), type.getUnit(Unit::ensurePresent), var_.getCopyAs<f64>());

        // a whole number is rounded, because the conversion can end just below it: 401 cm are 4009.9999 mm there
        var_ = type.getElementType()->isIntegralType() ? std::round(converted) : converted;
      }
    }

    if (var_.isEmpty())
    {
      return;
    }

    // check that we are in a valid range
    const auto currentValue = var_.getCopyAs<f64>();

    if (const auto maxVal = type.getMaxValue(); maxVal.has_value() && maxVal.value() < currentValue)
    {
      std::string err;
      err.append(type.getName());
      err.append(" quantity value ");
      err.append(std::to_string(currentValue));
      err.append(" exceeded the maximum value of ");
      err.append(std::to_string(maxVal.value()));
      err.append(". Saturating to the maximum value.");

      getLogger()->warn(err);
      result_ = Err(std::move(err));
      var_ = maxVal.value();
    }

    if (const auto minVal = type.getMinValue(); minVal.has_value() && currentValue < minVal.value())
    {
      std::string err;
      err.append(type.getName());
      err.append(" quantity value ");
      err.append(std::to_string(currentValue));
      err.append(" smaller than the minimum value of ");
      err.append(std::to_string(minVal.value()));
      err.append(". Saturating to the minimum value.");

      getLogger()->warn(err);
      result_ = Err(std::move(err));
      var_ = minVal.value();
    }
  }

  void apply(const AliasType& type) override { result_ = adaptInner(*type.getAliasedType(), var_); }

  void apply(const OptionalType& type) override
  {
    if (var_.isEmpty())
    {
      return;
    }

    sen::ConstTypeHandle<> baseType = type.getType();
    while (const auto* alias = baseType->asAliasType())
    {
      baseType = alias->getAliasedType();
    }

    if (var_.holds<VarMap>() && var_.get<VarMap>().empty())
    {
      if (baseType->asStructType() == nullptr && baseType->asVariantType() == nullptr)
      {
        warnDeprecatedEmptyInit(&type, true, optionalSuggestionMsg);
        var_ = std::monostate();
        return;
      }
    }
    else if (var_.holds<VarList>() && var_.get<VarList>().empty())
    {
      if (baseType->asSequenceType() == nullptr)
      {
        warnDeprecatedEmptyInit(&type, false, optionalSuggestionMsg);
        var_ = std::monostate();
        return;
      }
    }

    result_ = adaptInner(*type.getType(), var_);
  }

private:
  /// Adapts a value inside this one, or this one to the type behind an alias or an optional.
  [[nodiscard]] Result<void, std::string> adaptInner(const Type& type, Var& var)
  {
    VariantAdapter inner(var, nullptr, useStrings_);
    type.accept(inner);
    if (inner.misfit_.has_value())
    {
      markMisfit(*inner.misfit_);
    }
    return inner.result_;
  }

  /// Keeps the first reason. An empty map or list stands for no value, which every type takes.
  void markMisfit(const std::string& why)
  {
    if (!misfit_.has_value() && sizeOfMapOrList(var_) != std::size_t {0U})
    {
      misfit_ = why;
    }
  }

  /// A map or a list is converted to zero where a single value is needed.
  void checkIsSingleValue(const Type& type)
  {
    if (sizeOfMapOrList(var_).has_value())
    {
      std::string err;
      err.append("cannot convert a map or a list to ");
      err.append(type.getName());
      markMisfit(err);
    }
  }

  void warnDeprecatedEmptyInit(const Type* type, const bool isObject, std::string_view suggestion)
  {
    std::string warnMsg;
    warnMsg.append("Warning: initializing '");
    warnMsg.append(type->getName());
    warnMsg.append("' with an empty ");
    warnMsg.append(isObject ? "object {}" : "list []");
    warnMsg.append(" is deprecated. Please use ");
    warnMsg.append(suggestion);
    getLogger()->warn(warnMsg);
  }

  void checkDeprecatedInit(const Type* type, std::string_view suggestion)
  {
    const Type* baseType = type;

    while (const auto* alias = baseType->asAliasType())
    {
      baseType = alias->getAliasedType().operator->();
    }

    if (var_.holds<VarMap>() && var_.get<VarMap>().empty())
    {
      if (baseType->asStructType() == nullptr && baseType->asVariantType() == nullptr)
      {
        warnDeprecatedEmptyInit(type, true, suggestion);
      }
    }
    else if (var_.holds<VarList>() && var_.get<VarList>().empty())
    {
      if (baseType->asSequenceType() == nullptr)
      {
        warnDeprecatedEmptyInit(type, false, suggestion);
      }
    }
  }

  void adaptStruct(VarMap& map, const StructType& type)
  {
    if (auto parent = type.getParent())
    {
      adaptStruct(map, *parent.value());
    }

    for (const auto& field: type.getFields())
    {
      if (auto fieldItr = map.find(field.name); fieldItr == map.end())
      {
        if (field.type->asOptionalType())
        {
          map[field.name] = std::monostate();
        }
        else
        {
          std::string err;
          err.append("missing field ");
          err.append(field.name);
          err.append(" of type ");
          err.append(field.type->getName());
          err.append(" while adapting struct to type ");
          err.append(type.getQualifiedName());

          getLogger()->warn(err);
          if (result_.isOk())
          {
            result_ = Err(std::move(err));
          }
          continue;
        }
      }

      auto fieldResult = adaptInner(*field.type, map[field.name]);
      if (fieldResult.isError() && result_.isOk())
      {
        result_ = fieldResult;
      }
    }
  }

  /// Whether two quantities have the same unit, or both have none.
  [[nodiscard]] static bool haveSameUnit(const QuantityType& lhs, const QuantityType& rhs)
  {
    const auto left = lhs.getUnit();
    const auto right = rhs.getUnit();
    return left.has_value() == right.has_value() && (!left.has_value() || *left.value() == *right.value());
  }

  template <typename T>
  void adaptNative(const Type& type, std::string_view suggestion)
  {
    checkDeprecatedInit(&type, suggestion);
    checkIsSingleValue(type);
    try
    {
      var_ = var_.getCopyAs<T, /*checkedConversion=*/true>();
    }
    catch (const std::exception& e)
    {
      std::string err;
      err.append("Invalid format. Cannot convert value to ");
      err.append(type.getName());
      err.append(". Reason: ");
      err.append(e.what());
      err.append(". Please use ");
      err.append(suggestion);

      getLogger()->warn(err);
      // a number that the type cannot hold is cut to the nearest that it can
      if (!var_.holdsIntegralValue() && !var_.holdsFloatingPointValue())
      {
        markMisfit(err);
      }
      result_ = Err(std::move(err));
    }
  }

private:
  Var& var_;
  const Type* originType_ = nullptr;  // type from which the Var was created (optional)
  bool useStrings_ = false;
  Result<void, std::string> result_;
  std::optional<std::string> misfit_;
};

//--------------------------------------------------------------------------------------------------------------
// PartsOfAValue
//--------------------------------------------------------------------------------------------------------------

/// Counts the elements and members that are read for one value, at every depth.
class PartsOfAValue
{
  SEN_NOCOPY_NOMOVE(PartsOfAValue)

public:
  explicit PartsOfAValue(const InputStream& in): in_(in), start_(in.getPosition()) {}
  ~PartsOfAValue() = default;

  void count(std::size_t parts)
  {
    constexpr std::size_t maxPartsForEachByte = 8U;
    count_ += parts;
    if (count_ > maxElementsWithoutBytes && count_ > maxPartsForEachByte * (in_.getPosition() - start_))
    {
      throwRuntimeError("a value says that it has more elements than there are bytes");
    }
  }

private:
  const InputStream& in_;
  std::size_t start_;
  std::size_t count_ = 0U;
};

//--------------------------------------------------------------------------------------------------------------
// StreamReader
//--------------------------------------------------------------------------------------------------------------

class StreamReader: public FullTypeVisitor
{
  SEN_NOCOPY_NOMOVE(StreamReader)

public:
  StreamReader(Var& var, InputStream& in, PartsOfAValue& parts): var_(var), in_(in), parts_(parts) {}

  ~StreamReader() override = default;

public:  // abstractions
  void apply(const Type& type) override { unhandled(type); }

  // native types
  void apply(const NativeType& type) override { unhandled(type); }

  void apply(const NumericType& type) override { unhandled(type); }

  void apply(const IntegralType& type) override { unhandled(type); }

  void apply(const RealType& type) override { unhandled(type); }

  void apply(const ClassType& type) override { unhandled(type); }

public:  // specific types
  void apply(const EnumType& type) override { type.getStorageType().accept(*this); }

  void apply(const VoidType& type) override { std::ignore = type; }

  void apply(const BoolType& type) override
  {
    std::ignore = type;
    readNative<bool>();
  }

  void apply(const UInt8Type& type) override
  {
    std::ignore = type;
    readNative<uint8_t>();
  }

  void apply(const Int16Type& type) override
  {
    std::ignore = type;
    readNative<int16_t>();
  }

  void apply(const UInt16Type& type) override
  {
    std::ignore = type;
    readNative<uint16_t>();
  }

  void apply(const Int32Type& type) override
  {
    std::ignore = type;
    readNative<int32_t>();
  }

  void apply(const UInt32Type& type) override
  {
    std::ignore = type;
    readNative<uint32_t>();
  }

  void apply(const Int64Type& type) override
  {
    std::ignore = type;
    readNative<int64_t>();
  }

  void apply(const UInt64Type& type) override
  {
    std::ignore = type;
    readNative<uint64_t>();
  }

  void apply(const Float32Type& type) override
  {
    std::ignore = type;
    readNative<float32_t>();
  }

  void apply(const Float64Type& type) override
  {
    std::ignore = type;
    readNative<float64_t>();
  }

  void apply(const DurationType& type) override
  {
    std::ignore = type;
    readNative<Duration>();
  }

  void apply(const TimestampType& type) override
  {
    std::ignore = type;
    TimeStamp timeStamp;
    in_.readTimeStamp(timeStamp);
    var_ = timeStamp;
  }

  void apply(const StringType& type) override
  {
    std::ignore = type;
    readNative<std::string>();
  }

  // custom types
  void apply(const CustomType& type) override { apply(static_cast<const Type&>(type)); }

  void apply(const StructType& type) override
  {
    VarMap map {};
    readStruct(type, map);
    var_ = std::move(map);
  }

  void apply(const VariantType& type) override
  {
    uint32_t fieldKey = 0U;
    in_.readUInt32(fieldKey);

    auto* field = type.getFieldFromKey(fieldKey);
    if (field == nullptr)
    {
      std::string err;
      err.append("could not find field '");
      err.append(std::to_string(fieldKey));
      err.append("' in variant '");
      err.append(type.getQualifiedName());
      err.append("'");
      throwRuntimeError(err);
    }

    // read the value
    auto fieldValue = std::make_shared<Var>();
    readPart(*fieldValue, *field->type);

    var_ = KeyedVar(fieldKey, std::move(fieldValue));
  }

  void apply(const SequenceType& type) override
  {
    var_ = VarList {};
    auto& list = var_.get<VarList>();

    uint32_t size = 0U;

    if (type.hasFixedSize())
    {
      size = static_cast<uint32_t>(type.getMaxSize().value());
    }
    else
    {
      in_.readUInt32(size);
      if (const auto maxSize = type.getMaxSize(); maxSize.has_value() && size > maxSize.value())
      {
        throwRuntimeError("received more elements than the sequence can hold");
      }
    }

    // the list grows as its elements are read
    constexpr std::size_t firstPart = 64U;
    list.reserve(std::min<std::size_t>(size, firstPart));
    for (uint32_t i = 0U; i < size; ++i)
    {
      readPart(list.emplace_back(), *type.getElementType());
    }
  }

  void apply(const QuantityType& type) override { type.getElementType()->accept(*this); }

  void apply(const AliasType& type) override { type.getAliasedType()->accept(*this); }

  void apply(const OptionalType& type) override
  {
    bool present = false;
    in_.readBool(present);

    if (present)
    {
      type.getType()->accept(*this);
    }
    else
    {
      var_ = std::monostate();
    }
  }

private:
  template <typename T>
  inline void readNative()
  {
    T val {};
    SerializationTraits<T>::read(in_, val);
    var_ = val;
  }

  [[noreturn]] static void unhandled(const Type& type)
  {
    std::string err;
    err.append("unhandled type '");
    err.append(type.getName());
    err.append("' in StreamReader of GenericRemoteObject");
    throwRuntimeError(err);
  }

  void readPart(Var& var, const Type& type, std::size_t weight = 1U)
  {
    StreamReader reader(var, in_, parts_);
    type.accept(reader);
    parts_.count(weight);
  }

  void readStruct(const StructType& type, VarMap& map)
  {
    if (auto parent = type.getParent())
    {
      readStruct(*parent.value(), map);
    }

    for (const auto& field: type.getFields())
    {
      // a very long name counts as several members
      constexpr std::size_t usualNameSize = 64U;
      Var fieldVar;
      readPart(fieldVar, *field.type, 1U + (field.name.size() / usualNameSize));
      map.try_emplace(field.name, std::move(fieldVar));
    }
  }

private:
  Var& var_;
  InputStream& in_;
  PartsOfAValue& parts_;
};

//--------------------------------------------------------------------------------------------------------------
// StreamWriter
//--------------------------------------------------------------------------------------------------------------

class StreamWriter: public FullTypeVisitor
{
  SEN_NOCOPY_NOMOVE(StreamWriter)

public:
  StreamWriter(const Var& var, OutputStream& out): var_(var), out_(out) {}

  ~StreamWriter() override = default;

public:  // abstractions
  void apply(const Type& type) override { unhandled(type); }

  // native types
  void apply(const NativeType& type) override { unhandled(type); }

  void apply(const NumericType& type) override { unhandled(type); }

  void apply(const IntegralType& type) override { unhandled(type); }

  void apply(const RealType& type) override { unhandled(type); }

  void apply(const ClassType& type) override { unhandled(type); }

public:  // specific types
  void apply(const EnumType& type) override
  {
    if (var_.holds<std::string>())
    {
      if (const auto* enumerator = type.getEnumFromName(var_.get<std::string>()); enumerator != nullptr)
      {
        const Var keyVar {enumerator->key};
        StreamWriter writer(keyVar, out_);
        type.getStorageType().accept(writer);
        return;
      }
    }

    if (var_.isEmpty() || var_.holds<std::string>())
    {
      const auto& enums = type.getEnums();
      const Var defaultKey = enums.empty() ? Var {uint32_t {0U}} : Var {enums.begin()->key};
      StreamWriter writer(defaultKey, out_);
      type.getStorageType().accept(writer);
      return;
    }

    type.getStorageType().accept(*this);
  }

  void apply(const VoidType& type) override { std::ignore = type; }

  void apply(const BoolType& type) override
  {
    std::ignore = type;
    writeNative<bool>();
  }

  void apply(const UInt8Type& type) override
  {
    std::ignore = type;
    writeNative<uint8_t>();
  }

  void apply(const Int16Type& type) override
  {
    std::ignore = type;
    writeNative<int16_t>();
  }

  void apply(const UInt16Type& type) override
  {
    std::ignore = type;
    writeNative<uint16_t>();
  }

  void apply(const Int32Type& type) override
  {
    std::ignore = type;
    writeNative<int32_t>();
  }

  void apply(const UInt32Type& type) override
  {
    std::ignore = type;
    writeNative<uint32_t>();
  }

  void apply(const Int64Type& type) override
  {
    std::ignore = type;
    writeNative<int64_t>();
  }

  void apply(const UInt64Type& type) override
  {
    std::ignore = type;
    writeNative<uint64_t>();
  }

  void apply(const Float32Type& type) override
  {
    std::ignore = type;
    writeNative<float32_t>();
  }

  void apply(const Float64Type& type) override
  {
    std::ignore = type;
    writeNative<float64_t>();
  }

  void apply(const DurationType& type) override
  {
    std::ignore = type;
    writeNative<Duration>();
  }

  void apply(const TimestampType& type) override
  {
    std::ignore = type;
    writeNative<TimeStamp>();
  }

  void apply(const StringType& type) override
  {
    std::ignore = type;
    writeNative<std::string>();
  }

  // custom types
  void apply(const CustomType& type) override { apply(static_cast<const Type&>(type)); }

  void apply(const StructType& type) override { writeStruct(var_.getIf<VarMap>(), type); }

  void apply(const VariantType& type) override
  {
    if (var_.holds<KeyedVar>())
    {
      const auto& [fieldKey, fieldValue] = var_.get<KeyedVar>();
      if (const auto* field = type.getFieldFromKey(fieldKey); field != nullptr)
      {
        out_.writeUInt32(fieldKey);

        const Var emptyValue {};
        StreamWriter writer(fieldValue ? *fieldValue : emptyValue, out_);
        field->type->accept(writer);
        return;
      }
    }

    if (var_.holds<VarMap>())
    {
      const auto& map = var_.get<VarMap>();
      if (const auto typeItr = map.find("type"); typeItr != map.end())
      {
        const VariantField* matchedField = nullptr;
        if (typeItr->second.holds<std::string>())
        {
          const auto& fieldTypeName = typeItr->second.get<std::string>();
          for (const auto& variantField: type.getFields())
          {
            const auto* custom = variantField.type->asCustomType();
            if (variantField.type->getName() == fieldTypeName ||
                (custom != nullptr && custom->getQualifiedName() == fieldTypeName))
            {
              matchedField = &variantField;
              break;
            }
          }
        }
        else if (typeItr->second.holdsIntegralValue())
        {
          matchedField = type.getFieldFromKey(typeItr->second.getCopyAs<uint32_t>());
        }

        if (matchedField != nullptr)
        {
          const auto valueItr = map.find("value");
          const Var emptyValue {};
          const Var& fieldValue = valueItr != map.end() ? valueItr->second : emptyValue;

          out_.writeUInt32(matchedField->key);
          StreamWriter writer(fieldValue, out_);
          matchedField->type->accept(writer);
          return;
        }
      }
    }

    const auto& fields = type.getFields();
    if (!fields.empty())
    {
      const auto& firstField = *fields.begin();
      out_.writeUInt32(firstField.key);

      const Var emptyValue {};
      StreamWriter writer(emptyValue, out_);
      firstField.type->accept(writer);
    }
  }

  void apply(const SequenceType& type) override
  {
    if (type.hasFixedSize())
    {
      const auto size = type.getMaxSize().value();
      if (size == 0U)
      {
        return;
      }

      const auto* list = var_.getIf<VarList>();
      const auto presentCount = list != nullptr ? std::min<std::size_t>(list->size(), size) : std::size_t {0U};

      for (std::size_t i = 0U; i < presentCount; ++i)
      {
        StreamWriter writer((*list)[i], out_);
        type.getElementType()->accept(writer);
      }

      const Var emptyElem {};
      for (std::size_t i = presentCount; i < size; ++i)
      {
        StreamWriter writer(emptyElem, out_);
        type.getElementType()->accept(writer);
      }
      return;
    }

    if (var_.holds<VarList>())
    {
      const auto& list = var_.get<VarList>();
      const auto maxCount =
        type.isBounded() ? std::min<std::size_t>(list.size(), type.getMaxSize().value()) : list.size();
      const auto size = static_cast<uint32_t>(maxCount);
      out_.writeUInt32(size);

      if (size == 0U)
      {
        return;
      }

      // write all the elements
      for (std::size_t i = 0U; i < maxCount; ++i)
      {
        StreamWriter writer(list[i], out_);
        type.getElementType()->accept(writer);
      }
    }
    else
    {
      out_.writeUInt32(0U);
    }
  }

  void apply(const QuantityType& type) override
  {
    if (var_.isEmpty())
    {
      const auto minVal = type.getMinValue();
      const auto maxVal = type.getMaxValue();
      float64_t defaultVal = 0.0;
      if (minVal.has_value() && (defaultVal < minVal.value() || (maxVal.has_value() && defaultVal > maxVal.value())))
      {
        defaultVal = minVal.value();
      }
      else if (maxVal.has_value() && defaultVal > maxVal.value())
      {
        defaultVal = maxVal.value();
      }

      const Var boundedDefault {defaultVal};
      StreamWriter writer(boundedDefault, out_);
      type.getElementType()->accept(writer);
      return;
    }

    type.getElementType()->accept(*this);
  }

  void apply(const AliasType& type) override { type.getAliasedType()->accept(*this); }

  void apply(const OptionalType& type) override
  {
    const auto isPresent = !var_.isEmpty();
    out_.writeBool(isPresent);
    if (isPresent)
    {
      type.getType()->accept(*this);
    }
  }

private:
  template <typename T>
  void writeNative()
  {
    if (var_.holds<std::monostate>())
    {
      SerializationTraits<T>::write(out_, T {});
    }
    else
    {
      SerializationTraits<T>::write(out_, var_.getCopyAs<T>());
    }
  }

  void writeStruct(const VarMap* map, const StructType& type)
  {
    if (auto parent = type.getParent())
    {
      writeStruct(map, *parent.value());
    }

    const Var emptyField {};
    for (const auto& field: type.getFields())
    {
      if (map != nullptr)
      {
        if (const auto itr = map->find(field.name); itr != map->end())
        {
          StreamWriter writer(itr->second, out_);
          field.type->accept(writer);
          continue;
        }
      }

      StreamWriter writer(emptyField, out_);
      field.type->accept(writer);
    }
  }

  [[noreturn]] static void unhandled(const Type& type)
  {
    std::string err;
    err.append("unhandled type '");
    err.append(type.getName());
    err.append("' in StreamReader of GenericRemoteObject");
    throwRuntimeError(err);
  }

private:
  const Var& var_;
  OutputStream& out_;
};

//--------------------------------------------------------------------------------------------------------------
// SerializedSizeGetter
//--------------------------------------------------------------------------------------------------------------

class SerializedSizeGetter: public FullTypeVisitor
{
  SEN_NOCOPY_NOMOVE(SerializedSizeGetter)

public:
  explicit SerializedSizeGetter(const Var& var): var_(var) {}

  ~SerializedSizeGetter() override = default;

  [[nodiscard]] uint32_t getResult() const noexcept { return result_; }

public:  // abstractions
  void apply(const Type& type) override { unhandled(type); }

  // native types
  void apply(const NativeType& type) override { unhandled(type); }

  void apply(const NumericType& type) override { unhandled(type); }

  void apply(const IntegralType& type) override { unhandled(type); }

  void apply(const RealType& type) override { unhandled(type); }

  void apply(const ClassType& type) override { unhandled(type); }

public:  // specific types
  void apply(const EnumType& type) override { type.getStorageType().accept(*this); }

  void apply(const VoidType& type) override { std::ignore = type; }

  void apply(const BoolType& type) override
  {
    std::ignore = type;
    result_ += computeNative<bool>();
  }

  void apply(const UInt8Type& type) override
  {
    std::ignore = type;
    result_ += computeNative<uint8_t>();
  }

  void apply(const Int16Type& type) override
  {
    std::ignore = type;
    result_ += computeNative<int16_t>();
  }

  void apply(const UInt16Type& type) override
  {
    std::ignore = type;
    result_ += computeNative<uint16_t>();
  }

  void apply(const Int32Type& type) override
  {
    std::ignore = type;
    result_ += computeNative<int32_t>();
  }

  void apply(const UInt32Type& type) override
  {
    std::ignore = type;
    result_ += computeNative<uint32_t>();
  }

  void apply(const Int64Type& type) override
  {
    std::ignore = type;
    result_ += computeNative<int64_t>();
  }

  void apply(const UInt64Type& type) override
  {
    std::ignore = type;
    result_ += computeNative<uint64_t>();
  }

  void apply(const Float32Type& type) override
  {
    std::ignore = type;
    result_ += computeNative<float32_t>();
  }

  void apply(const Float64Type& type) override
  {
    std::ignore = type;
    result_ += computeNative<float64_t>();
  }

  void apply(const DurationType& type) override
  {
    std::ignore = type;
    result_ += computeNative<Duration>();
  }

  void apply(const TimestampType& type) override
  {
    std::ignore = type;
    result_ += computeNative<TimeStamp>();
  }

  void apply(const StringType& type) override
  {
    std::ignore = type;
    result_ += computeNative<std::string>();
  }

  // custom types
  void apply(const CustomType& type) override { apply(static_cast<const Type&>(type)); }

  void apply(const StructType& type) override
  {
    const auto& map = var_.get<VarMap>();

    for (const auto& field: type.getFields())
    {
      SerializedSizeGetter getter(map.find(field.name)->second);
      field.type->accept(getter);

      result_ += getter.getResult();
    }
  }

  void apply(const VariantType& type) override
  {
    const auto& [fieldKey, fieldValue] = var_.get<KeyedVar>();
    result_ += SerializationTraits<uint32_t>::serializedSize(fieldKey);

    SerializedSizeGetter getter(*fieldValue);
    type.getFieldFromKey(fieldKey)->type->accept(getter);

    result_ += getter.getResult();
  }

  void apply(const SequenceType& type) override
  {
    const auto& list = var_.get<VarList>();

    auto size = static_cast<uint32_t>(list.size());
    result_ += SerializationTraits<uint32_t>::serializedSize(size);

    if (size == 0U)
    {
      return;
    }

    // write all the elements
    for (auto& elem: list)
    {
      SerializedSizeGetter getter(elem);
      type.getElementType()->accept(getter);
      result_ += getter.getResult();
    }
  }

  void apply(const QuantityType& type) override { type.getElementType()->accept(*this); }

  void apply(const AliasType& type) override { type.getAliasedType()->accept(*this); }

  void apply(const OptionalType& type) override
  {
    const bool isPresent = !var_.isEmpty();
    result_ += SerializationTraits<bool>::serializedSize(isPresent);
    if (isPresent)
    {
      type.getType()->accept(*this);
    }
  }

private:
  template <typename T>
  uint32_t computeNative()
  {
    return SerializationTraits<T>::serializedSize(var_.getCopyAs<T>());
  }

  [[noreturn]] static void unhandled(const Type& type)
  {
    std::string err;
    err.append("unhandled type '");
    err.append(type.getName());
    err.append("' in StreamReader of GenericRemoteObject");
    throwRuntimeError(err);
  }

private:
  const Var& var_;
  uint32_t result_ = 0U;
};

}  // namespace

//--------------------------------------------------------------------------------------------------------------
// Implementation
//--------------------------------------------------------------------------------------------------------------

void readFromStream(Var& var, InputStream& in, const Type& type)
{
  PartsOfAValue parts(in);
  StreamReader reader(var, in, parts);
  type.accept(reader);
}

void writeToStream(const Var& var, OutputStream& out, const Type& type, MaybeConstTypeHandle<> originType)
{
  if (originType.has_value() && lacksItsValue(var, *originType.value(), type))
  {
    throwRuntimeError("the optional has no value, and one is needed");
  }

  auto varCopy = var;
  VariantAdapter adapter(varCopy, originType.has_value() ? originType.value().type() : nullptr);
  type.accept(adapter);

  // a default in its place would overwrite what the other side has, and nobody would know
  if (const auto& misfit = adapter.getMisfit(); misfit.has_value())
  {
    throwRuntimeError(*misfit);
  }

  StreamWriter writer(varCopy, out);
  type.accept(writer);
}

[[nodiscard]] uint32_t getSerializedSize(const Var& var, const Type* type)
{
  SerializedSizeGetter getter(var);
  type->accept(getter);
  return getter.getResult();
}

Result<void, std::string> adaptVariant(const Type& targetType,
                                       Var& variant,
                                       MaybeConstTypeHandle<> originType,
                                       bool useStrings)
{
  VariantAdapter adapter(variant, originType.has_value() ? originType.value().type() : nullptr, useStrings);
  targetType.accept(adapter);
  return adapter.getResult();
}

}  // namespace sen::impl
