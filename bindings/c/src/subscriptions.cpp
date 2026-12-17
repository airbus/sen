// === subscriptions.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "subscriptions.h"

#include "sen/c/sen.h"

// implementation
#include "counts.h"
#include "handles.h"
#include "held_handles.h"
#include "last_error.h"
#include "owned.h"
#include "sources.h"
#include "store.h"

// sen
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/obj/detail/proxy_object.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component_api.h"

// std
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace sen::c::impl
{
namespace
{

[[nodiscard]] sen_store_slot slotOf(const StoreSlot& slot, sen_object_id id) noexcept
{
  sen_store_slot out {};
  out.size = static_cast<uint32_t>(sizeof(sen_store_slot));
  out.set = slot.set;
  out.index = slot.index;
  out.generation = slot.generation;
  out.id = id;
  return out;
}

[[nodiscard]] uint32_t readU32(const uint8_t* bytes) noexcept
{
  uint32_t value = 0U;
  std::memcpy(&value, bytes, sizeof(value));
  return value;
}

}  // namespace

SubscriptionRecord::SubscriptionRecord(ObjectOwner& owner,
                                       std::shared_ptr<sen::ObjectSource> source,
                                       std::vector<uint32_t> selection,
                                       std::optional<uint32_t> namedClassId)
  : owner_(&owner), source_(std::move(source)), selection_(std::move(selection)), namedClassId_(namedClassId)
{
  counts().subscriptions.fetch_add(1U);
}

// A release that throws here has no caller to answer, so it ends the process. The host's release has run it already
// for every subscription the host holds, and then this returns at once.
SubscriptionRecord::~SubscriptionRecord() { release(); }  // NOLINT(bugprone-exception-escape)

std::vector<ColumnShape> SubscriptionRecord::shapesFor(const sen::ClassType& klass) const
{
  std::vector<const sen::Property*> properties;
  if (selection_.empty())
  {
    for (const auto& property: klass.getProperties(sen::ClassType::SearchMode::includeParents))
    {
      properties.push_back(property.get());
    }
  }
  else
  {
    for (const uint32_t id: selection_)
    {
      // A class that lacks a selected id contributes no column for it.
      if (const auto* property = klass.searchPropertyById(sen::MemberHash {id}); property != nullptr)
      {
        properties.push_back(property);
      }
    }
  }

  std::vector<ColumnShape> shapes;
  shapes.reserve(properties.size());
  for (const auto& property: properties)
  {
    ColumnShape shape;
    shape.propertyId = property->getId().get();
    const auto widest = widestWireSize(*property->getType());
    shape.layout = widest.has_value() ? SEN_CELL_INLINE : SEN_CELL_OFFSET;
    shape.stride = widest.has_value() ? *widest : 8U;
    shapes.push_back(shape);
  }
  return shapes;
}

void SubscriptionRecord::layOutTypedSet(const sen::ClassType& klass)
{
  std::ignore = store_.addSet(klass.getId().get(), shapesFor(klass));
}

void SubscriptionRecord::attach(std::shared_ptr<sen::Interest> interest)
{
  // Installed before attaching, so an object already present reaches the callback and not the binding. The
  // callbacks only note arrivals and departures, whatever thread or phase they fire in.
  std::ignore = subscription_.list.onAdded(
    [this](const auto& iterators)
    {
      for (const auto& object: iterators.untyped())
      {
        pendingAdded_.push_back(object);
      }
    });
  std::ignore = subscription_.list.onRemoved(
    [this](const auto& iterators)
    {
      for (const auto& object: iterators.untyped())
      {
        pendingRemoved_.push_back(object->getId().get());
      }
    });
  subscription_.attachTo(source_, std::move(interest), true);
}

uint32_t SubscriptionRecord::setFor(const sen::Object& object)
{
  if (namedClassId_.has_value())
  {
    return 0U;  // a named class has one set, which objects of its derived classes share
  }
  const sen::ConstTypeHandle<sen::ClassType> klass = object.getClass();
  const uint32_t classId = klass->getId().get();
  if (const auto found = store_.findSet(classId); found.has_value())
  {
    return *found;
  }
  return store_.addSet(classId, shapesFor(*klass));
}

void SubscriptionRecord::writeWhole(uint32_t set, uint32_t position, const sen::Object& object)
{
  scratch_.clear();
  sen::ResizableBufferWriter<> writer(scratch_);
  sen::OutputStream out(writer);
  sen::impl::writeAllPropertiesToStream(&object, out);
  writeBlocks(set, position, true);
}

void SubscriptionRecord::writeChanged(uint32_t set, uint32_t position, const sen::Object& object)
{
  // Only a proxy drains, so only a proxy can say what its last drain found; nothing else is in a list.
  const sen::impl::ProxyObject* proxy = object.asProxyObject();
  if (proxy == nullptr)
  {
    return;
  }
  scratch_.clear();
  sen::ResizableBufferWriter<> writer(scratch_);
  sen::OutputStream out(writer);
  sen::impl::writeChangedPropertiesToStream(proxy, out);
  writeBlocks(set, position, false);
}

void SubscriptionRecord::writeBlocks(uint32_t set, uint32_t position, bool initial)
{
  // One block per property, [id][size][value]; an id no column carries is skipped by its size.
  std::size_t at = 0U;
  while (at + 8U <= scratch_.size())
  {
    const uint32_t id = readU32(scratch_.data() + at);
    const uint32_t length = readU32(scratch_.data() + at + 4U);
    if (at + 8U + length > scratch_.size())
    {
      break;
    }
    std::ignore = initial ? store_.writeInitial(set, position, id, scratch_.data() + at + 8U, length)
                          : store_.write(set, position, id, scratch_.data() + at + 8U, length);
    at += 8U + length;
  }
}

void SubscriptionRecord::advance()
{
  if (released_)
  {
    return;
  }

  store_.beginCycle();
  for (ObjectRecord* record: goneRecords_)
  {
    record->dropOwner();  // the subscription's; a referenced record lives on as a live handle
  }
  goneRecords_.clear();
  added_.clear();
  removed_.clear();

  // Departures first: a change entry names a dense position, and a departure moves another object into the freed
  // one, so a position recorded after this loop is the position the object holds when the cycle ends.
  for (const sen_object_id id: pendingRemoved_)
  {
    const auto located = located_.find(id);
    if (located == located_.end())
    {
      // Left before it was ever applied: its arrival is cancelled, not reported.
      pendingAdded_.erase(
        std::remove_if(
          pendingAdded_.begin(), pendingAdded_.end(), [id](const auto& object) { return object->getId().get() == id; }),
        pendingAdded_.end());
      continue;
    }
    Located& entry = located->second;
    const uint32_t generation = store_.depart(entry.set, entry.index);
    sen_store_slot slot {};
    slot.size = static_cast<uint32_t>(sizeof(sen_store_slot));
    slot.set = entry.set;
    slot.index = entry.index;
    slot.generation = generation;
    slot.id = id;
    removed_.push_back(slot);
    entry.record->markGone();
    goneRecords_.push_back(entry.record);
    located_.erase(located);
  }
  pendingRemoved_.clear();

  // Every object present before this cycle: what its proxy's last drain found changed, and its commit time.
  for (auto& [id, entry]: located_)
  {
    const std::optional<uint32_t> position = store_.positionOf(entry.set, entry.index, entry.generation);
    if (!position.has_value())
    {
      continue;
    }
    const sen::Object& object = entry.record->object();
    writeChanged(entry.set, *position, object);
    store_.touch(entry.set, *position, object.getLastCommitTime().sinceEpoch().getNanoseconds());
  }

  for (const auto& object: pendingAdded_)
  {
    const sen_object_id id = object->getId().get();
    if (located_.count(id) != 0U)
    {
      continue;  // the first holder of an id keeps its slot, as Sen's own maps do
    }
    const uint32_t set = setFor(*object);
    const StoreSlot slot = store_.arrive(set, id, object->getLastCommitTime().sinceEpoch().getNanoseconds());
    writeWhole(set, slot.position, *object);
    added_.push_back(slotOf(slot, id));

    Located entry;
    entry.set = slot.set;
    entry.index = slot.index;
    entry.generation = slot.generation;
    entry.record = new ObjectRecord(object, *owner_);  // NOLINT(cppcoreguidelines-owning-memory): owned by count
    located_.emplace(id, std::move(entry));
  }
  pendingAdded_.clear();

  store_.endCycle(added_, removed_);
}

void SubscriptionRecord::release()
{
  if (released_)
  {
    return;
  }
  released_ = true;
  counts().subscriptions.fetch_sub(1U);

  // Sen's removal callbacks fire here, into a list no read reaches; then everything of the store goes. Each buffer is
  // swapped with an empty one so its capacity goes too: the record lives on with its owner as a released handle.
  subscription_.release(true);
  std::vector<std::shared_ptr<sen::Object>>().swap(pendingAdded_);
  std::vector<sen_object_id>().swap(pendingRemoved_);
  for (auto& [id, entry]: located_)
  {
    entry.record->markGone();
    entry.record->dropOwner();
  }
  std::unordered_map<uint32_t, Located>().swap(located_);
  for (ObjectRecord* record: goneRecords_)
  {
    record->dropOwner();
  }
  std::vector<ObjectRecord*>().swap(goneRecords_);
  std::vector<sen_store_slot>().swap(added_);
  std::vector<sen_store_slot>().swap(removed_);
  std::vector<uint8_t>().swap(scratch_);
  std::vector<uint32_t>().swap(selection_);
  store_.clear();
  source_.reset();
  if (failAfterRelease_)
  {
    throw std::runtime_error("the subscription's release failed");
  }
}

sen_status SubscriptionRecord::borrow(sen_object_id id, sen_object* out)
{
  const auto located = located_.find(id);
  if (located == located_.end())
  {
    return fail(SEN_E_NOT_FOUND, "no present object has that id");
  }
  *out = located->second.record->handle();
  return SEN_OK;
}

sen_status SubscriptionRecord::borrowByName(const char* name, sen_object* out)
{
  for (auto& [id, entry]: located_)
  {
    if (entry.record->object().getName() == name)
    {
      *out = entry.record->handle();
      return SEN_OK;
    }
  }
  return fail(SEN_E_NOT_FOUND, "no present object has that name");
}

sen_status SubscriptionRecord::at(uint32_t set, uint32_t index, uint32_t generation, sen_object* out)
{
  const auto position = store_.positionOf(set, index, generation);
  if (!position.has_value())
  {
    return fail(SEN_E_NOT_FOUND, "no object of that generation sits at that index: it left, or the slot was reused");
  }
  const sen_object_id id = store_.view()->sets[set].ids[*position];  // NOLINT
  return borrow(id, out);
}

}  // namespace sen::c::impl

