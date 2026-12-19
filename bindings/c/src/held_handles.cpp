// === held_handles.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "held_handles.h"

#include "sen/c/sen.h"

// implementation
#include "calls.h"
#include "counts.h"
#include "intrusive_list.h"
#include "objects.h"
#include "owned.h"
#include "registrations.h"
#include "sources.h"
#include "subscriptions.h"

// sen
#include "sen/core/base/timestamp.h"

// spdlog
#include <spdlog/spdlog.h>

// std
#include <atomic>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::c::impl
{

HeldHandles::HeldHandles(std::string label, std::string callerStopped)
  : label_(std::move(label)), callerStopped_(std::move(callerStopped))
{
}

HeldHandles::~HeldHandles()
{
  // The release leaves both lists empty; an owner freed without one frees what they still own.
  while (OwnedState* state = owned_.popFront())
  {
    delete state;  // NOLINT(cppcoreguidelines-owning-memory): the list owns its states
  }
  while (RegistrationRecord* record = registrations_.popFront())
  {
    delete record;  // NOLINT(cppcoreguidelines-owning-memory): the list owns its records
  }
}

void HeldHandles::cycleStep(sen::TimeStamp now, const std::atomic<bool>& ownerFailed)
{
  // The sweep, so every completion sees the set as the last cycle step left it; then the records let go off the runner;
  // then the stores.
  sweepCalls(now);
  freeRetired();
  advanceStores();
  if (!ownerFailed)
  {
    giveRefusals();
  }
}

void HeldHandles::releaseLive(std::exception_ptr* firstFailure) noexcept
{
  // On the thread the owner's work ended on: pending calls, so their completions find the rest as it was,
  // registrations, owned objects, which leave their handles detached; then, in releaseRest, subscriptions with their
  // stores, sources, and the other records the binding holds. Nothing new starts from the first step on.
  releasing_ = true;
  releaseCalls();
  releaseRegistrations();
  releaseOwned(firstFailure);
}

void HeldHandles::releaseRest() noexcept
{
  releaseStores();
  detachKept();
}

void HeldHandles::addPendingCall(CallRecord* entry)
{
  pending_.pushBack(entry);
  counts().pendingCalls.fetch_add(1U);
}

void HeldHandles::removePendingCall(CallRecord* entry)
{
  if (pending_.remove(entry))
  {
    counts().pendingCalls.fetch_sub(1U);
  }
}

RegistrationRecord& HeldHandles::addRegistration(std::unique_ptr<RegistrationRecord> record)
{
  RegistrationRecord* held = record.release();
  registrations_.pushBack(held);
  counts().registrations.fetch_add(1U);
  return *held;
}

void HeldHandles::removeRegistration(RegistrationRecord* record)
{
  if (registrations_.remove(record))
  {
    counts().registrations.fetch_sub(1U);
    delete record;  // NOLINT(cppcoreguidelines-owning-memory): the list owned it
  }
}

void HeldHandles::rememberKept(ObjectRecord* record)
{
  const std::scoped_lock lock(keptMutex_);
  kept_.insert(record);
  record->markKept();
}

void HeldHandles::forgetKept(ObjectRecord* record)
{
  // The flag is set on the runner, the only thread that forgets a record holding its object, so it reads true here
  // for every record in the set; the others, most records, take no lock.
  if (!record->isKept())
  {
    return;
  }
  const std::scoped_lock lock(keptMutex_);
  kept_.erase(record);
}

void HeldHandles::retireOffRunner(ObjectRecord* record)
{
  const std::scoped_lock lock(keptMutex_);
  kept_.erase(record);
  retired_.push_back(record);
}

void HeldHandles::freeRetired()
{
  std::vector<ObjectRecord*> retired;
  {
    const std::scoped_lock lock(keptMutex_);
    retired.swap(retired_);
  }
  for (ObjectRecord* record: retired)
  {
    delete record;  // NOLINT(cppcoreguidelines-owning-memory): the runner, where the proxy is destroyed
  }
}

void HeldHandles::sweepCalls(sen::TimeStamp now)
{
  // The entries present when the sweep starts; one made inside a completion joins the end and waits for the next
  // sweep. A completion takes out only its own entry, so the next one is read before it runs.
  CallRecord* const last = pending_.back();
  CallRecord* next = pending_.front();
  while (next != nullptr)
  {
    CallRecord* entry = next;
    next = entry == last ? nullptr : IntrusiveList<CallRecord>::next(entry);
    if (!entry->isPending())
    {
      continue;
    }
    if (entry->hasRecorded())
    {
      removePendingCall(entry);
      std::ignore = entry->deliverRecorded();
      continue;
    }
    if (entry->isWithheld())
    {
      removePendingCall(entry);
      entry->retire();
      continue;
    }
    entry->startTimeoutAt(now);
    if (entry->expiredAt(now))
    {
      removePendingCall(entry);
      Completion completion;
      completion.outcome = SEN_CALL_DEADLINE;
      completion.message = "the call's deadline passed before its answer";
      entry->complete(completion);
    }
  }
}

void HeldHandles::releaseCalls() noexcept
{
  // Taken out whole before any completion runs, so one finds the table empty.
  std::vector<CallRecord*> entries;
  entries.reserve(pending_.size());
  while (CallRecord* entry = pending_.popFront())
  {
    entries.push_back(entry);
  }
  counts().pendingCalls.fetch_sub(entries.size());
  for (CallRecord* entry: entries)
  {
    if (!entry->isPending())
    {
      continue;
    }
    if (entry->isWithheld())
    {
      entry->retire();
      continue;
    }
    Completion completion;
    completion.outcome = SEN_CALL_CALLER_STOPPED;
    completion.message = callerStopped_;
    entry->complete(completion);
  }
}

void HeldHandles::releaseRegistrations() noexcept
{
  // Released here, then left to the binding as detached handles: a handle held past this point is released from any
  // thread, once, and the record is kept until then.
  counts().registrations.fetch_sub(registrations_.size());
  while (RegistrationRecord* record = registrations_.popFront())
  {
    record->release();
    record->markDetached();
  }
}

void HeldHandles::detachKept() noexcept
{
  freeRetired();
  std::vector<ObjectRecord*> kept;
  {
    // Each record held while it is detached, so a release on another thread cannot free it under the detach.
    const std::scoped_lock lock(keptMutex_);
    kept.reserve(kept_.size());
    for (ObjectRecord* record: kept_)
    {
      if (record->tryHold())
      {
        kept.push_back(record);
      }
    }
    kept_.clear();
  }
  for (ObjectRecord* record: kept)
  {
    record->detach();
    record->dropOwner();
  }
}

SourceRecord& HeldHandles::addSource(std::unique_ptr<SourceRecord> record)
{
  sources_.push_back(std::move(record));
  return *sources_.back();
}

SubscriptionRecord& HeldHandles::addSubscription(std::unique_ptr<SubscriptionRecord> record)
{
  subscriptions_.push_back(std::move(record));
  liveSubscriptions_.pushBack(subscriptions_.back().get());
  return *subscriptions_.back();
}

void HeldHandles::releaseSubscription(SubscriptionRecord& record)
{
  liveSubscriptions_.remove(&record);
  record.release();
}

uint64_t HeldHandles::mappedBytes() const noexcept
{
  uint64_t bytes = 0U;
  for (const auto& subscription: subscriptions_)
  {
    bytes += subscription->mappedBytes();
  }
  return bytes;
}

void HeldHandles::advanceStores()
{
  for (SubscriptionRecord* subscription = liveSubscriptions_.front(); subscription != nullptr;
       subscription = IntrusiveList<SubscriptionRecord>::next(subscription))
  {
    subscription->advance();
  }
}

void HeldHandles::releaseStores() noexcept
{
  while (SubscriptionRecord* subscription = liveSubscriptions_.front())
  {
    try
    {
      releaseSubscription(*subscription);
    }
    catch (const std::exception& err)
    {
      spdlog::error("{} could not release a subscription: {}", label_, err.what());
    }
  }
  for (auto& source: sources_)
  {
    source->release();
  }
}

}  // namespace sen::c::impl
