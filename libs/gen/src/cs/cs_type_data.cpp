// === cs_type_data.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "cs/cs_type_data.h"

// lib
#include "common/util.h"
#include "cs/cs_collisions.h"
#include "cs/cs_facts.h"
#include "cs/cs_names.h"

// sen
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/unit.h"
#include "sen/core/meta/variant_type.h"
#include "sen/gen/cs.h"

// inja
#include <inja/json.hpp>

// std
#include <cmath>
#include <cstddef>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace sen::gen::detail
{

namespace
{

// The members the generator gives a type, each as C# spells it for the type, as a template reads them.
inja::json ownMembers(const sen::CustomType& type, const std::vector<std::string>& members)
{
  inja::json own = inja::json::object();
  for (const auto& member: members)
  {
    own[member] = generatedMember(type, member);
  }
  return own;
}

// The same members, which a model's member spelled like one of them gives way to.
std::set<std::string> spelled(const inja::json& own)
{
  std::set<std::string> result;
  for (const auto& member: own.items())
  {
    result.insert(member.value().get<std::string>());
  }
  return result;
}

// A scope that already holds the type's generated members.
NameScope scopeOf(const sen::CustomType& type, const inja::json& own)
{
  NameScope scope(type);
  for (const auto& member: own.items())
  {
    scope.add(member.value().get<std::string>(), "the generated " + member.key());
  }
  return scope;
}

}  // namespace

inja::json structData(const sen::StructType& type, const CsOptions& opts)
{
  std::vector<const sen::StructType*> levels;
  for (const auto* level = &type; level != nullptr;)
  {
    levels.insert(levels.begin(), level);
    const auto parent = level->getParent();
    level = parent ? parent.value().type() : nullptr;
  }

  const inja::json own = ownMembers(type, {"ReadFrom", "WriteTo"});
  const std::set<std::string> reserved = spelled(own);
  const std::string name(type.getName());
  NameScope members = scopeOf(type, own);
  NameScope params(type);
  std::vector<inja::json> fields;
  for (const auto* level: levels)
  {
    for (const auto& field: level->getFields())
    {
      const CsFacts facts = csFactsOf(*field.type, opts);
      const std::string csName = csMember(field.name, name, reserved);
      const std::string csArg = csArgument(field.name);
      members.add(csName, "the field " + field.name);
      if (facts.type == "bool")
      {
        members.add(csName + "_", "the byte of the field " + field.name);
      }
      params.add(csArg, "the field " + field.name);

      inja::json data = factsJson(facts);
      data["csName"] = csName;
      data["write"] = writeOf(facts.write, csName);
      data["csArg"] = csArg;
      data["paramName"] = csParamName(csArg);
      data["csDoc"] = csDoc(field.description);
      data["csParamDoc"] = csDocOr(field.description, "The value of " + field.name + ".");
      fields.push_back(data);
    }
  }

  inja::json data;
  data["csOwn"] = own;
  data["csFields"] = fields;
  data["csKeeps"] = csFactsOf(type, opts).keeps;
  return data;
}

inja::json enumData(const sen::EnumType& type, const CsOptions& opts)
{
  const std::string storage = csFactsOf(type.getStorageType(), opts).type;
  const std::string name(type.getName());
  NameScope enumerators(type);
  std::vector<inja::json> enums;
  for (const auto& enumerator: type.getEnums())
  {
    inja::json data;
    data["csName"] = csMember(enumerator.name, name, {});
    data["key"] = enumerator.key;
    data["csDoc"] = csDoc(enumerator.description);
    enumerators.add(data["csName"].get<std::string>(), "the enumerator " + enumerator.name);
    enums.push_back(data);
  }

  inja::json data;
  data["csStorage"] = storage;
  data["csEnums"] = enums;
  return data;
}

inja::json variantData(const sen::VariantType& type, const CsOptions& opts)
{
  std::map<std::string, std::size_t> uses;
  for (const auto& field: type.getFields())
  {
    uses[capitalize(field.type->getName())]++;
  }

  const inja::json own = ownMembers(type, {"Kind", "Kinds", "ReadFrom", "WriteTo"});
  const std::set<std::string> reserved = spelled(own);
  const std::string name(type.getName());
  NameScope members = scopeOf(type, own);
  bool overlaps = true;
  std::vector<inja::json> alternatives;
  // One private constructor per C# type an alternative has, which sets the kind and that alternative.
  std::vector<inja::json> ctors;
  std::map<std::string, std::size_t> ctorOf;
  for (const auto& field: type.getFields())
  {
    const CsFacts facts = csFactsOf(*field.type, opts);
    overlaps = overlaps && !facts.keeps;

    std::string altName = capitalize(field.type->getName());
    if (uses[altName] > 1U)
    {
      altName.append(std::to_string(field.key));
    }
    const std::string csName = csMember(altName, name, reserved);
    const std::string from = generatedMember(type, "From" + csName);
    const std::string what = "the alternative " + std::to_string(field.key);
    members.add(csName, what);
    if (facts.type == "bool")
    {
      members.add(csName + "_", "the byte of " + what);
    }
    members.add(from, "the constructor of " + what);

    inja::json data = factsJson(facts);
    data["csName"] = csName;
    data["csFrom"] = from;
    data["write"] = writeOf(facts.write, csName);
    data["key"] = field.key;
    data["csDoc"] = csDoc(field.description);
    alternatives.push_back(data);

    const auto [at, fresh] = ctorOf.emplace(facts.type, ctors.size());
    if (fresh)
    {
      inja::json ctor;
      ctor["type"] = facts.type;
      ctor["alternatives"] = inja::json::array();
      ctors.push_back(ctor);
    }
    ctors[at->second]["alternatives"].push_back(data);
  }

  inja::json data;
  data["csOwn"] = own;
  data["csAlternatives"] = alternatives;
  data["csCtors"] = ctors;
  data["csOverlaps"] = overlaps && !alternatives.empty();
  data["csKeeps"] = !overlaps;
  return data;
}

inja::json sequenceData(const sen::SequenceType& type, const CsOptions& opts)
{
  const CsFacts element = csFactsOf(*type.getElementType(), opts);
  inja::json data;
  data["csOwn"] = ownMembers(type,
                             {"Count",
                              "ElementBytes",
                              "Empty",
                              "Enumerator",
                              "GetEnumerator",
                              "Item",
                              "MaxCount",
                              "ReadFrom",
                              "ToArray",
                              "WriteTo"});
  data["csElement"] = factsJson(element);
  data["csElement"]["writeItem"] = writeOf(element.write, "items[i]");
  data["csElement"]["writeStored"] = writeOf(element.write, "items_[i]");
  data["csElement"]["writeIndexed"] = writeOf(element.write, "this[i]");
  data["csElement"]["writeDefault"] = writeOf(element.write, "default(" + element.type + ")");
  data["csFixed"] = type.hasFixedSize();
  if (type.getMaxSize().has_value())
  {
    data["csMaxCount"] = *type.getMaxSize();
  }
  return data;
}

inja::json optionalData(const sen::OptionalType& type, const CsOptions& opts)
{
  const CsFacts element = csFactsOf(*type.getType(), opts);
  inja::json data;
  data["csOwn"] = ownMembers(type, {"HasValue", "ReadFrom", "Value", "WriteTo"});
  data["csElement"] = factsJson(element);
  data["csElement"]["writeHeld"] = writeOf(element.write, "value_");
  return data;
}

inja::json quantityData(const sen::QuantityType& type, const CsOptions& opts)
{
  inja::json data;
  data["csOwn"] = ownMembers(type, {"Max", "Min", "ReadFrom", "Unit", "UnitCategory", "UnitName", "Value"});
  data["csElement"] = factsJson(csFactsOf(*type.getElementType(), opts));
  const auto unit = type.getUnit();
  data["csUnit"] = unit ? std::string((*unit)->getAbbreviation()) : std::string {};
  data["csUnitName"] = unit ? std::string((*unit)->getName()) : std::string {};
  data["csUnitCategory"] = unit ? std::string(sen::Unit::getCategoryString((*unit)->getCategory())) : std::string {};

  // A bound as a C# double constant: Sen keeps a quantity's bounds as f64 whatever its element type.
  const auto literal = [](double value)
  {
    if (std::isnan(value))
    {
      return std::string("double.NaN");
    }
    if (std::isinf(value))
    {
      return std::string(value > 0.0 ? "double.PositiveInfinity" : "double.NegativeInfinity");
    }
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(17);
    out << value;
    std::string text = out.str();
    if (text.find_first_of(".eE") == std::string::npos)
    {
      text.append(".0");
    }
    return text;
  };
  if (type.getMinValue().has_value())
  {
    data["csMin"] = literal(*type.getMinValue());
  }
  if (type.getMaxValue().has_value())
  {
    data["csMax"] = literal(*type.getMaxValue());
  }
  return data;
}

}  // namespace sen::gen::detail
