// === packages.cpp ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/glue.h"
#include "sen/c/sen.h"

// implementation
#include "last_error.h"
#include "packages.h"

// sen
#include "sen/core/base/span.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_registry.h"

// std
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using sen::c::impl::fail;
using sen::c::impl::GluePath;
using sen::c::impl::LinkedClass;

/// A package as this process holds it. The types are kept whole because a kernel taken after a
/// released one gets a fresh registry and has to be given them again.
struct LinkedPackage
{
  std::string name;
  uint64_t token = 0U;
  sen::ExportedTypesList types;
};

std::mutex& linkMutex()
{
  static std::mutex mutex;
  return mutex;
}

std::vector<LinkedPackage>& packages()
{
  static std::vector<LinkedPackage> linked;
  return linked;
}

std::map<uint32_t, LinkedClass>& classes()
{
  static std::map<uint32_t, LinkedClass> byId;
  return byId;
}

/// Raised under the lock each time a package is recorded.
std::atomic<uint64_t>& generationCounter()
{
  static std::atomic<uint64_t> value {0U};
  return value;
}

/// Whether the class declares the member, itself or through a parent.
[[nodiscard]] bool declares(const sen::ClassType& klass, uint32_t memberId, GluePath path)
{
  const sen::MemberHash id {memberId};
  switch (path)
  {
    case GluePath::call:
      return klass.searchMethodById(id) != nullptr;
    case GluePath::event:
      return klass.searchEventById(id) != nullptr;
    case GluePath::change:
      return klass.searchPropertyById(id) != nullptr;
  }
  return false;
}

[[nodiscard]] bool givesPath(const LinkedClass& linked, GluePath path) noexcept
{
  switch (path)
  {
    case GluePath::call:
      return linked.call != nullptr;
    case GluePath::event:
      return linked.onEvent != nullptr;
    case GluePath::change:
      return linked.onChanged != nullptr;
  }
  return false;
}

/// nearestLinked's walk, under the lock. A class that does not declare the member has no parent that does.
[[nodiscard]] const LinkedClass* nearestLinkedLocked(const sen::ClassType& klass, uint32_t memberId, GluePath path)
{
  if (!declares(klass, memberId, path))
  {
    return nullptr;
  }
  if (const auto itr = classes().find(klass.getId().get());
      itr != classes().end() && givesPath(itr->second, path) && itr->second.qualifiedName == klass.getQualifiedName())
  {
    return &itr->second;
  }
  for (const auto& parent: klass.getParents())
  {
    if (const LinkedClass* found = nearestLinkedLocked(*parent, memberId, path); found != nullptr)
    {
      return found;
    }
  }
  return nullptr;
}

/// The registry of the kernel this process runs, from the preload that gave it the linked types until its run
/// returns. linkPackage checks a package linked in between against it. Under the lock.
sen::CustomTypeRegistry*& runningRegistry()
{
  static sen::CustomTypeRegistry* registry = nullptr;
  return registry;
}

/// One package's types into a registry, with the instance maker where the list carries one, every maker before any
/// type: a reader of a running registry that finds a class then finds its maker too. Under the lock.
void addTypes(const sen::ExportedTypesList& types, sen::CustomTypeRegistry& registry)
{
  for (const auto& [type, maker]: types)
  {
    // A class the glue hosts a body for carries no maker, and the kernel's own importers skip a
    // null the same way.
    if (maker != nullptr && type->isClassType())
    {
      registry.addInstanceMaker(*type->asClassType(), maker);
    }
  }
  for (const auto& [type, maker]: types)
  {
    std::ignore = maker;
    registry.add(type);
  }
}

/// The package linked under this name, or nullptr. Called under the lock.
[[nodiscard]] const LinkedPackage* findPackage(const char* name)
{
  for (const auto& linked: packages())
  {
    if (linked.name == name)
    {
      return &linked;
    }
  }
  return nullptr;
}

[[nodiscard]] std::string collisionText(uint32_t classId, const std::string& first, const std::string& second)
{
  std::string text("two classes share the class id ");
  text.append(std::to_string(classId)).append(": '").append(first).append("' and '").append(second);
  text.append("'. The id is a hash of the qualified name, so rename one of them");
  return text;
}