//--------------------------------------------------------------------------------------------------------------
// The entries
//--------------------------------------------------------------------------------------------------------------

namespace
{

using sen::c::impl::fail;
using sen::c::impl::guard;
using sen::c::impl::SubscriptionRecord;

/// Every entry that takes a subscription handle starts the same way: the host's check, then the subscription's own.
[[nodiscard]] sen_status enterSubscription(sen_subscription sub, SubscriptionRecord** record)
{
  if (sub == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "sub is required");
  }
  *record = sen::c::impl::toSubscriptionRecord(sub);
  if (const sen_status checked = (*record)->owner().checkRunnerEntry(); checked != SEN_OK)
  {
    return checked;
  }
  if ((*record)->isReleased())
  {
    return fail(SEN_E_DETACHED, "the subscription has been released");
  }
  return SEN_OK;
}

[[nodiscard]] bool selectsClass(const sen::Interest& interest, const sen::ClassType& klass)
{
  const auto& condition = interest.getTypeCondition();
  if (const auto* handle = std::get_if<sen::ConstTypeHandle<sen::ClassType>>(&condition); handle != nullptr)
  {
    return (*handle)->getId().get() == klass.getId().get();
  }
  if (const auto* name = std::get_if<std::string>(&condition); name != nullptr)
  {
    return *name == klass.getQualifiedName();
  }
  return false;
}

}  // namespace

