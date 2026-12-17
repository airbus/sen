// === cs_collisions.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "cs/cs_collisions.h"

// lib
#include "common/util.h"
#include "cs/cs_class_data.h"
#include "cs/cs_names.h"

// sen
#include "sen/core/lang/stl_resolver.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/custom_type.h"
#include "sen/gen/cs.h"

// inja
#include <inja/json.hpp>

// std
#include <cstddef>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace sen::gen::detail
{

namespace
{

std::string senName(const inja::json& member) { return member.at("senName").get<std::string>(); }

std::string text(const inja::json& member, const char* key) { return member.at(key).get<std::string>(); }

// What a class's generated Base declares that a subclass's Base sees, each with the member it comes from.
std::vector<std::pair<std::string, std::string>> visibleBaseMembers(const inja::json& data)
{
  std::vector<std::pair<std::string, std::string>> members;
  for (const auto& prop: data.at("csOwnProps"))
  {
    members.emplace_back(text(prop, "csName"), "the property " + senName(prop));
  }
  for (const auto& prop: data.at("csChecked"))
  {
    members.emplace_back(text(prop, "csName") + "AcceptsSet", "the checked hook of " + senName(prop));
  }
  for (const auto& method: data.at("csMethods"))
  {
    members.emplace_back(text(method, "csName") + "Impl", "the method " + senName(method));
  }
  for (const auto& method: data.at("csLocals"))
  {
    members.emplace_back(text(method, "csName"), "the local method " + senName(method));
  }
  for (const auto& event: data.at("csOwnEvents"))
  {
    members.emplace_back(text(event, "csRaise"), "the event " + senName(event));
  }
  return members;
}

// The names the class's own type declares: its fixed members, its properties' getters, its requests, calls,
// registrations and change watches, and the Args and Handler of its own events.
void refuseObjectClashes(const sen::ClassType& type, const inja::json& data)
{
  NameScope object(type);
  for (const auto& member: data.at("csOwn").items())
  {
    object.add(member.value().get<std::string>(), "the generated " + member.key());
  }
  for (const auto& prop: data.at("csProps"))
  {
    object.add(text(prop, "csObject"), "the property " + senName(prop));
  }
  for (const auto& request: data.at("csWritable"))
  {
    object.add(text(request, "csMember"), "the request of " + senName(request));
  }
  for (const auto& call: data.at("csCalls"))
  {
    object.add(text(call, "csCall"), "the method " + senName(call));
    if (call.at("returns").get<bool>())
    {
      object.add(text(call, "csDecode"), "the answer of " + senName(call));
    }
  }
  for (const auto& event: data.at("csEvents"))
  {
    object.add(text(event, "csOn"), "the event " + senName(event));
  }
  for (const auto& event: data.at("csOwnEvents"))
  {
    object.add(text(event, "csArgs"), "the arguments of " + senName(event));
    object.add(text(event, "csHandler"), "the handler of " + senName(event));
  }
  for (const auto& watch: data.at("csWatches"))
  {
    // An event of that name is the watch's overload, which eventData admits only where C++ declares one.
    const std::string name = text(watch, "csOn");
    if (const auto* holder = object.find(name); holder != nullptr && holder->rfind("the event ", 0U) == 0U)
    {
      continue;
    }
    object.add(name, "the change watch of " + senName(watch));
  }
}

// The names the class's Base declares, and those of every parent's Base it derives from.
void refuseBaseClashes(const sen::ClassType& type, const inja::json& data, const CsOptions& opts)
{
  NameScope base(type);
  for (const auto& [name, what]: visibleBaseMembers(data))
  {
    base.add(name, what);
  }
  for (const auto& method: data.at("csMethods"))
  {
    if (method.at("returns").get<bool>())
    {
      base.add("Write" + text(method, "csName") + "Answer", "the answer of " + senName(method));
    }
  }
  for (const auto* parent = parentClassOf(type); parent != nullptr; parent = parentClassOf(*parent))
  {
    inja::json inherited = baseData(*parent, opts);
    inherited.update(eventData(*parent, opts));
    for (const auto& [name, what]: visibleBaseMembers(inherited))
    {
      if (const auto* holder = base.find(name); holder != nullptr)
      {
        refuseClash(type, *holder, what + " of " + std::string(parent->getQualifiedName()), name);
      }
    }
  }
}

// The parameters of each generated method and constructor, and the members of each nested type.
void refuseNestedClashes(const sen::ClassType& type, const inja::json& data)
{
  NameScope row(type);
  NameScope select(type);
  for (const auto& prop: data.at("csProps"))
  {
    row.add(text(prop, "csName"), "the property " + senName(prop));
    if (prop.at("isBool").get<bool>())
    {
      row.add(text(prop, "csName") + "_", "the byte of the property " + senName(prop));
    }
    select.add(text(prop, "csSelect"), "the property " + senName(prop));
  }

  const auto refuseParameters = [&type](const inja::json& args, const std::string& of)
  {
    NameScope params(type);
    for (const auto& arg: args)
    {
      params.add(text(arg, "name"), "the argument " + senName(arg) + " of " + of);
    }
  };
  for (const auto& call: data.at("csCalls"))
  {
    refuseParameters(call.at("args"), senName(call));
  }
  for (const auto& method: data.at("csLocals"))
  {
    refuseParameters(method.at("args"), senName(method));
  }
  for (const auto& event: data.at("csOwnEvents"))
  {
    refuseParameters(event.at("args"), senName(event));
    NameScope fields(type);
    for (const auto& arg: event.at("args"))
    {
      fields.add(text(arg, "field"), "the argument " + senName(arg) + " of " + senName(event));
    }
  }
  refuseParameters(data.at("csCtorArgs"), "the constructor");

  NameScope statics(type);
  for (const auto& value: data.at("csStatics"))
  {
    statics.add(text(value, "member"), "the static property " + senName(value));
  }
}

}  // namespace

void refuseClash(const sen::CustomType& type,
                 const std::string& first,
                 const std::string& second,
                 const std::string& name,
                 const std::string& why)
{
  throw std::runtime_error(std::string("the C# generator cannot emit ")
                             .append(type.getQualifiedName())
                             .append(": ")
                             .append(first)
                             .append(" and ")
                             .append(second)
                             .append(" are both ")
                             .append(name)
                             .append(" in C#")
                             .append(why));
}

void NameScope::add(const std::string& name, const std::string& what)
{
  if (const auto [at, fresh] = names_.emplace(name, what); !fresh)
  {
    refuseClash(type_, at->second, what, name);
  }
}

const std::string* NameScope::find(const std::string& name) const
{
  const auto at = names_.find(name);
  return at == names_.end() ? nullptr : &at->second;
}

void refuseObjectMemberName(const sen::CustomType& type)
{
  const std::string name(type.getName());
  if (name == "Equals" || name == "GetHashCode")
  {
    throw std::runtime_error("the C# generator cannot emit " + std::string(type.getQualifiedName()) +
                             ": its generated type overrides " + name +
                             ", which C# refuses in a type of that name; rename the type in the STL file");
  }
}

void refuseNamespaceClashes(const std::vector<const sen::lang::TypeSet*>& typeSets, const CsOptions& opts)
{
  std::map<std::string, std::string> namespaces;
  for (const auto* set: typeSets)
  {
    const std::string package = computePackageName(*set);
    const std::string ns = csNamespace(package, opts);
    for (std::size_t from = 0U;;)
    {
      const std::size_t dot = ns.find('.', from);
      namespaces.emplace(ns.substr(0U, dot), package);
      if (dot == std::string::npos)
      {
        break;
      }
      from = dot + 1U;
    }
  }
  const auto refuse = [&namespaces](const std::string& what, const std::string& name)
  {
    if (const auto at = namespaces.find(name); at != namespaces.end())
    {
      throw std::runtime_error(std::string("the C# generator cannot emit ")
                                 .append(what)
                                 .append(": its C# name ")
                                 .append(name)
                                 .append(" is also a namespace, from package ")
                                 .append(at->second)
                                 .append("; NAMESPACES can move one of them"));
    }
  };
  for (const auto* set: typeSets)
  {
    for (const auto& type: set->types)
    {
      // An alias is its aliased type in C#, and an interface no type at all.
      if (type->isAliasType() || (type->isClassType() && type->asClassType()->isInterface()))
      {
        continue;
      }
      refuse(std::string(type->getQualifiedName()),
             csNamespace(packageOf(*type), opts) + "." + std::string(type->getName()));
    }
  }
  if (!opts.packageName.empty() && !opts.packageNamespace.empty())
  {
    refuse("the Package class of " + opts.packageName, opts.packageNamespace + ".Package");
  }
}

void refuseClassClashes(const sen::ClassType& type, const inja::json& data, const CsOptions& opts)
{
  refuseNestedClashes(type, data);
  refuseObjectClashes(type, data);
  refuseBaseClashes(type, data, opts);
}

}  // namespace sen::gen::detail
