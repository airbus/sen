// === native_object_proxy.cpp =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/obj/detail/native_object_proxy.h"

// sen
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/detail/types_fwd.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/detail/event_buffer.h"
#include "sen/core/obj/detail/proxy_object.h"
#include "sen/core/obj/native_object.h"
#include "sen/core/obj/object.h"

// spdlog
#include <spdlog/spdlog.h>

// std
#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace sen::impl
{

NativeObjectProxy::NativeObjectProxy(NativeObject* owner, std::string_view localPrefix)
  : owner_(owner)
  , guard_(owner_->shared_from_this())
  , localName_(senImplComputeLocalName(owner->getName(), localPrefix))
{
}

bool NativeObjectProxy::isRemote() const noexcept { return false; }

ObjectId NativeObjectProxy::getId() const noexcept { return owner_->getId(); }

const std::string& NativeObjectProxy::getName() const noexcept { return owner_->getName(); }

ConstTypeHandle<ClassType> NativeObjectProxy::getClass() const noexcept { return owner_->getClass(); }

const ProxyObject* NativeObjectProxy::asProxyObject() const noexcept { return this; }

ProxyObject* NativeObjectProxy::asProxyObject() noexcept { return this; }

RemoteObject* NativeObjectProxy::asRemoteObject() noexcept { return nullptr; }

const RemoteObject* NativeObjectProxy::asRemoteObject() const noexcept { return nullptr; }

ConnectionGuard NativeObjectProxy::onEventUntyped(const Event* ev, EventCallback<VarList>&& callback)
{
  /// For regular events, we rely on the owner.
  return owner_->onEventUntyped(ev, std::move(callback));
}

// NOLINTNEXTLINE
void NativeObjectProxy::invokeUntyped(const Method* method, const VarList& args, MethodCallback<Var>&& onDone)
{
  owner_->invokeUntyped(method, args, std::move(onDone));
}

ConnectionGuard NativeObjectProxy::onPropertyChangedUntyped(const Property* prop, EventCallback<VarList>&& callback)
{
  std::scoped_lock<std::recursive_mutex> lock(propertyCallbacksMutex_);

  if (!propertyCallbacks_)
  {
    propertyCallbacks_ = std::make_unique<PropertyCallbackMap>();
  }

  if (auto callbackLock = callback.lock(); callbackLock.isValid())
  {
    const auto connId = senImplMakeConnectionId();
    const auto memberHash = prop->getId();

    auto [itr, done] = propertyCallbacks_->try_emplace(memberHash, PropertyData {{}, prop->getTransportMode()});
    itr->second.list.push_back({connId.get(), std::make_shared<EventCallback<VarList>>(std::move(callback))});

    return senImplMakeConnectionGuard(connId, memberHash, false);
  }

  return senImplMakeConnectionGuard(0, 0, false);
}

void NativeObjectProxy::invokeAllPropertyCallbacks() { owner_->invokeAllPropertyCallbacks(); }

const std::string& NativeObjectProxy::getLocalName() const noexcept { return localName_; }

TimeStamp NativeObjectProxy::getLastCommitTime() const noexcept { return lastCommitTime_; }

ConnId NativeObjectProxy::senImplMakeConnectionId() const noexcept { return owner_->senImplMakeConnectionId(); }

Var NativeObjectProxy::getPropertyUntyped(const Property* prop) const { return senImplGetPropertyImpl(prop->getId()); }

void NativeObjectProxy::senImplEventEmitted(MemberHash id, std::function<VarList()>&& argsGetter, const EventInfo& info)
{
  std::scoped_lock<std::recursive_mutex> lock(propertyCallbacksMutex_);

  if (!propertyCallbacks_)
  {
    return;
  }

  auto itr = propertyCallbacks_->find(id);
  if (itr != propertyCallbacks_->end())
  {
    const auto& propertyData = itr->second;

    if (!propertyData.list.empty())
    {
      const auto args = argsGetter();
      const auto us = weak_from_this().lock();
      for (const auto& elem: propertyData.list)
      {
        if (auto callbackLock = elem.callback->lock(); callbackLock.isValid())
        {
          // Capture the shared_ptr by value: the entry may be erased before the workQueue
          // drains, and Callback::invoke is a no-op on an invalidated CallbackData. The proxy is held too:
          // the callback reads it, and its last holder can let go before the workQueue drains.
          callbackLock.pushAnswer([us, args, info, callback = elem.callback]() { callback->invoke(info, args); },
                                  impl::cannotBeDropped(propertyData.transportMode));
        }
      }
    }
  }
}

void NativeObjectProxy::removeTypedConnectionOnOwner(ConnId connId) { owner_->senImplRemoveTypedConnection(connId); }

void NativeObjectProxy::senImplRemoveUntypedConnection(ConnId id, MemberHash memberHash)
{
  std::scoped_lock<std::recursive_mutex> lock(propertyCallbacksMutex_);

  if (propertyCallbacks_)
  {
    auto itr = propertyCallbacks_->find(memberHash.get());
    if (itr != propertyCallbacks_->end())
    {
      auto& callbackList = itr->second.list;

      // Invalidate before erasing so already-queued Callback::invoke calls become no-ops
      // instead of running user lambdas with dangling captures. Not after remove_if: the
      // elements it leaves past the new end are moved-from, not the removed ones.
      const auto matches = [&](const auto& elem) -> bool { return elem.id == id.get(); };
      for (auto& elem: callbackList)
      {
        if (matches(elem))
        {
          elem.callback->lock().invalidate();
        }
      }
      callbackList.erase(std::remove_if(callbackList.begin(), callbackList.end(), matches), callbackList.end());

      // delete the entry for this member if empty
      if (callbackList.empty())
      {
        propertyCallbacks_->erase(itr);
      }

      // delete the callbacks container if empty
      if (propertyCallbacks_->empty())
      {
        propertyCallbacks_ = {};
      }
    }
  }

  owner_->senImplRemoveUntypedConnection(id, memberHash);
}

void NativeObjectProxy::drainInputs()
{
  {  // ensure that the properties of the owner are currenlty not modified
    auto readLock = owner_->createReaderLock();

    // The stamp belongs to the values, so it is read beside them under one lock. Read on its own,
    // a commit in between would pair the new values with the previous stamp until the next drain.
    // Going through getLastCommitTime() would re-lock dataAccessMutex_ on this thread.
    lastCommitTime_ = owner_->lastCommitTime_;

    // No commit has changed a value since the last drain.
    if (owner_->commitsWithChanges_ == drainedCommitsWithChanges_)
    {
      return;
    }
    changedLevels_ = owner_->getClassLevelsChangedSince(drainedCommitsWithChanges_);
    drainedCommitsWithChanges_ = owner_->commitsWithChanges_;
    drainInputsImpl(lastCommitTime_);
  }
}

void NativeObjectProxy::sendWork(std::function<void()>&& work, bool forcePush) const
{
  // The owner refuses a value with an exception on its own thread. It is logged here with the owner's name.
  owner_->addWorkToQueue(
    [owner = owner_, work = std::move(work)]()
    {
      try
      {
        work();
      }
      catch (const std::runtime_error& err)
      {
        spdlog::warn("object {} refused a value set by another component: {}", owner->getName(), err.what());
      }
    },
    forcePush);
}

}  // namespace sen::impl
