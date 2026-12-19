// === exports.cpp =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// implementation
#include "counts.h"
#include "exports.h"
#include "handles.h"
#include "last_error.h"
#include "objects.h"
#include "owned.h"
#include "packages.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/result.h"
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/native_object.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"

// std
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using sen::c::impl::BindingLink;
using sen::c::impl::fail;
using sen::c::impl::guard;
using sen::c::impl::KernelRecord;
using sen::c::impl::ObjectOwner;
using sen::c::impl::ObjectRecord;
using sen::c::impl::OwnedState;
using sen::c::impl::PipelineOwner;

/// One exported class, kept for the process: the make its binding gave and the class it implements.
struct ExportEntry
{
  std::string qualifiedName;
  std::string package;
  std::string className;
  uint32_t classId = 0U;
  sen::ConstTypeHandle<sen::ClassType> base;
  sen_export_make_fn make = nullptr;
  void* user = nullptr;
};

std::mutex& exportMutex()
{
  static std::mutex mutex;
  return mutex;
}

/// By qualified name; a map's entries stay where they are, so a pending build may point at one.
std::map<std::string, ExportEntry>& exports()
{
  static std::map<std::string, ExportEntry> byName;
  return byName;
}

/// The owners of the objects pipelines built, each kept until a later kernel's start finds its object gone.
std::vector<std::unique_ptr<PipelineOwner>>& owners()
{
  static std::vector<std::unique_ptr<PipelineOwner>> held;
  return held;
}

/// The record of the kernel whose pipelines are building objects, which each owner built takes; under the export
/// mutex.
sen::c::impl::KernelRecord*& buildingRecord()
{
  static sen::c::impl::KernelRecord* record = nullptr;
  return record;
}

/// The implementation types a kernel's registry holds the maker under, kept with the process's exports.
std::vector<sen::ConstTypeHandle<sen::ClassType>>& implementations()
{
  static std::vector<sen::ConstTypeHandle<sen::ClassType>> held;
  return held;
}

/// The build a maker runs on this thread: the export, the entry's name, and what the binding built in it.
struct PendingBuild
{
  const ExportEntry* entry = nullptr;
  std::string name;
  std::shared_ptr<sen::NativeObject> object;
  PipelineOwner* owner = nullptr;
};

thread_local PendingBuild* pendingBuild = nullptr;

/// A pointer to an object somebody else owns, for this library's OwnedState and ObjectRecord: the pipeline's drop
/// destroys the object.
template <typename T>
[[nodiscard]] std::shared_ptr<T> notOwning(T* object) noexcept
{
  return std::shared_ptr<T>(std::shared_ptr<T>(), object);
}

[[nodiscard]] std::string lastErrorOr(const char* fallback)
{
  const char* text = sen_last_error();
  return text != nullptr && *text != '\0' ? std::string(text) : std::string(fallback);
}

/// Writes an entry's value as the type it is declared with. Throws with Sen's reason, writing nothing, when the value
/// does not adapt to that type.
void writeEntryValue(const sen::Var& value, sen::OutputStream& out, const sen::Type& type, const std::string& what)
{
  sen::Var adapted = value;
  if (auto result = sen::impl::adaptVariant(type, adapted); result.isError())
  {
    throw std::runtime_error(what + " is not a " + std::string(type.getName()) + ": " + result.getError());
  }
  sen::impl::writeToStream(adapted, out, type);
}

/// The static properties' values in the constructor's order, from the entry's map; the pipeline checked each is there.
[[nodiscard]] std::vector<uint8_t> staticsOf(const sen::ClassType& klass,
                                             const sen::VarMap& args,
                                             const std::string& name)
{
  std::vector<uint8_t> bytes;
  sen::ResizableBufferWriter<> writer(bytes);
  sen::OutputStream out(writer);
  if (const sen::Method* constructor = klass.getConstructor(); constructor != nullptr)
  {
    for (const auto& arg: constructor->getArgs())
    {
      const auto found = args.find(arg.name);
      if (found == args.end())
      {
        throw std::runtime_error("object '" + name + "' has no value for its static property " + arg.name);
      }
      writeEntryValue(found->second, out, *arg.type, "object '" + name + "': the value of " + arg.name);
    }
  }
  return bytes;
}