/// Reads the glue's class table into entries this process keeps, refusing a table in which one id
/// stands for two names. Nothing is recorded until the whole table has passed.
[[nodiscard]] sen_status readClasses(const sen::c::GluePackage& package, std::vector<LinkedClass>* out)
{
  for (const auto& entry:
       sen::Span<const sen::c::GlueClass>(package.classes, static_cast<std::size_t>(package.classCount)))
  {
    if (entry.size != sizeof(sen::c::GlueClass) || entry.qualifiedName == nullptr)
    {
      return fail(SEN_E_INVALID_ARGUMENT,
                  "every class entry needs its qualified name, and its size must be this library's sizeof(GlueClass)");
    }

    const std::string name(entry.qualifiedName);
    if (const auto known = classes().find(entry.classId);
        known != classes().end() && known->second.qualifiedName != name)
    {
      return fail(SEN_E_INTERNAL, collisionText(entry.classId, known->second.qualifiedName, name));
    }

    for (const auto& seen: *out)
    {
      if (seen.classId == entry.classId && seen.qualifiedName != name)
      {
        return fail(SEN_E_INTERNAL, collisionText(entry.classId, seen.qualifiedName, name));
      }
    }

    // Staging, the read-backs and the raise work on an object the glue built, so they come with the maker.
    const bool buildable = entry.make != nullptr;
    if (buildable != (entry.stage != nullptr) || buildable != (entry.staged != nullptr) ||
        buildable != (entry.current != nullptr) || buildable != (entry.raise != nullptr))
    {
      return fail(SEN_E_INVALID_ARGUMENT,
                  "a class entry gives its maker, stager, read-backs and raise together, or none of them");
    }

    LinkedClass linked {entry.classId, name};
    linked.make = entry.make;
    linked.stage = entry.stage;
    linked.staged = entry.staged;
    linked.current = entry.current;
    linked.call = entry.call;
    linked.raise = entry.raise;
    linked.onEvent = entry.onEvent;
    linked.onChanged = entry.onChanged;
    out->push_back(std::move(linked));
  }
  return SEN_OK;
}

}  // namespace

namespace sen::c::impl
{

const LinkedClass* findLinkedClass(uint32_t classId)
{
  const std::scoped_lock lock(linkMutex());
  const auto itr = classes().find(classId);
  return itr == classes().end() ? nullptr : &itr->second;
}

const LinkedClass* nearestLinked(const sen::ClassType& klass, uint32_t memberId, GluePath path, uint64_t* generation)
{
  const std::scoped_lock lock(linkMutex());
  *generation = generationCounter().load();
  return nearestLinkedLocked(klass, memberId, path);
}

uint64_t linkGeneration() noexcept { return generationCounter().load(); }

std::size_t LinkedPaths::KeyHash::operator()(const Key& key) const noexcept
{
  std::size_t seed = std::hash<const void*> {}(key.klass);
  seed ^= std::hash<uint32_t> {}(key.memberId) + 0x9e3779b9U + (seed << 6U) + (seed >> 2U);
  return seed ^ static_cast<std::size_t>(key.path);
}

const LinkedClass* LinkedPaths::find(const sen::ConstTypeHandle<sen::ClassType>& klass,
                                     uint32_t memberId,
                                     GluePath path)
{
  const Key key {klass.type(), memberId, path};
  if (const auto known = answers_.find(key); known != answers_.end() && known->second.generation == linkGeneration())
  {
    return known->second.linked;
  }
  uint64_t generation = 0U;
  const LinkedClass* linked = nearestLinked(*klass, memberId, path, &generation);
  answers_.insert_or_assign(key, Answer {klass, linked, generation});
  return linked;
}

void addLinkedTypesTo(sen::CustomTypeRegistry& registry)
{
  const std::scoped_lock lock(linkMutex());
  for (const auto& linked: packages())
  {
    addTypes(linked.types, registry);
  }
  runningRegistry() = &registry;
}

void forgetRunningRegistry()
{
  const std::scoped_lock lock(linkMutex());
  runningRegistry() = nullptr;
}

std::optional<sen::ConstTypeHandle<sen::ClassType>> linkedClassType(uint32_t classId, std::string* package)
{
  const std::scoped_lock lock(linkMutex());
  for (const auto& linked: packages())
  {
    for (const auto& [type, maker]: linked.types)
    {
      std::ignore = maker;
      if (const auto klass = sen::dynamicTypeHandleCast<const sen::ClassType>(type);
          klass.has_value() && klass.value()->getId().get() == classId)
      {
        *package = linked.name;
        return klass;
      }
    }
  }
  return std::nullopt;
}

bool linkedTypeNamed(const std::string& qualifiedName)
{
  const std::scoped_lock lock(linkMutex());
  for (const auto& linked: packages())
  {
    for (const auto& [type, maker]: linked.types)
    {
      std::ignore = maker;
      const auto* custom = type->asCustomType();
      if (custom != nullptr && custom->getQualifiedName() == qualifiedName)
      {
        return true;
      }
    }
  }
  return false;
}

bool linkedTypesAreInAKernel()
{
  const std::scoped_lock lock(linkMutex());
  return runningRegistry() != nullptr;
}

std::size_t linkedPackageCount()
{
  const std::scoped_lock lock(linkMutex());
  return packages().size();
}

}  // namespace sen::c::impl

