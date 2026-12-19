// === cs_generator.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/gen/cs.h"

// lib
#include "common/contract_token.h"
#include "common/type_storage.h"
#include "common/util.h"
#include "cs/cs_class_data.h"
#include "cs/cs_collisions.h"
#include "cs/cs_names.h"
#include "cs/cs_templates.h"
#include "cs/cs_type_data.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/lang/stl_resolver.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_visitor.h"
#include "sen/core/meta/variant_type.h"

// inja
#include <inja/environment.hpp>
#include <inja/json.hpp>
#include <inja/template.hpp>

// std
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <ios>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::gen
{

namespace
{

// Where a type set's C# goes: a FOM's under the directory its reader names; an STL file's under its own directory
// relative to opts.relativeTo, as its glue's, so two files of one name in different directories stay apart.
std::filesystem::path outputDirectory(const sen::lang::TypeSet& typeSet, const CsOptions& opts)
{
  if (opts.relativeTo.empty() || !typeSet.parentDirectory.empty())
  {
    return typeSet.parentDirectory;
  }
  const auto directory = std::filesystem::absolute(typeSet.fileName)
                           .parent_path()
                           .lexically_relative(std::filesystem::absolute(opts.relativeTo));
  if (directory.empty() || *directory.begin() == "..")
  {
    throw std::runtime_error("the C# generator writes each STL file under its directory relative to " +
                             opts.relativeTo.generic_string() + ", and " + typeSet.fileName + " is not under it");
  }
  return directory == "." ? std::filesystem::path {} : directory;
}

class TemplateVisitor: protected sen::TypeVisitor
{
public:
  static std::string generate(const sen::CustomType& type,
                              inja::Environment& env,
                              detail::TypeStorage& typeStorage,
                              const detail::CsTemplateSet& templates,
                              const CsOptions& opts)
  {
    TemplateVisitor visitor(env, typeStorage, templates, opts);
    type.accept(visitor);
    return visitor.result_;
  }

protected:
  void apply(const sen::Type& type) override { detail::throwUnsupportedType(type); }

  void apply(const sen::StructType& type) override
  {
    detail::refuseObjectMemberName(type);
    compute(type, templates_.structType, withEquality(type, detail::structData(type, opts_)));
  }

  void apply(const sen::EnumType& type) override { compute(type, templates_.enumType, detail::enumData(type, opts_)); }

  void apply(const sen::VariantType& type) override
  {
    detail::refuseObjectMemberName(type);
    compute(type, templates_.variantType, withEquality(type, detail::variantData(type, opts_)));
  }

  void apply(const sen::SequenceType& type) override
  {
    detail::refuseObjectMemberName(type);
    compute(type, templates_.sequenceType, withEquality(type, detail::sequenceData(type, opts_)));
  }

  // C# has no alias that crosses an assembly: an alias is its aliased type wherever it is used.
  void apply(const sen::AliasType& type) override { std::ignore = type; }

  void apply(const sen::OptionalType& type) override
  {
    detail::refuseObjectMemberName(type);
    compute(type, templates_.optionalType, withEquality(type, detail::optionalData(type, opts_)));
  }

  void apply(const sen::QuantityType& type) override
  {
    detail::refuseObjectMemberName(type);
    compute(type, templates_.quantityType, withEquality(type, detail::quantityData(type, opts_)));
  }

  // An interface has no C# type.
  void apply(const sen::ClassType& type) override
  {
    if (type.isInterface())
    {
      return;
    }
    detail::refuseObjectMemberName(type);
    inja::json data = detail::classData(type, opts_);
    detail::refuseClassClashes(type, data, opts_);
    data["csSelectEqualityOperators"] = equalityOperators(data.at("csOwn").at("Select").get<std::string>(), 1U);
    compute(type, templates_.classType, withEquality(type, std::move(data)));
  }

private:
  TemplateVisitor(inja::Environment& env,
                  detail::TypeStorage& typeStorage,
                  const detail::CsTemplateSet& templates,
                  const CsOptions& opts) noexcept
    : env_(env), typeStorage_(typeStorage), templates_(templates), opts_(opts)
  {
  }

  // The Equals(object), == and != of a generated value, which its own template follows with nothing more; the type's
  // Equals and GetHashCode are its template's. `depth` is how many types it is nested below a top-level type.
  std::string equalityOperators(const std::string& name, std::size_t depth)
  {
    inja::json data;
    data["name"] = name;
    std::string text = env_.render(templates_.equalityOperators, data);
    while (!text.empty() && text.back() == '\n')
    {
      text.pop_back();
    }
    const std::string indent(4U * depth, ' ');
    std::string result;
    for (std::size_t at = 0U;;)
    {
      const std::size_t end = text.find('\n', at);
      const std::string line = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
      result.append(line.empty() ? line : indent + line);
      if (end == std::string::npos)
      {
        break;
      }
      result.push_back('\n');
      at = end + 1U;
    }
    return result;
  }

  inja::json withEquality(const sen::CustomType& type, inja::json data)
  {
    data["csEqualityOperators"] = equalityOperators(std::string(type.getName()), 0U);
    return data;
  }

  template <typename T>
  void compute(const T& type, const inja::Template& aTemplate, const inja::json& extra)
  {
    inja::json data = typeStorage_.getOrCreate(type);
    data.update(extra);
    const std::string doc = detail::csDoc(type.getDescription());
    data["csDoc"] = doc;
    data["csDocLead"] = doc.empty() ? doc : doc + " ";
    result_ = env_.render(aTemplate, data);
  }

private:
  inja::Environment& env_;
  detail::TypeStorage& typeStorage_;
  const detail::CsTemplateSet& templates_;
  const CsOptions& opts_;
  std::string result_;
};

}  // namespace

class CsGenerator::Impl
{
  SEN_NOCOPY_NOMOVE(Impl)

public:
  Impl()
  {
    detail::configureEnv(env_);
    templates_ = detail::makeCsTemplates(env_);
    fileTemplate_ = detail::makeCsFileTemplate(env_);
    packageTemplate_ = detail::makeCsPackageTemplate(env_);
  }

  ~Impl() = default;

public:
  FileContents generate(const sen::lang::TypeSet& typeSet, const CsOptions& opts)
  {
    inja::json fileData;
    fileData["csNamespace"] = detail::csNamespace(detail::computePackageName(typeSet), opts);

    detail::TypeStorage storage(typeSet);

    std::string visitorResult;
    for (const auto& type: typeSet.types)
    {
      visitorResult.append(TemplateVisitor::generate(*type, env_, storage, templates_, opts));
    }
    fileData["visitorResult"] = visitorResult;

    const std::filesystem::path typesFile(typeSet.fileName);
    FileContents result;
    result[outputDirectory(typeSet, opts) / std::filesystem::path(typesFile.filename().string() + ".cs")] =
      env_.render(fileTemplate_, fileData);
    return result;
  }

  FileContents generatePackage(const std::vector<const sen::lang::TypeSet*>& typeSets, const CsOptions& opts)
  {
    if (opts.packageName.empty() || opts.packageNamespace.empty())
    {
      throw std::runtime_error("the C# package file needs the package's name and its namespace");
    }
    // The Package class sits in the assembly's namespace, beside the model's own types there.
    for (const auto* set: typeSets)
    {
      for (const auto& type: set->types)
      {
        if (type->getName() == "Package" &&
            detail::csNamespace(detail::packageOf(*type), opts) == opts.packageNamespace)
        {
          throw std::runtime_error("the C# generator cannot emit " + std::string(type->getQualifiedName()) +
                                   ": its namespace holds the generated Package class");
        }
      }
    }

    std::ostringstream token;
    token << "0x" << std::hex << detail::contractToken(typeSets);

    // A class an export can implement: every class of the assembly's own packages that can be built. Each gets an
    // exporter on the Package named after it; a name two of its packages share takes its namespace's last part first.
    std::vector<const sen::ClassType*> buildable;
    std::map<std::string, std::size_t> uses;
    for (const auto* set: typeSets)
    {
      for (const auto& type: set->types)
      {
        const auto* klass = type->asClassType();
        const auto& provided = opts.providedPackages;
        if (klass == nullptr || klass->isAbstract() ||
            std::find(provided.begin(), provided.end(), detail::packageOf(*klass)) != provided.end())
        {
          continue;
        }
        buildable.push_back(klass);
        ++uses[std::string(klass->getName())];
      }
    }
    static const std::set<std::string> packageReserved {"ContractToken", "ExportClass", "PackageName"};
    std::vector<inja::json> exports;
    for (const auto* klass: buildable)
    {
      std::string member(klass->getName());
      if (uses[member] > 1U)
      {
        const std::string ns = detail::csNamespace(detail::packageOf(*klass), opts);
        const std::size_t dot = ns.rfind('.');
        member.insert(0U, dot == std::string::npos ? ns : ns.substr(dot + 1U));
      }
      member = detail::csMember(member, "Package", packageReserved);
      const std::string qualified = detail::csQualified(*klass, opts);
      inja::json json;
      json["senQual"] = std::string(klass->getQualifiedName());
      json["member"] = member;
      json["exporter"] = member + "Exporter";
      json["base"] = qualified + "." + detail::generatedMember(*klass, "Base");
      json["statics"] = qualified + "." + detail::generatedMember(*klass, "Statics");
      json["classId"] = qualified + "." + detail::generatedMember(*klass, "Meta") + ".ClassId";
      exports.push_back(json);
    }

    inja::json data;
    data["packageName"] = opts.packageName;
    data["csNamespace"] = opts.packageNamespace;
    data["token"] = token.str();
    data["csExports"] = exports;
    FileContents result;
    result[std::filesystem::path(opts.packageName + "_package.cs")] = env_.render(packageTemplate_, data);
    return result;
  }

private:
  inja::Environment env_;
  detail::CsTemplateSet templates_;
  inja::Template fileTemplate_;
  inja::Template packageTemplate_;
};

//--------------------------------------------------------------------------------------------------------------
// CsGenerator
//--------------------------------------------------------------------------------------------------------------

CsGenerator::CsGenerator(): pimpl_(std::make_unique<Impl>()) {}

CsGenerator::~CsGenerator() = default;

CsGenerator::FileContents CsGenerator::generate(const sen::lang::TypeSet& typeSet, const CsOptions& opts)
{
  return pimpl_->generate(typeSet, opts);
}

void CsGenerator::checkAssembly(const std::vector<const sen::lang::TypeSet*>& typeSets, const CsOptions& opts)
{
  detail::refuseNamespaceClashes(typeSets, opts);
}

std::vector<std::string> CsGenerator::namingWarnings(const std::vector<const sen::lang::TypeSet*>& typeSets,
                                                     const CsOptions& opts)
{
  std::vector<std::string> warnings;
  for (const auto* set: typeSets)
  {
    for (const auto& type: set->types)
    {
      // An alias is its aliased type in C#, and an interface no type at all.
      if (type->isAliasType() || (type->isClassType() && type->asClassType()->isInterface()))
      {
        continue;
      }
      const std::string package = detail::packageOf(*type);
      const std::string ns = detail::csNamespace(package, opts);
      const std::size_t dot = ns.rfind('.');
      const std::string last = dot == std::string::npos ? ns : ns.substr(dot + 1U);
      if (type->getName() == last)
      {
        warnings.push_back(std::string(type->getQualifiedName())
                             .append(" is named like its C# namespace ")
                             .append(ns)
                             .append(", so C# that uses the namespace must write ")
                             .append(ns)
                             .append(".")
                             .append(last)
                             .append(". NAMESPACES gives the package another namespace, for example ")
                             .append(package)
                             .append("=")
                             .append(ns)
                             .append("s"));
      }
    }
  }
  return warnings;
}

CsGenerator::FileContents CsGenerator::generatePackage(const std::vector<const sen::lang::TypeSet*>& typeSets,
                                                       const CsOptions& opts)
{
  return pimpl_->generatePackage(typeSets, opts);
}

}  // namespace sen::gen