/// The entry's values of dynamic properties, staged as the binding's constructor stages its own, before the add.
void stageInitialValues(const sen::c::impl::LinkedClass& glue,
                        const sen::ClassType& klass,
                        sen::NativeObject& object,
                        const sen::VarMap& args)
{
  for (const auto& property: klass.getProperties(sen::ClassType::SearchMode::includeParents))
  {
    const auto category = property->getCategory();
    if (category == sen::PropertyCategory::staticRW || category == sen::PropertyCategory::staticRO)
    {
      continue;
    }
    const auto found = args.find(std::string(property->getName()));
    if (found == args.end())
    {
      continue;
    }
    std::vector<uint8_t> bytes;
    sen::ResizableBufferWriter<> writer(bytes);
    sen::OutputStream out(writer);
    const std::string what =
      "object '" + std::string(object.getName()) + "': the value of " + std::string(property->getName());
    writeEntryValue(found->second, out, *property->getType(), what);
    sen::InputStream in(sen::Span<const uint8_t>(bytes.data(), bytes.size()));
    try
    {
      glue.stage(object, property->getId().get(), in);
    }
    catch (const std::exception& err)
    {
      throw std::runtime_error(what + " is refused: " + err.what());
    }
  }
}

/// The one maker every export is registered under. Sen's maker carries nothing of its own, so the class is read from
/// the entry, which a pipeline passes whole.
void makeExported(const std::string& name, const sen::VarMap& args, sen::InstanceStorageType& out)
{
  const auto classItr = args.find("class");
  if (classItr == args.end() || !classItr->second.holds<std::string>())
  {
    throw std::runtime_error("object '" + name +
                             "' names no class: an object built from a YAML objects entry must name its class");
  }
  const auto qualifiedName = classItr->second.getCopyAs<std::string>();

  const ExportEntry* entry = nullptr;
  {
    const std::scoped_lock lock(exportMutex());
    const auto found = exports().find(qualifiedName);
    if (found != exports().end())
    {
      entry = &found->second;
    }
  }
  if (entry == nullptr)
  {
    std::string what = "object '";
    what.append(name).append("': no class is exported as ").append(qualifiedName);
    throw std::runtime_error(what);
  }
  const sen::c::impl::LinkedClass* glue = sen::c::impl::findLinkedClass(entry->classId);
  if (glue == nullptr || glue->make == nullptr)
  {
    throw std::logic_error("the export " + qualifiedName + " lost its class's glue");
  }

  const std::vector<uint8_t> statics = staticsOf(*entry->base.type(), args, name);

  PendingBuild pending;
  pending.entry = entry;
  pending.name = name;
  PendingBuild* const outer = pendingBuild;
  pendingBuild = &pending;
  sen::c::impl::clearLastError();
  sen_status status = SEN_OK;
  try
  {
    status = entry->make(entry->user, name.c_str(), statics.data(), statics.size());
  }
  catch (...)
  {
    pendingBuild = outer;
    throw;
  }
  pendingBuild = outer;

  if (status != SEN_OK || pending.object == nullptr)
  {
    std::string what = "building '";
    what.append(name).append("' as ").append(qualifiedName).append(": ");
    what.append(status != SEN_OK ? lastErrorOr("the export's make failed and gave no message")
                                 : std::string("the export's make returned without building the object"));
    throw std::runtime_error(what);
  }
  stageInitialValues(*glue, *entry->base.type(), *pending.object, args);
  pending.owner->endBuild();
  out = std::move(pending.object);
}

/// This library's own component (makeExportsComponent).
class ExportsComponent final: public sen::kernel::Component
{
  SEN_NOCOPY_NOMOVE(ExportsComponent)

public:
  explicit ExportsComponent(sen::c::impl::KernelRecord& record) noexcept: record_(record) {}
  ~ExportsComponent() override = default;

public:
  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& api) override
  {
    record_.addLinkedTypesOnce(api.getTypes());
    return sen::Ok();
  }