namespace sen::c
{

sen_status linkPackage(const GluePackage* package)
{
  if (package == nullptr)
  {
    return impl::fail(SEN_E_INVALID_ARGUMENT, "package is required");
  }

  if (package->glueVersion != currentGlueVersion)
  {
    return impl::fail(SEN_E_CONTRACT_MISMATCH,
                      "the package's glue was generated for another version of this library: generate it again with "
                      "this Sen's generator");
  }

  if (package->size != sizeof(GluePackage))
  {
    return impl::fail(SEN_E_INVALID_ARGUMENT, "the package's size is not this library's sizeof(GluePackage)");
  }

  if (package->packageName == nullptr || *package->packageName == '\0')
  {
    return impl::fail(SEN_E_INVALID_ARGUMENT, "a package needs a name: it is what makes a second link idempotent");
  }

  if (package->classCount > 0U && package->classes == nullptr)
  {
    return impl::fail(SEN_E_INVALID_ARGUMENT, "classCount says there are classes and no table came with them");
  }

  if (package->token != package->expectedToken)
  {
    return impl::fail(SEN_E_CONTRACT_MISMATCH,
                      "the token passed to the link is not the one this package's glue was generated with");
  }

  const std::scoped_lock lock(::linkMutex());

  if (const auto* already = ::findPackage(package->packageName); already != nullptr)
  {
    if (already->token != package->token)
    {
      return impl::fail(SEN_E_CONTRACT_MISMATCH, "this package name is already linked under a different token");
    }
    // The classes keep what the first link recorded.
    impl::clearLastError();
    return SEN_OK;
  }

  try
  {
    std::vector<impl::LinkedClass> read;
    read.reserve(static_cast<std::size_t>(package->classCount));
    if (const sen_status status = ::readClasses(*package, &read); status != SEN_OK)
    {
      return status;
    }

    ::LinkedPackage linked;
    linked.name = package->packageName;
    linked.token = package->token;
    if (package->types != nullptr)
    {
      linked.types = *package->types;
    }

    // A kernel already past its preload holds the types its configuration gave it. The glue of a package it has
    // every type of is recorded at once; one it lacks a type of is refused, since a class added while the kernel runs
    // can meet a peer's object it already holds as another class.
    if (const auto* running = ::runningRegistry(); running != nullptr)
    {
      for (const auto& [type, maker]: linked.types)
      {
        std::ignore = maker;
        // What the registry's own add leaves out is nothing a kernel can lack.
        if (!type->isCustomType() || type->isTimestampType() || type->isDurationType())
        {
          continue;
        }
        const std::string name(type->asCustomType()->getQualifiedName());
        if (!running->get(name).has_value())
        {
          return impl::fail(SEN_E_STATE,
                            "the kernel is running and does not hold " + name +
                              ": a package's types reach a kernel before it starts, so link this package in the "
                              "configuration");
        }
      }
    }
    ::packages().push_back(std::move(linked));
    for (auto& entry: read)
    {
      ::classes().emplace(entry.classId, std::move(entry));
    }
    ::generationCounter().fetch_add(1U);
  }
  catch (const std::exception& err)
  {
    return impl::fail(SEN_E_INTERNAL, err.what());
  }

  impl::clearLastError();
  return SEN_OK;
}

}  // namespace sen::c