extern "C"
{

sen_status sen_host_subscription_take_new(sen_host host,
                                          sen_source source,
                                          const char* query,
                                          const char* class_qualified_name,
                                          const uint32_t* property_ids,
                                          size_t n,
                                          sen_subscription* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (host == nullptr || query == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "host, query and out are required");
      }
      if (n > 0U && property_ids == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "n says there are property ids and none came");
      }
      *out = nullptr;

      sen::c::impl::ObjectOwner* owner = sen::c::impl::toOwner(host);
      if (owner == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "that handle is not a host");
      }
      if (const sen_status checked = owner->checkRunnerEntry(); checked != SEN_OK)
      {
        return checked;
      }
      if (const sen_status made = owner->checkMaker(); made != SEN_OK)
      {
        return made;
      }
      if (owner->heldHandles().isReleasing())
      {
        return fail(SEN_E_STATE, "the host is releasing what it holds, and subscribes to nothing more");
      }
      if (sen::c::impl::insideAccepts())
      {
        return fail(SEN_E_STATE, "nothing is staged, called, subscribed or published from inside an accepts hook");
      }

      auto* sourceRecord = source == nullptr ? nullptr : sen::c::impl::toSourceRecord(source);
      if (sourceRecord != nullptr && &sourceRecord->owner() != owner)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "the source belongs to another host");
      }
      if (sourceRecord != nullptr && sourceRecord->isReleased())
      {
        return fail(SEN_E_STATE, "the source has been released");
      }

      sen::kernel::KernelApi* api = owner->kernelApi();
      if (api == nullptr)
      {
        return fail(SEN_E_STATE, "the host has no running kernel to subscribe through");
      }
      const sen::CustomTypeRegistry& registry = api->getTypes();

      // The interest the subscription attaches; a named class's WHERE is resolved on it here, as its producer would.
      std::shared_ptr<sen::Interest> interest = sen::Interest::make(query, registry);
      if (!interest->getBusCondition().has_value())
      {
        return fail(SEN_E_INVALID_ARGUMENT, "the query names no bus: FROM * is refused, name the session and bus");
      }

      std::optional<uint32_t> namedClassId;
      const sen::ClassType* named = nullptr;
      if (class_qualified_name != nullptr && *class_qualified_name != '\0')
      {
        const auto found = registry.get(std::string(class_qualified_name));
        named = found.has_value() ? (*found)->asClassType() : nullptr;
        if (named == nullptr)
        {
          return fail(SEN_E_NOT_FOUND, "the kernel's registry holds no class of that qualified name");
        }
        if (!selectsClass(*interest, *named))
        {
          return fail(SEN_E_INVALID_ARGUMENT, "with a class named, the query must select that class");
        }
        try
        {
          std::ignore = interest->getOrComputeVarInfoList(named);
        }
        catch (const std::exception& err)
        {
          return fail(SEN_E_NOT_FOUND, err.what());  // Sen names the member the WHERE could not resolve
        }
        namedClassId = named->getId().get();
      }

      // A repeated id names the column it already has, so each selected property is laid out once.
      std::vector<uint32_t> selection;
      selection.reserve(n);
      for (const uint32_t id: sen::Span<const uint32_t>(property_ids, n))
      {
        if (std::find(selection.begin(), selection.end(), id) == selection.end())
        {
          selection.push_back(id);
        }
      }
      // With no source passed, the one the query names is taken last, so a refused subscribe joins no bus.
      const std::string queryBus = sen::asString(*interest->getBusCondition());
      std::shared_ptr<sen::ObjectSource> onSource =
        sourceRecord != nullptr ? sourceRecord->source() : api->getSource(queryBus);
      auto made = std::make_unique<SubscriptionRecord>(*owner, std::move(onSource), std::move(selection), namedClassId);
      if (named != nullptr)
      {
        made->layOutTypedSet(*named);
      }
      made->attach(std::move(interest));
      *out = owner->heldHandles().addSubscription(std::move(made)).handle();

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_subscription_count(sen_subscription sub, size_t* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "out is required");
      }
      SubscriptionRecord* record = nullptr;
      if (const sen_status checked = enterSubscription(sub, &record); checked != SEN_OK)
      {
        return checked;
      }
      *out = record->count();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_subscription_store(sen_subscription sub, const sen_store_view** out)
{
  return guard(
    [&]() -> sen_status
    {
      if (out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "out is required");
      }
      SubscriptionRecord* record = nullptr;
      if (const sen_status checked = enterSubscription(sub, &record); checked != SEN_OK)
      {
        return checked;
      }
      *out = record->view();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_subscription_object_borrow(sen_subscription sub, sen_object_id id, sen_object* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "out is required");
      }
      *out = nullptr;
      SubscriptionRecord* record = nullptr;
      if (const sen_status checked = enterSubscription(sub, &record); checked != SEN_OK)
      {
        return checked;
      }
      const sen_status status = record->borrow(id, out);
      if (status == SEN_OK)
      {
        sen::c::impl::clearLastError();
      }
      return status;
    });
}