private:
  sen::c::impl::KernelRecord& record_;
};

}  // namespace

namespace sen::c::impl
{

//--------------------------------------------------------------------------------------------------------------
// PipelineOwner
//--------------------------------------------------------------------------------------------------------------

PipelineOwner::~PipelineOwner()
{
  if (detachedRecord_ != nullptr)
  {
    detachedRecord_->dropOwner();  // its host the binding never took, so no release dropped it
  }
}

void PipelineOwner::dropDetachedOnceReleased() noexcept
{
  if (bindingReleased_ && detachedRecord_ != nullptr)
  {
    std::exchange(detachedRecord_, nullptr)->dropOwner();  // nothing of Sen's inside, and the binding released it
  }
}

void PipelineOwner::releaseByBinding() noexcept
{
  {
    const std::scoped_lock lock(postMutex_);
    bindingReleased_ = true;
    dropDetachedOnceReleased();
  }
  bindingHolds_.store(false);  // last: from here the next kernel's sweep may free this owner
}

sen_status PipelineOwner::checkRunnerEntry() const
{
  if (sen::c::impl::insideUserFree())
  {
    return fail(SEN_E_DETACHED, "nothing of the object a pipeline built is reachable from inside a user_free");
  }
  // The phase before the thread, so a thread id reused after the run never passes.
  const auto self = std::this_thread::get_id();
  switch (phase_.load())
  {
    case PipelinePhase::building:
      if (builder_ == self)
      {
        return SEN_OK;  // the make's staging and reads
      }
      break;
    case PipelinePhase::notRegistered:
      break;
    case PipelinePhase::registered:
    case PipelinePhase::releasing:
      if (runner_.load() != self)
      {
        return fail(SEN_E_WRONG_THREAD, "an object a pipeline built is used on that pipeline's thread only");
      }
      return SEN_OK;
    case PipelinePhase::released:
      return fail(SEN_E_DETACHED, "the object a pipeline built has left its pipeline");
  }
  return fail(SEN_E_STATE, "an object a pipeline built is used on that pipeline's thread, from its registered hook on");
}

sen_status PipelineOwner::checkMaker() const
{
  switch (phase_.load())
  {
    case PipelinePhase::registered:
      return SEN_OK;
    case PipelinePhase::building:
      return fail(SEN_E_STATE,
                  "an object a pipeline built makes nothing in its make: calls, registrations, sources, subscriptions "
                  "and objects are made from its registered hook on");
    case PipelinePhase::notRegistered:
      return fail(SEN_E_STATE, "an object a pipeline built makes nothing before its registered hook");
    case PipelinePhase::releasing:
      return fail(SEN_E_STATE, "the object a pipeline built is releasing what it holds, and makes nothing more");
    case PipelinePhase::released:
      break;
  }
  return fail(SEN_E_DETACHED, "the object a pipeline built has left its pipeline");
}

void PipelineOwner::endBuild() noexcept
{
  auto expected = PipelinePhase::building;
  std::ignore = phase_.compare_exchange_strong(expected, PipelinePhase::notRegistered);
}

bool PipelineOwner::enterRegistered() noexcept
{
  if (phase_.load() != PipelinePhase::notRegistered)
  {
    return false;
  }
  runner_.store(std::this_thread::get_id());
  phase_.store(PipelinePhase::registered);
  return true;
}

void PipelineOwner::releaseHandles(BindingLink& root, std::exception_ptr& failure) noexcept
{
  phase_.store(PipelinePhase::releasing);
  std::exception_ptr owned;
  heldHandles_.releaseLive(&owned);
  if (failure == nullptr)
  {
    failure = owned;
  }
  root.failHeldAnswers(sen::MethodCallErrorReason::objectRemoved);  // not sever: released still reaches the binding
  heldHandles_.releaseRest();
  dropApis();
  phase_.store(PipelinePhase::released);
}

void PipelineOwner::hold(std::unique_ptr<OwnedState> state) noexcept
{
  root_ = state->record;
  root_->markPipelineRoot();
  state_ = std::move(state);
}

sen::kernel::KernelApi* PipelineOwner::kernelApi() noexcept
{
  if (run_ != nullptr)
  {
    return run_;
  }
  return registration_;
}

void PipelineOwner::forgetKept(ObjectRecord* record)
{
  if (record != root_)
  {
    heldHandles_.forgetKept(record);
  }
}

void PipelineOwner::retireOffRunner(ObjectRecord* record)
{
  if (record == root_)
  {
    delete record;  // NOLINT(cppcoreguidelines-owning-memory): it does not own the object
    return;
  }
  heldHandles_.retireOffRunner(record);
}

void PipelineOwner::eraseOwned(OwnedState* state)
{
  heldHandles_.eraseOwned(state);  // a child's: the root's own state ends with the object
}

void PipelineOwner::objectDestroyed() noexcept
{
  const std::scoped_lock lock(postMutex_);
  gone_.store(true);
  phase_.store(PipelinePhase::released);
  if (state_ == nullptr)
  {
    return;
  }
  ObjectRecord* record = state_->record;
  record->detach();
  detachedRecord_ = record;
  state_.reset();
  dropDetachedOnceReleased();
}

PendingFree PipelineOwner::release() noexcept
{
  const std::scoped_lock lock(postMutex_);
  if (gone_.exchange(true) || state_ == nullptr)
  {
    return {};
  }
  phase_.store(PipelinePhase::released);
  dropApis();
  state_->link->ownBy(nullptr);
  PendingFree pending = state_->link->severWithoutFree(sen::MethodCallErrorReason::objectRemoved);
  ObjectRecord* record = state_->record;
  record->detach();
  detachedRecord_ = record;
  state_.reset();
  dropDetachedOnceReleased();
  return pending;
}

//--------------------------------------------------------------------------------------------------------------
// The exports
//--------------------------------------------------------------------------------------------------------------

void releasePipelineObjects() noexcept
{
  // A user_free may stop a host or release its own, which take the export mutex and the owner's: run after both.
  std::vector<PendingFree> frees;
  {
    const std::scoped_lock lock(exportMutex());
    frees.reserve(owners().size());
    for (const auto& owner: owners())
    {
      frees.push_back(owner->release());
    }
  }
  for (auto& pending: frees)
  {
    pending.run();
  }
}

void addExportsTo(sen::CustomTypeRegistry& registry, KernelRecord& record)
{
  const std::scoped_lock lock(exportMutex());
  buildingRecord() = &record;
  auto& held = owners();
  held.erase(std::remove_if(held.begin(), held.end(), [](const auto& owner) { return owner->isFreeable(); }),
             held.end());

  implementations().clear();
  for (const auto& [name, entry]: exports())
  {
    const sen::ConstTypeHandle<sen::ClassType> implementation =
      sen::ClassType::makeImplementation(entry.className, entry.base, entry.package.c_str());
    registry.add(implementation);
    registry.addInstanceMaker(*implementation.type(), &makeExported);
    implementations().push_back(implementation);
  }
}

void forgetKernelRecord(KernelRecord& record) noexcept
{
  const std::scoped_lock lock(exportMutex());
  for (const auto& owner: owners())
  {
    if (owner->kernelRecord() == &record)
    {
      owner->takeRecord(nullptr);
    }
  }
  for (const auto& component: record.components())
  {
    component->attachTo(nullptr);  // the binding may hold the component, and its host, past the kernel
  }
  if (buildingRecord() == &record)
  {
    buildingRecord() = nullptr;
  }
}

void attachComponents(KernelRecord& record)
{
  const std::scoped_lock lock(exportMutex());
  for (const auto& component: record.components())
  {
    component->attachTo(&record);
  }
}

void requestStopFor(ComponentRecord& component, int32_t exitCode)
{
  const std::scoped_lock lock(exportMutex());
  if (KernelRecord* record = component.record(); record != nullptr)
  {
    record->requestStop(exitCode);
  }
}

std::size_t exportCount()
{
  const std::scoped_lock lock(exportMutex());
  return exports().size();
}

std::unique_ptr<sen::kernel::Component> makeExportsComponent(KernelRecord& record)
{
  return std::make_unique<ExportsComponent>(record);
}

}  // namespace sen::c::impl

