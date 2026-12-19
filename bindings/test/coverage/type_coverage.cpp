// === type_coverage.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "type_coverage.h"

// sen
#include "sen/core/lang/fom_parser.h"
#include "sen/core/lang/stl_resolver.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/type_visitor.h"
#include "sen/core/meta/variant_type.h"

// third party
#include <pugixml.hpp>

// std
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iterator>
#include <map>
#include <optional>
#include <ostream>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace sen::bindings::coverage
{

const std::vector<std::string>& declarationKinds()
{
  static const std::vector<std::string> kinds = {
    "basicData", "simpleData", "enumeratedData", "arrayData", "fixedRecordData", "variantRecordData"};
  return kinds;
}

namespace
{

const std::map<std::string, std::string>& sectionOf()
{
  static const std::map<std::string, std::string> sections = {{"basicData", "basicDataRepresentations"},
                                                              {"simpleData", "simpleDataTypes"},
                                                              {"enumeratedData", "enumeratedDataTypes"},
                                                              {"arrayData", "arrayDataTypes"},
                                                              {"fixedRecordData", "fixedRecordDataTypes"},
                                                              {"variantRecordData", "variantRecordDataTypes"}};
  return sections;
}

const std::map<std::string, std::set<std::string>>& expectedKind()
{
  static const std::map<std::string, std::set<std::string>> kinds = {{"simpleData", {"alias", "quantity"}},
                                                                     {"enumeratedData", {"enum"}},
                                                                     {"arrayData", {"sequence"}},
                                                                     {"fixedRecordData", {"struct"}},
                                                                     {"variantRecordData", {"variant"}}};
  return kinds;
}

class KindOf: public sen::TypeVisitor
{
public:
  using sen::TypeVisitor::apply;

  void apply(const sen::EnumType& /*type*/) override { kind_ = "enum"; }
  void apply(const sen::StructType& /*type*/) override { kind_ = "struct"; }
  void apply(const sen::VariantType& /*type*/) override { kind_ = "variant"; }
  void apply(const sen::SequenceType& /*type*/) override { kind_ = "sequence"; }
  void apply(const sen::ClassType& /*type*/) override { kind_ = "class"; }
  void apply(const sen::QuantityType& /*type*/) override { kind_ = "quantity"; }
  void apply(const sen::AliasType& /*type*/) override { kind_ = "alias"; }
  void apply(const sen::OptionalType& /*type*/) override { kind_ = "optional"; }

  [[nodiscard]] const std::string& kind() const noexcept { return kind_; }

private:
  std::string kind_ = "other";
};

std::string lowered(std::string s)
{
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::vector<std::filesystem::path> sortedEntries(const std::filesystem::path& dir, bool directories)
{
  std::vector<std::filesystem::path> out;
  for (const auto& entry: std::filesystem::directory_iterator(dir))
  {
    if (directories ? entry.is_directory() : (entry.is_regular_file() && entry.path().extension() == ".xml"))
    {
      out.push_back(entry.path());
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string describe(const Declaration& d) { return d.qualified() + " (" + d.kind + ", " + d.document + ")"; }

}  // namespace

std::string Declaration::qualified() const
{
  std::string bare;
  std::copy_if(name.begin(), name.end(), std::back_inserter(bare), [](char c) { return c != '-' && c != '_'; });
  if (!bare.empty())
  {
    bare[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(bare[0])));
  }
  return package + "." + bare;
}

std::optional<std::string> Declaration::predictedAbsence() const
{
  if (kind == "basicData")
  {
    return "basicData never becomes a type";
  }
  if (kind == "arrayData" && (element == "HLAASCIIchar" || element == "HLAunicodeChar") && cardinality == "Dynamic")
  {
    return "a Dynamic char array is the native string";
  }
  if (kind == "enumeratedData" && name == "RPRboolean")
  {
    return "RPRboolean is the native bool";
  }
  return std::nullopt;
}

std::vector<Declaration> readDeclarations(const std::filesystem::path& fomDir)
{
  std::vector<Declaration> out;
  for (const auto& moduleDir: sortedEntries(fomDir, true))
  {
    const std::string package = lowered(moduleDir.filename().string());
    for (const auto& xml: sortedEntries(moduleDir, false))
    {
      pugi::xml_document doc;
      const auto parsed = doc.load_file(xml.c_str());
      if (!parsed)
      {
        throw std::runtime_error("cannot read " + xml.string() + ": " + parsed.description());
      }
      const auto dataTypes = doc.child("objectModel").child("dataTypes");
      for (const auto& kind: declarationKinds())
      {
        for (const auto& node: dataTypes.child(sectionOf().at(kind).c_str()).children(kind.c_str()))
        {
          Declaration d;
          d.kind = kind;
          d.name = node.child("name").child_value();
          d.document = lowered(xml.filename().string());
          d.package = package;
          d.representation = node.child("representation").child_value();
          d.units = node.child("units").child_value();
          d.element = node.child("dataType").child_value();
          d.cardinality = node.child("cardinality").child_value();
          out.push_back(std::move(d));
        }
      }
    }
  }
  return out;
}

SenTypes readTypes(const std::filesystem::path& fomDir)
{
  const auto typeSets = sen::lang::parseFomDocuments(
    sortedEntries(fomDir, true), {}, sortedEntries(fomDir, false), sen::lang::TypeSettings {});
  SenTypes out;
  for (const sen::lang::TypeSet& set: typeSets)
  {
    for (const auto& type: set.types)
    {
      KindOf visitor;
      type->accept(visitor);
      out[{set.fileName, std::string(type->getQualifiedName())}] = visitor.kind();
    }
  }
  return out;
}

int Count::becameTotal() const
{
  int n = 0;
  for (const auto& [kind, made]: became)
  {
    n += made;
  }
  return n;
}

std::vector<std::string> Count::findings() const
{
  std::vector<std::string> out;
  out.reserve(absentUnexplained.size() + kindMismatch.size());
  for (const auto& d: absentUnexplained)
  {
    out.push_back("became no type and nothing predicts it: " + describe(d));
  }
  for (const auto& [d, made]: kindMismatch)
  {
    out.push_back("kind mismatch: " + d.qualified() + " declared " + d.kind + ", Sen made " + made);
  }
  return out;
}

Count count(const std::vector<Declaration>& declarations, const SenTypes& types)
{
  Count result;
  for (const auto& kind: declarationKinds())
  {
    result.declared[kind] = 0;
    result.became[kind] = 0;
  }
  for (const auto& d: declarations)
  {
    ++result.declared[d.kind];
    const auto found = types.find({d.document, d.qualified()});
    const auto predicted = d.predictedAbsence();
    if (found == types.end())
    {
      if (predicted)
      {
        result.absentPredicted.emplace_back(d, *predicted);
      }
      else
      {
        result.absentUnexplained.push_back(d);
      }
      continue;
    }
    const auto expected = expectedKind().find(d.kind);
    if (expected == expectedKind().end() || expected->second.count(found->second) == 0)
    {
      result.kindMismatch.emplace_back(d, found->second);
      continue;
    }
    ++result.became[d.kind];
    if (d.kind == "simpleData" && !d.units.empty() && d.units != "NA" && found->second == "alias")
    {
      result.unitDropped.push_back(d);
    }
  }
  return result;
}

void report(const Count& result, std::ostream& out)
{
  out << "type coverage over the FOM modules\n";
  int declaredTotal = 0;
  for (const auto& kind: declarationKinds())
  {
    const int declared = result.declared.count(kind) != 0 ? result.declared.at(kind) : 0;
    const int became = result.became.count(kind) != 0 ? result.became.at(kind) : 0;
    declaredTotal += declared;
    out << "  " << kind << ": declared " << declared << ", became " << became << '\n';
  }
  out << "  total: declared " << declaredTotal << ", became " << result.becameTotal() << '\n';
  out << "became no type, predicted (" << result.absentPredicted.size() << "):\n";
  for (const auto& [d, why]: result.absentPredicted)
  {
    out << "  " << describe(d) << ": " << why << '\n';
  }
  out << "became no type, unexplained (" << result.absentUnexplained.size() << "):\n";
  for (const auto& d: result.absentUnexplained)
  {
    out << "  " << describe(d) << '\n';
  }
  out << "kind mismatches (" << result.kindMismatch.size() << "):\n";
  for (const auto& [d, made]: result.kindMismatch)
  {
    out << "  " << d.qualified() << ": declared " << d.kind << ", Sen made " << made << '\n';
  }
  out << "unit string dropped, an alias where the declaration names a unit (" << result.unitDropped.size() << "):\n";
  for (const auto& d: result.unitDropped)
  {
    out << "  " << d.qualified() << " units='" << d.units << "' representation=" << d.representation << '\n';
  }
}

}  // namespace sen::bindings::coverage