sen_status sen_subscription_object_borrow_by_name(sen_subscription sub, const char* name, sen_object* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (name == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "name and out are required");
      }
      *out = nullptr;
      SubscriptionRecord* record = nullptr;
      if (const sen_status checked = enterSubscription(sub, &record); checked != SEN_OK)
      {
        return checked;
      }
      const sen_status status = record->borrowByName(name, out);
      if (status == SEN_OK)
      {
        sen::c::impl::clearLastError();
      }
      return status;
    });
}

sen_status sen_subscription_object_at(sen_subscription sub,
                                      uint32_t set,
                                      uint32_t index,
                                      uint32_t generation,
                                      sen_object* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "out is required");
      }
      *out = nullptr;
      SubscriptionRecord* record = nullptr;
      if (const sen_status checked = enterSubscription(sub, &record); checked != SEN_OK)
      {
        return checked;
      }
      const sen_status status = record->at(set, index, generation, out);
      if (status == SEN_OK)
      {
        sen::c::impl::clearLastError();
      }
      return status;
    });
}

sen_status sen_subscription_release(sen_subscription sub)
{
  return guard(
    [&]() -> sen_status
    {
      SubscriptionRecord* record = nullptr;
      if (const sen_status checked = enterSubscription(sub, &record); checked != SEN_OK)
      {
        return checked;
      }
      record->owner().heldHandles().releaseSubscription(*record);
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
