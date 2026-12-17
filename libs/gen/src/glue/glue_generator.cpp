// === glue_generator.cpp ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/gen/glue.h"

// lib
#include "common/contract_token.h"
#include "common/type_storage.h"
#include "common/util.h"
#include "glue/glue_templates.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/hash32.h"
#include "sen/core/lang/stl_resolver.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_visitor.h"

// inja
#include <inja/environment.hpp>
#include <inja/json.hpp>
#include <inja/template.hpp>

// std
#include <cstddef>
#include <filesystem>
#include <ios>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace sen::gen
{

namespace
{

// The non-interface parent a generated base derives from, or none.
const sen::ClassType* nonInterfaceParent(const sen::ClassType& type)
{
  for (const auto& parent: type.getParents())
  {
    if (!parent->isInterface())
    {
      return parent.type();
    }
  }
  return nullptr;
}

// The interfaces a level's generated base implements, in the C++ generator's order: its own, then each STL interface
// it extends directly.
std::vector<const sen::ClassType*> interfacesOf(const sen::ClassType& level)
{
  std::vector<const sen::ClassType*> result {&level};
  for (const auto& parent: level.getParents())
  {
    if (parent->isInterface())
    {
      result.push_back(parent.type());
    }
  }
  return result;
}

// Visits each interface a level's generated base implements, with that base's qualified name and the interface's.
template <typename Visit>
void forEachDeclaringInterface(const sen::ClassType& level, detail::TypeStorage& storage, Visit&& visit)
{
  const inja::json& levelData = storage.getOrCreate(level);
  const bool isTemplate = !levelData.at("inheritsFromLocalObject").get<bool>();
  const std::string declBase = std::get<0>(storage.cppTypeName(level)) + "Base" + (isTemplate ? "<>" : "");
  const auto& ifaces = levelData.at("interfacesToImplement");
  const auto ifaceTypes = interfacesOf(level);
  if (ifaces.size() != ifaceTypes.size())
  {
    throw std::logic_error("the glue lost track of the interfaces of " + std::string(level.getQualifiedName()));
  }
  for (std::size_t i = 0U; i < ifaceTypes.size(); ++i)
  {
    visit(ifaces.at(i), declBase, std::get<0>(storage.cppTypeName(*ifaceTypes[i])) + "Interface");
  }
}

// A member's declaration with the base and the interface that declare it. The glue calls the member through them,
// because a member of another kind and the same C++ name, declared in a subclass, would otherwise hide it.
inja::json declaredBy(inja::json member, const std::string& declBase, const std::string& declInterface)
{
  member["declBase"] = declBase;
  member["declInterface"] = declInterface;
  return member;
}

// The members as the C++ generator describes them, by name, from the class and every base it derives from: the
// glue overrides what those bases declare, so it reads their declarations and not a description of its own.
void collectDeclarations(const sen::ClassType& type,
                         detail::TypeStorage& storage,
                         std::map<std::string, inja::json>& methods,
                         std::map<std::string, inja::json>& props)
{
  for (const sen::ClassType* level = &type; level != nullptr; level = nonInterfaceParent(*level))
  {
    forEachDeclaringInterface(
      *level,
      storage,
      [&](const inja::json& iface, const std::string& declBase, const std::string& declInterface)
      {
        for (const auto& method: iface.at("methods"))
        {
          methods.emplace(method.at("name").get<std::string>(), declaredBy(method, declBase, declInterface));
        }
        for (const auto& prop: iface.at("props"))
        {
          props.emplace(prop.at("name").get<std::string>(), declaredBy(prop, declBase, declInterface));
        }
      });
  }
}

// The events as the C++ generator describes them, by name, from the class and every base it derives from.
std::map<std::string, inja::json> declaredEvents(const sen::ClassType& type, detail::TypeStorage& storage)
{
  std::map<std::string, inja::json> events;
  for (const sen::ClassType* level = &type; level != nullptr; level = nonInterfaceParent(*level))
  {
    forEachDeclaringInterface(
      *level,
      storage,
      [&](const inja::json& iface, const std::string& declBase, const std::string& declInterface)
      {
        for (const auto& event: iface.at("events"))
        {
          events.emplace(event.at("name").get<std::string>(), declaredBy(event, declBase, declInterface));
        }
      });
  }
  return events;
}

// The declaration of a member by name, which the glue must find for every member the class has.
inja::json declaredIn(const std::map<std::string, inja::json>& from, std::string_view name, const sen::ClassType& type)
{
  const auto found = from.find(std::string(name));
  if (found == from.end())
  {
    throw std::runtime_error("the glue found no generated declaration of " + std::string(name) + " in " +
                             std::string(type.getQualifiedName()));
  }
  return found->second;
}

// What a class that can be built needs to be hosted: its base, its constructor, a body per method that is not
// local in the C library's slot order, its stageable and readable properties, its checked hooks and its events.
inja::json hostedData(const sen::ClassType& type, detail::TypeStorage& storage)
{
  inja::json data;
  data["hostedName"] = std::string(type.getName()) + "Hosted";
  data["hostable"] = !type.isInterface() && !type.isAbstract();
  if (!data["hostable"].get<bool>())
  {
    return data;
  }

  const inja::json& own = storage.getOrCreate(type);
  const bool isTemplate = !own.at("inheritsFromLocalObject").get<bool>();
  data["qualBase"] = std::get<0>(storage.cppTypeName(type)) + "Base" + (isTemplate ? "<>" : "");
  data["ctorArgs"] = own.contains("constructor") ? own.at("constructor").at("args") : inja::json::array();

  std::map<std::string, inja::json> declaredMethods;
  std::map<std::string, inja::json> declaredProps;
  collectDeclarations(type, storage, declaredMethods, declaredProps);

  // The slot is the method's place among those that are not local, parents' first: the C library's order.
  std::vector<inja::json> methods;
  std::vector<inja::json> localMethods;
  std::size_t slot = 0U;
  for (const auto& method: type.getMethods(sen::ClassType::SearchMode::includeParents))
  {
    inja::json methodData = declaredIn(declaredMethods, method->getName(), type);
    if (method->getLocalOnly())
    {
      localMethods.push_back(methodData);
      continue;
    }
    methodData["slot"] = slot++;
    methods.push_back(methodData);
  }

  std::vector<inja::json> stageProps;
  std::vector<inja::json> readProps;
  std::vector<inja::json> checkedProps;
  for (const auto& prop: type.getProperties(sen::ClassType::SearchMode::includeParents))
  {
    inja::json propData = declaredIn(declaredProps, prop->getName(), type);
    const auto category = prop->getCategory();
    const bool dynamic = category == sen::PropertyCategory::dynamicRW || category == sen::PropertyCategory::dynamicRO;

    inja::json read;
    read["declBase"] = propData.at("declBase");
    read["id"] = propData.at("id");
    read["qualType"] = propData.at("qualType");
    read["reader"] = dynamic ? propData.at("nextGetter") : propData.at("getter").at("name");
    read["getter"] = propData.at("getter").at("name");
    readProps.push_back(read);

    if (dynamic || category == sen::PropertyCategory::staticRO)
    {
      inja::json stage;
      stage["declBase"] = propData.at("declBase");
      stage["id"] = propData.at("id");
      stage["qualType"] = propData.at("qualType");
      stage["setter"] = propData.at("setter").at("name");
      stageProps.push_back(stage);
    }
    if (prop->getCheckedSet())
    {
      checkedProps.push_back(propData);
    }
  }

  // Every event, parents' first, raised through the base's generated emitter.
  const auto events = declaredEvents(type, storage);
  std::vector<inja::json> raiseEvents;
  for (const auto& event: type.getEvents(sen::ClassType::SearchMode::includeParents))
  {
    raiseEvents.push_back(declaredIn(events, event->getName(), type));
  }

  data["methods"] = methods;
  data["localMethods"] = localMethods;
  data["stageProps"] = stageProps;
  data["readProps"] = readProps;
  data["checkedProps"] = checkedProps;
  data["raiseEvents"] = raiseEvents;
  return data;
}

// What a caller needs of a class that is not an interface, abstract ones included: the methods that are not local,
// parents' first, each as the C++ generator declares it, and the name of the function that calls them.
inja::json callerData(const sen::ClassType& type, detail::TypeStorage& storage)
{
  std::map<std::string, inja::json> declaredMethods;
  std::map<std::string, inja::json> declaredProps;
  collectDeclarations(type, storage, declaredMethods, declaredProps);

  std::vector<inja::json> methods;
  for (const auto& method: type.getMethods(sen::ClassType::SearchMode::includeParents))
  {
    if (method->getLocalOnly())
    {
      continue;
    }
    const auto found = declaredMethods.find(std::string(method->getName()));
    if (found == declaredMethods.end())
    {
      throw std::runtime_error("the glue found no generated declaration of " + std::string(method->getName()) + " in " +
                               std::string(type.getQualifiedName()));
    }
    methods.push_back(found->second);
  }

  inja::json data;
  data["callName"] = std::string(type.getName()) + "SenGlueCall";
  data["callMethods"] = methods;
  return data;
}

// What the registrations on a class that is not an interface need, abstract ones included: its events and its dynamic
// properties, parents' first, each as the C++ generator declares it, and the names of the two functions that register.
inja::json registrarData(const sen::ClassType& type, detail::TypeStorage& storage)
{
  std::map<std::string, inja::json> declaredMethods;
  std::map<std::string, inja::json> declaredProps;
  collectDeclarations(type, storage, declaredMethods, declaredProps);
  const auto events = declaredEvents(type, storage);

  std::vector<inja::json> watchEvents;
  for (const auto& event: type.getEvents(sen::ClassType::SearchMode::includeParents))
  {
    watchEvents.push_back(declaredIn(events, event->getName(), type));
  }
  // Sen generates a change registration for a dynamic property only.
  std::vector<inja::json> watchProps;
  for (const auto& prop: type.getProperties(sen::ClassType::SearchMode::includeParents))
  {
    const auto category = prop->getCategory();
    if (category == sen::PropertyCategory::dynamicRW || category == sen::PropertyCategory::dynamicRO)
    {
      watchProps.push_back(declaredIn(declaredProps, prop->getName(), type));
    }
  }

  inja::json data;
  data["onEventName"] = std::string(type.getName()) + "SenGlueOnEvent";
  data["onChangedName"] = std::string(type.getName()) + "SenGlueOnChanged";
  data["watchEvents"] = watchEvents;
  data["watchProps"] = watchProps;
  return data;
}

// Where a type set's glue is written, relative to the output directory: as Sen names the C++ it generates, which
// sen_generate_cs lists to compile.
std::filesystem::path gluePathOf(const sen::lang::TypeSet& typeSet)
{
  const std::filesystem::path typesFile(typeSet.fileName);
  return typeSet.parentDirectory / std::filesystem::path(typesFile.filename().string() + ".glue.cpp");
}

// The identifier a type set's table function is named by, the same in the file and in the package's file.
std::string glueFileId(const std::string& fileName) { return detail::intToHex2(sen::crc32(fileName)); }

// A package name as part of a C identifier: each byte that is not an ASCII letter or digit becomes '_', whatever the
// locale. The C# runtime's Glue.LinkEntryOf names the link entry the same way.
std::string cIdentifier(std::string_view name)
{
  std::string result;
  for (const char c: name)
  {
    const bool letterOrDigit = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    result.push_back(letterOrDigit ? c : '_');
  }
  return result;
}

class TemplateVisitor: protected sen::TypeVisitor
{
public:
  static std::string generate(const sen::CustomType& type,
                              inja::Environment& env,
                              detail::TypeStorage& typeStorage,
                              const detail::GlueTemplateSet& templates,
                              std::vector<inja::json>& classes)
  {
    TemplateVisitor visitor(env, typeStorage, templates, classes);
    type.accept(visitor);
    return visitor.result_;
  }

protected:
  void apply(const sen::Type& type) override { sen::gen::detail::throwUnsupportedType(type); }

  // The glue has nothing to say about a data type: its encoding is the package's.
  void apply(const sen::CustomType& type) override { std::ignore = type; }

  void apply(const sen::ClassType& type) override
  {
    inja::json data = typeStorage_.getOrCreate(type);
    if (type.isInterface())
    {
      return;
    }
    data["qualInterface"] = std::get<0>(typeStorage_.cppTypeName(type)) + "Interface";
    data.update(hostedData(type, typeStorage_));
    result_ = env_.render(templates_.hostedClass, data);
    data.update(callerData(type, typeStorage_));
    result_.append(env_.render(templates_.callerClass, data));
    data.update(registrarData(type, typeStorage_));
    result_.append(env_.render(templates_.registrarClass, data));

    inja::json entry;
    entry["hostable"] = data.at("hostable");
    entry["hostedName"] = data.at("hostedName");
    entry["namespace"] = data.at("namespace");
    entry["classId"] = detail::intToHex(type.getId().get());
    entry["senQual"] = std::string(type.getQualifiedName());
    entry["callName"] = data.at("callName");
    entry["onEventName"] = data.at("onEventName");
    entry["onChangedName"] = data.at("onChangedName");
    classes_.push_back(entry);
  }

private:
  TemplateVisitor(inja::Environment& env,
                  detail::TypeStorage& typeStorage,
                  const detail::GlueTemplateSet& templates,
                  std::vector<inja::json>& classes) noexcept
    : env_(env), typeStorage_(typeStorage), templates_(templates), classes_(classes)
  {
  }

private:
  inja::Environment& env_;
  detail::TypeStorage& typeStorage_;
  const detail::GlueTemplateSet& templates_;
  std::vector<inja::json>& classes_;
  std::string result_;
};

}  // namespace

class GlueGenerator::Impl
{
  SEN_NOCOPY_NOMOVE(Impl)

public:
  Impl()
  {
    detail::configureEnv(env_);
    templates_ = detail::makeGlueTemplates(env_);
    fileTemplate_ = detail::makeGlueFileTemplate(env_);
    packageTemplate_ = detail::makeGluePackageTemplate(env_);
  }

  ~Impl() = default;

public:
  FileContents generate(const sen::lang::TypeSet& typeSet, const GlueOptions& opts)
  {
    const std::filesystem::path typesFile(typeSet.fileName);
    const auto typesHeader = typesFile.filename().string() + ".h";

    inja::json fileData;
    fileData["basePath"] = opts.basePath;
    fileData["typesHeader"] = (typeSet.parentDirectory / std::filesystem::path(typesHeader)).string();
    fileData["fileName"] = typeSet.fileName;
    fileData["fileId"] = glueFileId(typeSet.fileName);

    detail::TypeStorage storage(typeSet);

    std::string visitorResult;
    std::vector<inja::json> classes;
    for (const auto& type: typeSet.types)
    {
      visitorResult.append(TemplateVisitor::generate(*type, env_, storage, templates_, classes));
    }
    fileData["visitorResult"] = visitorResult;
    fileData["classes"] = classes;

    FileContents result;
    result[gluePathOf(typeSet)] = env_.render(fileTemplate_, fileData);
    return result;
  }

  FileContents generatePackage(const std::vector<const sen::lang::TypeSet*>& typeSets, const GlueOptions& opts)
  {
    if (opts.packageName.empty())
    {
      throw std::runtime_error("the glue's package file needs the package's name");
    }

    std::ostringstream token;
    token << "0x" << std::hex << detail::contractToken(typeSets);

    std::vector<inja::json> files;
    for (const auto* set: typeSets)
    {
      inja::json file;
      file["id"] = glueFileId(set->fileName);
      file["name"] = set->fileName;
      files.push_back(file);
    }

    inja::json data;
    data["packageName"] = opts.packageName;
    data["packageId"] = detail::intToHex2(sen::crc32(opts.packageName));
    data["cName"] = cIdentifier(opts.packageName);
    data["token"] = token.str();
    data["files"] = files;

    FileContents result;
    result[std::filesystem::path(opts.packageName + ".glue_package.cpp")] = env_.render(packageTemplate_, data);
    return result;
  }

private:
  inja::Environment env_;
  detail::GlueTemplateSet templates_;
  inja::Template fileTemplate_;
  inja::Template packageTemplate_;
};

//--------------------------------------------------------------------------------------------------------------
// GlueGenerator
//--------------------------------------------------------------------------------------------------------------

GlueGenerator::GlueGenerator(): pimpl_(std::make_unique<Impl>()) {}

GlueGenerator::~GlueGenerator() = default;

GlueGenerator::FileContents GlueGenerator::generate(const sen::lang::TypeSet& typeSet, const GlueOptions& opts)
{
  return pimpl_->generate(typeSet, opts);
}

GlueGenerator::FileContents GlueGenerator::generatePackage(const std::vector<const sen::lang::TypeSet*>& typeSets,
                                                           const GlueOptions& opts)
{
  return pimpl_->generatePackage(typeSets, opts);
}

}  // namespace sen::gen
