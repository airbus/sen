// === proxy_manager.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "proxy_manager.h"

#include "local_participant.h"
#include "remote_participant.h"  // NOLINT(misc-include-cleaner)

// sen
#include "sen/core/base/class_helpers.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/core/obj/detail/proxy_object.h"
#include "sen/core/obj/detail/remote_object.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_provider.h"

// std
#include <cstddef>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace sen::kernel::impl
{

namespace
{

using ProxyPtr = std::shared_ptr<::sen::impl::ProxyObject>;

class ProxyMaker final
{
  SEN_NOCOPY_NOMOVE(ProxyMaker)

public:
  explicit ProxyMaker(::sen::impl::WorkQueue* queue, const std::string& localPrefix, ObjectOwnerId ownerId)
    : queue_(queue), localPrefix_(localPrefix), ownerId_(ownerId)
  {
  }

  ~ProxyMaker() = default;

public:
  [[nodiscard]] ProxyPtr operator()(const ObjectInstanceDiscovery& instanceDiscovery) const
  {
    if (auto* local = instanceDiscovery.instance->asNativeObject())
    {
      auto proxy = instanceDiscovery.instance->getClass()->createLocalProxy(local, localPrefix_);
      proxy->drainInputs();

      return {proxy};
    }
    throw std::logic_error("remote object instance received by a proxy manager");
  }

  [[nodiscard]] ProxyPtr operator()(const RemoteObjectDiscovery& remoteDiscovery) const
  {
    return remoteDiscovery.proxyMaker(queue_, localPrefix_, ownerId_);
  }

private:
  ::sen::impl::WorkQueue* queue_;
  const std::string& localPrefix_;
  ObjectOwnerId ownerId_;
};

}  // namespace

ProxyManager::ProxyManager(LocalParticipant& owner,
                           std::shared_ptr<Interest> interest,
                           ::sen::impl::WorkQueue& workQueue,
                           std::string proxiesPrefix)
  : owner_(owner), interest_(std::move(interest)), workQueue_(workQueue), proxiesPrefix_(std::move(proxiesPrefix))
{
}

ProxyManager::~ProxyManager()
{
  Lock listenersLock(listenersMutex_);

  recentlyDeletedObjects_.clear();
  recentlyAddedObjects_.clear();
  presentObjects_.clear();
  presentProxiesList_.clear();
  additionsToDelete_.clear();
}

std::shared_ptr<::sen::impl::ProxyObject> ProxyManager::getOrCreateProxy(const ObjectId id,
                                                                         const ObjectAddition& discovery) const
{
  if (auto existing = owner_.lookUpProxyByObjectId(id))
  {
    auto* remote = existing->asRemoteObject();
    if (remote == nullptr)
    {
      return existing;
    }

    // a proxy whose connection is gone is not given out again
    if (auto participant = remote->getParticipant().lock())
    {
      participant->finishObjectResolution(id);

      // show the values that it has just received
      const std::lock_guard lock(*existing);
      existing->drainInputs();
      return existing;
    }
  }

  ProxyMaker maker(&workQueue_, proxiesPrefix_, owner_.getId());
  auto proxy = std::visit(maker, discovery);
  owner_.registerProxy(id, proxy);
  return proxy;
}

void ProxyManager::notifyChangesToLocalListeners()
{
  Lock listenersLock(listenersMutex_);

  // Destroyed a cycle late on purpose: the work queue drains after this call, so anything already
  // queued for these proxies would otherwise run against a dead object.
  deleteOldProxies();

  // drainInputs the buffers of the remote objects owned by this view
  for (const auto& [first, second]: presentProxiesList_)
  {
    const std::lock_guard lock(*second);
    if (auto* remote = second->asRemoteObject(); remote != nullptr)
    {
      remote->drainInputsIfNeeded();
    }
    else
    {
      second->drainInputs();
    }
  }

  processPendingActions();
}

void ProxyManager::deleteOldProxies()
{
  if (additionsToDelete_.empty())
  {
    return;
  }
  recentlyAddedObjects_.clear();

  for (auto& entry: additionsToDelete_)
  {
    // taken out one by one, as an object that went twice is in the list twice
    const auto addition = std::move(entry);

    // An answer finds its call through the proxy. While somebody keeps the proxy it can still come.
    const auto* discovery = std::get_if<ObjectInstanceDiscovery>(&addition);
    if (discovery == nullptr || discovery->instance.use_count() != 1)
    {
      continue;
    }
    auto* proxy = discovery->instance->asProxyObject();
    if (auto* remote = proxy != nullptr ? proxy->asRemoteObject() : nullptr; remote != nullptr)
    {
      remote->endPendingCalls("object no longer shown");
    }
  }
  additionsToDelete_.clear();
}

void ProxyManager::processPendingActions()
{
  std::vector<Action> actions;
  actions.resize(pendingActions_.size_approx());

  if (actions.empty())
  {
    return;
  }

  recentlyAddedObjects_.clear();
  recentlyAddedObjects_.reserve(actions.size());

  recentlyDeletedObjects_.clear();
  recentlyDeletedObjects_.reserve(actions.size());

  const auto count = pendingActions_.try_dequeue_bulk(actions.begin(), actions.size());

  // the objects this drain has removed and not yet told of
  std::unordered_set<ObjectId> removedHere;

  for (std::size_t i = 0U; i < count; ++i)
  {
    std::visit(
      Overloaded {
        [this, &removedHere](const ObjectAddition& addition)
        {
          // do not add repeated objects
          if (const auto id = getObjectId(addition); presentProxiesList_.find(id) == presentProxiesList_.end())
          {
            // an object removed in this drain and added again: listeners hear of the removal first
            if (removedHere.count(id) != 0U)
            {
              notifyGathered();
              removedHere.clear();
            }

            // create and store the proxy
            if (auto proxy = getOrCreateProxy(id, addition); proxy != nullptr)
            {
              auto [proxyItr, done] = presentProxiesList_.try_emplace(id, std::move(proxy));

              ObjectAddition discovery {ObjectInstanceDiscovery {
                proxyItr->second->shared_from_this(), id, interest_->getId(), getObjectOwnerId(addition)}};

              // add it to presentObjects_
              presentObjects_.try_emplace(id, discovery);

              // mark it as recently added for later notification
              recentlyAddedObjects_.push_back(discovery);
            }
          }
        },
        [this, &removedHere](const ObjectRemoval& removal)
        {
          // only its owner removes an object
          if (const auto presentObjectsItr = presentObjects_.find(removal.objectid);
              presentObjectsItr != presentObjects_.end() &&
              getObjectOwnerId(presentObjectsItr->second) == removal.ownerId)
          {
            presentProxiesList_.erase(removal.objectid);
            additionsToDelete_.push_back(presentObjectsItr->second);
            presentObjects_.erase(presentObjectsItr);

            // add it to recentlyDeleted for later notification
            recentlyDeletedObjects_.push_back(removal);
            removedHere.insert(removal.objectid);
          }
        },
      },
      actions[i]);
  }

  notifyGathered();
}

void ProxyManager::notifyGathered()
{
  // notify additions
  if (!recentlyAddedObjects_.empty())
  {
    notifyObjectsAdded(recentlyAddedObjects_);
    recentlyAddedObjects_.clear();
  }

  // notify removals
  if (!recentlyDeletedObjects_.empty())
  {
    notifyObjectsRemoved(recentlyDeletedObjects_);
    recentlyDeletedObjects_.clear();
  }
}

void ProxyManager::onObjectsAdded(const ObjectAdditionList& additions)
{
  for (const auto& addition: additions)
  {
    pendingActions_.enqueue(addition);
  }
}

void ProxyManager::onObjectsRemoved(const ObjectRemovalList& removals)
{
  for (const auto& removal: removals)
  {
    pendingActions_.enqueue(removal);
  }
}

void ProxyManager::notifyAddedOnExistingObjects(ObjectProviderListener* listener)
{
  if (!presentObjects_.empty())
  {
    std::vector<ObjectAddition> additions;
    additions.reserve(presentObjects_.size());

    for (const auto& [first, second]: presentObjects_)
    {
      additions.push_back(second);
    }

    callOnObjectsAdded(listener, additions);
  }
}

void ProxyManager::notifyRemovedOnExistingObjects(ObjectProviderListener* listener)
{
  if (!presentObjects_.empty())
  {
    std::vector<ObjectRemoval> removals;
    removals.reserve(presentObjects_.size());

    for (const auto& [first, second]: presentObjects_)
    {
      removals.push_back(makeRemoval(second));
    }

    callOnObjectsRemoved(listener, removals);
  }
}

}  // namespace sen::kernel::impl