extern "C"
{

sen_status sen_export_class(uint32_t class_id,
                            const char* package,
                            const char* class_name,
                            sen_export_make_fn make,
                            void* user)
{
  return guard(
    [&]() -> sen_status
    {
      if (package == nullptr || class_name == nullptr || make == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "package, class_name and make are required");
      }
      const std::string className(class_name);
      if (className.empty() || className.find('.') != std::string::npos)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "class_name is a class's own name, with no package and no dot");
      }
      if (sen::c::impl::linkedTypesAreInAKernel())
      {
        return fail(SEN_E_STATE, "classes are exported before the kernel is created");
      }

      const sen::c::impl::LinkedClass* glue = sen::c::impl::findLinkedClass(class_id);
      if (glue == nullptr)
      {
        return fail(SEN_E_NOT_FOUND, "no linked package declares a class with that id: link its package first");
      }
      std::string declaring;
      const auto base = sen::c::impl::linkedClassType(class_id, &declaring);
      if (!base.has_value() || glue->make == nullptr || base.value()->isAbstract())
      {
        return fail(SEN_E_UNSUPPORTED, "the class cannot be built: it is abstract");
      }
      if (declaring != package)
      {
        std::string what = glue->qualifiedName;
        what.append(" is linked by the package ").append(declaring).append(", and package names ").append(package);
        return fail(SEN_E_INVALID_ARGUMENT, what);
      }

      std::string qualifiedName = declaring;
      qualifiedName.append(".").append(className);
      if (sen::c::impl::linkedTypeNamed(qualifiedName))
      {
        std::string what = qualifiedName;
        what.append(" is a type the linked package ").append(declaring).append(" carries");
        return fail(SEN_E_REFUSED, what);
      }

      const std::scoped_lock lock(exportMutex());
      if (const auto found = exports().find(qualifiedName); found != exports().end())
      {
        if (found->second.classId != class_id)
        {
          return fail(
            SEN_E_REFUSED,
            qualifiedName + " is exported already, for " + std::string(found->second.base->getQualifiedName()));
        }
        // A later configuration's export of the same class: the next kernel calls its make.
        found->second.make = make;
        found->second.user = user;
        sen::c::impl::clearLastError();
        return SEN_OK;
      }
      exports().emplace(qualifiedName,
                        ExportEntry {qualifiedName, declaring, className, class_id, base.value(), make, user});

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_owned_take_exported(uint32_t class_id,
                                   const char* name,
                                   const uint8_t* ctor,
                                   size_t ctor_len,
                                   const sen_impl_table* impl,
                                   sen_object* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (name == nullptr || impl == nullptr || out == nullptr || (ctor == nullptr && ctor_len != 0U))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "name, impl and out are required, and ctor when ctor_len is set");
      }
      *out = nullptr;
      if (impl->size != sizeof(sen_impl_table))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "impl.size is not this library's sizeof(sen_impl_table)");
      }
      if (impl->method_count != 0U && impl->methods == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "method_count says there are bodies and no array came with them");
      }

      PendingBuild* pending = pendingBuild;
      if (pending == nullptr)
      {
        return fail(SEN_E_STATE,
                    "an exported class's object is built inside its export's make, which a pipeline calls");
      }
      if (pending->object != nullptr)
      {
        return fail(SEN_E_STATE, "an export's make builds one object");
      }
      if (class_id != pending->entry->classId)
      {
        return fail(SEN_E_INVALID_ARGUMENT,
                    "the make of " + pending->entry->qualifiedName + " builds a " +
                      std::string(pending->entry->base->getQualifiedName()) + ", and this is another class");
      }
      if (pending->name != name)
      {
        return fail(SEN_E_INVALID_ARGUMENT,
                    "the pipeline asked for '" + pending->name + "', and the object is named '" + name + "'");
      }

      const sen::c::impl::LinkedClass* glue = sen::c::impl::findLinkedClass(class_id);
      const sen::ClassType& klass = *pending->entry->base.type();
      std::vector<const sen::Method*> methods = sen::c::impl::bodiesOf(klass);
      if (impl->method_count != methods.size())
      {
        return fail(SEN_E_INVALID_ARGUMENT,
                    "the table gives " + std::to_string(impl->method_count) + " method bodies and " +
                      glue->qualifiedName + " has " + std::to_string(methods.size()));
      }

      auto link = std::make_shared<BindingLink>(*impl, std::move(methods));
      std::shared_ptr<sen::NativeObject> object;
      try
      {
        sen::InputStream in(sen::Span<const uint8_t>(ctor, ctor_len));
        object = glue->make(std::string(name), in, link);
      }
      catch (const std::exception& err)
      {
        if (sen::c::impl::decodesAs(ctor, ctor_len, sen::c::impl::constructorTypesOf(klass)))
        {
          return fail(SEN_E_REFUSED, err.what());  // a value the class refused: its range or its check
        }
        return fail(SEN_E_TYPE_MISMATCH,
                    std::string("the bytes are not exactly the constructor's values: ") + err.what());
      }
      if (object == nullptr)
      {
        return fail(SEN_E_INTERNAL, "the glue built no object");
      }

      // The object owns the link, and the pipeline the object; this library holds neither, so the pipeline's drop ends
      // both.
      PipelineOwner* owner = nullptr;
      {
        const std::scoped_lock lock(exportMutex());
        owners().push_back(std::make_unique<PipelineOwner>());
        owner = owners().back().get();
        owner->takeRecord(buildingRecord());
      }
      auto state = std::make_unique<OwnedState>();
      state->object = notOwning(object.get());
      state->link = notOwning(link.get());
      state->weakLink = link;
      state->glue = glue;
      // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
      state->record = new ObjectRecord(notOwning<const sen::Object>(object.get()), *owner);
      state->record->setOwned(state.get());
      link->bind(state->record->handle());
      link->ownBy(owner);
      sen::c::impl::holdUser(impl->user_free);
      *out = state->record->handle();
      owner->hold(std::move(state));

      pending->object = std::move(object);
      pending->owner = owner;
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_component_host(sen_component component, sen_host* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (component == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "component and out are required");
      }
      *out = sen::c::impl::toComponentRecord(component)->hostHandle();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_owned_host(sen_object owned, sen_host* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (owned == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "owned and out are required");
      }
      auto* record = sen::c::impl::toObjectRecord(owned);
      if (!record->wasOwned())
      {
        return fail(SEN_E_INVALID_ARGUMENT, "that handle is not an owned object, so it has no host");
      }
      if (record->isDetached() || record->isRemoved())
      {
        return fail(SEN_E_DETACHED, "the owned object has gone");
      }
      if (record->owner().kind() == sen::c::impl::OwnerKind::pipelineObject)
      {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast): the kind says it is one
        static_cast<PipelineOwner&>(record->owner()).holdForBinding();
      }
      *out = record->owner().hostHandle();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_host_release(sen_host host)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = sen::c::impl::toOwner(host);
      if (owner == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "that handle is not a host");
      }
      if (owner->kind() != sen::c::impl::OwnerKind::pipelineObject)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a component's host is borrowed, and released with its component");
      }
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast): the kind says it is one
      static_cast<PipelineOwner*>(owner)->releaseByBinding();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_host_request_stop(sen_host host, int32_t exit_code)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = sen::c::impl::toOwner(host);
      if (owner == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "that handle is not a host");
      }
      // Under the export mutex, which the kernel's release takes to clear every owner's record: a stop from any thread
      // then reaches a kernel that is still there, or none.
      const std::scoped_lock lock(exportMutex());
      KernelRecord* record = owner->kernelRecord();
      if (record == nullptr || !record->isRunning())
      {
        return fail(SEN_E_STATE, "the host's kernel is not running");
      }
      record->requestStop(exit_code);
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
