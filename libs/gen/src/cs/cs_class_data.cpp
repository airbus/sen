// === cs_class_data.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "cs/cs_class_data.h"

// lib
#include "common/util.h"
#include "cs/cs_collisions.h"
#include "cs/cs_facts.h"
#include "cs/cs_names.h"

// sen
#include "sen/core/meta/callable.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/gen/cs.h"

// inja
#include <inja/json.hpp>

// std
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ios>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace sen::gen::detail
{

namespace
{

// The members a class's own type declares whatever the model gives it.
const std::vector<std::string>& fixedClassMembers()
{
  static const std::vector<std::string> members {"Base",
                                                 "Id",
                                                 "IdsOf",
                                                 "IsAlive",
                                                 "LastCommitTime",
                                                 "Meta",
                                                 "Name",
                                                 "Row",
                                                 "Select",
                                                 "Statics",
                                                 "Subscribe",
                                                 "Subscription"};
  return members;
}

// Each fixed member as C# spells it for this class.
inja::json ownMembers(const sen::ClassType& type)
{
  inja::json own = inja::json::object();
  for (const auto& member: fixedClassMembers())
  {
    own[member] = generatedMember(type, member);
  }
  return own;
}

// The members the runtime's NativeObject and the generated Base declare, and the class's Meta, which the Base names
// unqualified: a Base's own member cannot take any of them.
std::set<std::string> baseReserved(const sen::ClassType& type)
{
  std::set<std::string> reserved {"AcceptsSet", "Answer",       "AnswerWriter",   "Bodies",         "Body",
                                  "Build",      "Construction", "DeferredAnswer", "Dispose",        "EncodeConstructor",
                                  "Id",         "InvokeBody",   "InvokeDeferred", "LastCommitTime", "Name",
                                  "PreCommit",  "PreDrain",     "Raise",          "Registered",     "Stage",
                                  "Staged",     "Unregistered", "Update"};
  reserved.insert(generatedMember(type, "Meta"));
  return reserved;
}

std::string argumentDoc(const sen::Arg& arg) { return csDocOr(arg.description, "The " + arg.name + " argument."); }

// A selection holds one ulong for each 64 properties, and at least one.
std::size_t selectWords(std::size_t properties) { return std::max<std::size_t>(1U, (properties + 63U) / 64U); }

std::string hexWord(std::uint64_t word)
{
  std::ostringstream out;
  out << "0x" << std::hex << word << "UL";
  return out.str();
}

// The arguments of the Select constructor that set one bit.
std::string selectBit(std::size_t words, std::size_t bit)
{
  std::string args;
  for (std::size_t word = 0U; word < words; ++word)
  {
    args.append(word == 0U ? "" : ", ");
    args.append(word == bit / 64U ? "1UL << " + std::to_string(bit % 64U) : std::string("0UL"));
  }
  return args;
}

// Select's words, each with the bit of every property it holds set: what All holds and what ~ keeps.
std::vector<inja::json> selectWordData(std::size_t properties, std::size_t words)
{
  std::vector<inja::json> result;
  for (std::size_t word = 0U; word < words; ++word)
  {
    const std::size_t first = word * 64U;
    const std::size_t bits = properties > first ? std::min<std::size_t>(64U, properties - first) : 0U;
    inja::json json;
    json["field"] = "word" + std::to_string(word) + "_";
    json["arg"] = "word" + std::to_string(word);
    json["mask"] = hexWord(bits == 64U ? ~0ULL : (1ULL << bits) - 1ULL);
    result.push_back(json);
  }
  return result;
}

// The class that declares the event, the type itself or a parent, whose generated type holds its Args and Handler.
const sen::ClassType& declaringClassOf(const sen::ClassType& type, const sen::Event& event)
{
  for (const auto& own: type.getEvents(sen::ClassType::SearchMode::doNotIncludeParents))
  {
    if (own->getId().get() == event.getId().get())
    {
      return type;
    }
  }
  for (const auto& parent: type.getParents())
  {
    if (parent->searchEventById(event.getId()) != nullptr)
    {
      return declaringClassOf(*parent, event);
    }
  }
  return type;
}

// The class that declares the property, the type itself or a parent.
const sen::ClassType& declaringClassOf(const sen::ClassType& type, const sen::Property& property)
{
  for (const auto& own: type.getProperties(sen::ClassType::SearchMode::doNotIncludeParents))
  {
    if (own->getId().get() == property.getId().get())
    {
      return type;
    }
  }
  for (const auto& parent: type.getParents())
  {
    if (parent->searchPropertyById(property.getId()) != nullptr)
    {
      return declaringClassOf(*parent, property);
    }
  }
  return type;
}

// Every method a consumer can call on an object, parents' first: all but the local ones, which only the owner's own
// code reaches. Each is <Name>Async, as C++'s <name> with a MethodCallback.
std::vector<inja::json> callData(const sen::ClassType& type, const CsOptions& opts)
{
  std::vector<inja::json> calls;
  for (const auto& method: type.getMethods(sen::ClassType::SearchMode::includeParents))
  {
    if (method->getLocalOnly())
    {
      continue;
    }
    const std::string csName = capitalize(method->getName());
    inja::json json;
    json["senName"] = method->getName();
    json["csName"] = csName;
    json["csCall"] = generatedMember(type, csName + "Async");
    json["csDecode"] = generatedMember(type, "Decode" + csName + "Answer");
    json["id"] = intToHex(method->getId().get());
    json["csDoc"] = csDoc(method->getDescription());

    std::vector<inja::json> args;
    std::size_t capacity = 0U;
    for (const auto& arg: method->getArgs())
    {
      const CsFacts facts = csFactsOf(*arg.type, opts);
      std::string name = csArgument(arg.name);
      if (name == "deadline")
      {
        name.append("Value");  // the call's own last parameter has this name
      }
      inja::json a;
      a["type"] = facts.argType;
      a["name"] = name;
      a["paramName"] = csParamName(name);
      a["senName"] = arg.name;
      a["write"] = writeOf(facts.write, name);
      a["csDoc"] = argumentDoc(arg);
      args.push_back(a);
      capacity += facts.size.value_or(16U);
    }
    json["args"] = args;
    json["capacity"] = std::max<std::size_t>(capacity, 16U);
    const bool returns = !method->getReturnType()->isVoidType();
    json["returns"] = returns;
    if (returns)
    {
      const CsFacts facts = csFactsOf(*method->getReturnType(), opts);
      json["returnType"] = facts.argType;
      json["read"] = valueRead(facts);
    }
    calls.push_back(json);
  }
  return calls;
}

}  // namespace

const sen::ClassType* parentClassOf(const sen::ClassType& type)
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

inja::json baseData(const sen::ClassType& type, const CsOptions& opts)
{
  const std::string baseName = generatedMember(type, "Base");
  const std::set<std::string> reserved = baseReserved(type);
  inja::json data;
  const auto* parent = parentClassOf(type);
  data["csParentBase"] = parent == nullptr ? std::string("global::Sen.NativeObject")
                                           : csQualified(*parent, opts) + "." + generatedMember(*parent, "Base");

  std::vector<inja::json> bodies;
  bool anyImpl = false;
  std::size_t ownMethods = 0U;
  for (const auto& method: type.getMethods(sen::ClassType::SearchMode::doNotIncludeParents))
  {
    if (!method->getLocalOnly())
    {
      ++ownMethods;
    }
  }
  // Every method is abstract on the Base that declares it, a local one included, which the author writes and calls.
  for (const auto& method: type.getMethods(sen::ClassType::SearchMode::includeParents))
  {
    anyImpl = true;
    if (method->getLocalOnly())
    {
      continue;
    }
    if (method->getDeferred())
    {
      bodies.emplace_back("Deferred");
      continue;
    }
    bodies.emplace_back(method->getReturnType()->isVoidType() ? "Void" : "Returns");
  }
  data["csBodies"] = bodies;
  data["csAbstractBase"] = type.isAbstract() || anyImpl;
  data["csBuildable"] = !type.isAbstract();

  std::vector<inja::json> ctorArgs;
  std::vector<inja::json> statics;
  if (const auto* constructor = type.getConstructor(); constructor != nullptr)
  {
    const std::string staticsName = generatedMember(type, "Statics");
    for (const auto& arg: constructor->getArgs())
    {
      const CsFacts facts = csFactsOf(*arg.type, opts);
      const std::string valueDoc = csDocOr(arg.description, "The value of " + arg.name + ".");
      std::string argName = csArgument(arg.name);
      if (argName == "name")
      {
        argName.append("Value");  // the constructor's first parameter has this name
      }
      inja::json json;
      json["type"] = facts.argType;
      json["name"] = argName;
      json["paramName"] = csParamName(argName);
      json["senName"] = arg.name;
      json["write"] = writeOf(facts.write, argName);
      json["csDoc"] = valueDoc;
      ctorArgs.push_back(json);

      inja::json value;
      value["type"] = facts.argType;
      value["member"] = csMember(arg.name, staticsName, {});
      value["senName"] = arg.name;
      value["csDoc"] = valueDoc;
      value["read"] = valueRead(facts);
      statics.push_back(value);
    }
  }
  data["csCtorArgs"] = ctorArgs;
  data["csStatics"] = statics;

  std::vector<inja::json> props;
  std::vector<inja::json> checked;
  for (const auto& prop: type.getProperties(sen::ClassType::SearchMode::doNotIncludeParents))
  {
    const CsFacts facts = csFactsOf(*prop->getType(), opts);
    const auto category = prop->getCategory();
    inja::json json;
    json["csName"] = csMember(prop->getName(), baseName, reserved);
    json["senName"] = prop->getName();
    json["type"] = facts.argType;
    json["id"] = intToHex(prop->getId().get());
    json["read"] = valueRead(facts);
    json["write"] = writeOf(facts.write, "value");
    json["capacity"] = facts.size.value_or(16U);
    json["settable"] = category != sen::PropertyCategory::staticRW;
    json["protectedSet"] = category == sen::PropertyCategory::staticRO;
    json["csDoc"] = csDoc(prop->getDescription());
    props.push_back(json);
    if (prop->getCheckedSet())
    {
      checked.push_back(json);
    }
  }
  data["csOwnProps"] = props;
  data["csChecked"] = checked;

  std::vector<inja::json> methods;
  std::vector<inja::json> locals;
  std::size_t slot = bodies.size() - ownMethods;
  for (const auto& method: type.getMethods(sen::ClassType::SearchMode::doNotIncludeParents))
  {
    inja::json json;
    const bool local = method->getLocalOnly();
    json["csName"] = local ? csMember(method->getName(), baseName, reserved) : capitalize(method->getName());
    json["senName"] = method->getName();
    if (!local)
    {
      json["slot"] = slot++;
    }
    json["deferred"] = method->getDeferred();
    json["csDoc"] = csDoc(method->getDescription());
    std::vector<inja::json> args;
    std::size_t index = 0U;
    for (const auto& arg: method->getArgs())
    {
      const CsFacts facts = csFactsOf(*arg.type, opts);
      inja::json a;
      a["type"] = facts.argType;
      a["name"] = csArgument(arg.name);
      a["paramName"] = csParamName(a["name"].get<std::string>());
      a["local"] = "a" + std::to_string(index++);
      a["senName"] = arg.name;
      a["read"] = valueRead(facts);
      a["csDoc"] = argumentDoc(arg);
      args.push_back(a);
    }
    json["args"] = args;
    const bool returns = !method->getReturnType()->isVoidType();
    json["returns"] = returns;
    if (returns)
    {
      const CsFacts facts = csFactsOf(*method->getReturnType(), opts);
      json["returnType"] = facts.argType;
      json["write"] = writeOf(facts.write, "value");
    }
    (local ? locals : methods).push_back(json);
  }
  data["csMethods"] = methods;
  data["csLocals"] = locals;
  data["csAnyDeferred"] =
    std::any_of(methods.begin(), methods.end(), [](const inja::json& m) { return m.at("deferred").get<bool>(); });
  data["csAnyImmediate"] =
    std::any_of(methods.begin(), methods.end(), [](const inja::json& m) { return !m.at("deferred").get<bool>(); });
  return data;
}

inja::json eventData(const sen::ClassType& type, const CsOptions& opts)
{
  std::vector<inja::json> watches;
  std::map<std::string, std::shared_ptr<const sen::Property>> watched;
  for (const auto& prop: type.getProperties(sen::ClassType::SearchMode::includeParents))
  {
    const auto category = prop->getCategory();
    if (category != sen::PropertyCategory::dynamicRW && category != sen::PropertyCategory::dynamicRO)
    {
      continue;
    }
    const CsFacts facts = csFactsOf(*prop->getType(), opts);
    const std::string csName = capitalize(prop->getName());
    inja::json watch;
    watch["csName"] = csName;
    watch["csOn"] = generatedMember(type, "On" + csName + "Changed");
    watch["senName"] = prop->getName();
    watch["id"] = intToHex(prop->getId().get());
    watch["type"] = facts.argType;
    watch["read"] = valueRead(facts);
    watches.push_back(watch);
    watched.emplace("On" + csName + "Changed", prop);
  }

  std::vector<inja::json> events;
  for (const auto& event: type.getEvents(sen::ClassType::SearchMode::includeParents))
  {
    const std::string csName = capitalize(event->getName());
    // An event named like a change watch is its overload, as in C++, where one class declares both and the event has
    // arguments; otherwise C++ declares one signature twice, or one class's declaration hides the other's.
    if (const auto clash = watched.find("On" + csName); clash != watched.end())
    {
      const std::string first = "the event " + std::string(event->getName());
      const std::string second = "the change watch of " + std::string(clash->second->getName());
      if (event->getArgs().empty())
      {
        refuseClash(type, first, second, clash->first, ", with one signature in C++");
      }
      if (declaringClassOf(type, *event).getQualifiedName() !=
          declaringClassOf(type, *clash->second).getQualifiedName())
      {
        refuseClash(type, first, second, clash->first, ", declared in different classes");
      }
    }
    const sen::ClassType& declaring = declaringClassOf(type, *event);
    const std::string declaringType = csQualified(declaring, opts);
    std::vector<std::string> reads;
    for (const auto& arg: event->getArgs())
    {
      reads.push_back(csFactsOf(*arg.type, opts).read);
    }
    inja::json json;
    json["csName"] = csName;
    json["csOn"] = generatedMember(type, "On" + csName);
    json["senName"] = event->getName();
    json["id"] = intToHex(event->getId().get());
    json["argsType"] = declaringType + "." + generatedMember(declaring, csName + "Args");
    json["handlerName"] = generatedMember(declaring, csName + "Handler");
    json["handlerType"] = declaringType + "." + json["handlerName"].get<std::string>();
    json["reads"] = reads;
    json["csDoc"] = csDoc(event->getDescription());
    events.push_back(json);
  }

  const std::string baseName = generatedMember(type, "Base");
  const std::set<std::string> reserved = baseReserved(type);
  std::vector<inja::json> own;
  for (const auto& event: type.getEvents(sen::ClassType::SearchMode::doNotIncludeParents))
  {
    const std::string csName = capitalize(event->getName());
    const std::string argsName = generatedMember(type, csName + "Args");
    std::vector<inja::json> args;
    std::size_t capacity = 0U;
    for (const auto& arg: event->getArgs())
    {
      const CsFacts facts = csFactsOf(*arg.type, opts);
      std::string name = csArgument(arg.name);
      if (name == "mode")
      {
        name.append("Value");  // the raise's own last parameter has this name
      }
      inja::json a;
      a["name"] = name;
      a["paramName"] = csParamName(name);
      a["field"] = csMember(arg.name, argsName, {});
      a["senName"] = arg.name;
      a["rowType"] = facts.type;
      a["argType"] = facts.argType;
      a["write"] = writeOf(facts.write, name);
      a["csDoc"] = argumentDoc(arg);
      args.push_back(a);
      capacity += facts.size.value_or(16U);
    }
    inja::json json;
    json["csName"] = csName;
    json["csOn"] = generatedMember(type, "On" + csName);
    json["csArgs"] = argsName;
    json["csHandler"] = generatedMember(type, csName + "Handler");
    json["csRaise"] = csMember(event->getName(), baseName, reserved);
    json["senName"] = event->getName();
    json["id"] = intToHex(event->getId().get());
    json["args"] = args;
    json["capacity"] = std::max<std::size_t>(capacity, 16U);
    json["csDoc"] = csDoc(event->getDescription());
    own.push_back(json);
  }

  inja::json data;
  data["csEvents"] = events;
  data["csOwnEvents"] = own;
  data["csWatches"] = watches;
  return data;
}

inja::json classData(const sen::ClassType& type, const CsOptions& opts)
{
  const inja::json own = ownMembers(type);
  // A property spelled like a member of the class's own type, or of its Row or Select, takes a suffix there.
  std::set<std::string> objectReserved;
  for (const auto& member: own.items())
  {
    objectReserved.insert(member.value().get<std::string>());
  }
  static const std::set<std::string> rowReserved {"CommitTime"};
  static const std::set<std::string> selectReserved {"All", "Has", "None"};
  const std::string rowName = own.at("Row").get<std::string>();
  const std::string selectName = own.at("Select").get<std::string>();

  const auto properties = type.getProperties(sen::ClassType::SearchMode::includeParents);
  const std::size_t words = selectWords(properties.size());
  std::vector<inja::json> props;
  std::vector<inja::json> writable;
  bool anyKeeps = false;
  std::size_t bit = 0U;
  for (const auto& prop: properties)
  {
    const CsFacts facts = csFactsOf(*prop->getType(), opts);
    const std::string csName = capitalize(prop->getName());
    inja::json data = factsJson(facts);
    data["csName"] = csMember(prop->getName(), rowName, rowReserved);
    data["csObject"] = csMember(prop->getName(), type.getName(), objectReserved);
    data["csGetter"] = csName;
    data["csSelect"] = csMember(prop->getName(), selectName, selectReserved);
    data["csSelectBit"] = selectBit(words, bit);
    data["senName"] = prop->getName();
    data["id"] = intToHex(prop->getId().get());
    data["bit"] = bit;
    data["csDoc"] = csDoc(prop->getDescription());
    props.push_back(data);
    anyKeeps = anyKeeps || facts.keeps;
    ++bit;

    if (prop->getCategory() != sen::PropertyCategory::dynamicRW)
    {
      continue;
    }
    // SetNext<Name>Async, as C++'s setNext<Name>; the prefix keeps it clear of a C# keyword and of the object's Id.
    inja::json request;
    request["csRequest"] = csName;
    request["csMember"] = generatedMember(type, "SetNext" + csName + "Async");
    request["senName"] = prop->getName();
    request["csArgType"] = facts.argType;
    request["csWrite"] = writeOf(facts.write, "value");
    request["csCapacity"] = facts.size.value_or(16U);
    request["id"] = data["id"];
    request["csDoc"] = data["csDoc"];
    writable.push_back(request);
  }

  inja::json data;
  data["csOwn"] = own;
  data["csProps"] = props;
  data["csWritable"] = writable;
  data["csCalls"] = callData(type, opts);
  data.update(eventData(type, opts));
  data.update(baseData(type, opts));
  data["csClassId"] = intToHex(type.getId().get());
  data["csAnyKeeps"] = anyKeeps;
  // An assembly built beside a glue names its Package class, which links that glue.
  data["csPackage"] = opts.packageName.empty() || opts.packageNamespace.empty()
                        ? std::string()
                        : "global::" + opts.packageNamespace + ".Package";

  const std::vector<inja::json> selectWordList = selectWordData(properties.size(), words);
  std::string all;
  for (const auto& word: selectWordList)
  {
    all.append(all.empty() ? "" : ", ");
    all.append(word.at("mask").get<std::string>());
  }
  data["csSelectWords"] = selectWordList;
  data["csSelectAll"] = all;
  return data;
}

}  // namespace sen::gen::detail
