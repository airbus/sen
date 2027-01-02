// === object_provider.cpp =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/obj/object_provider.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/obj/detail/proxy_object.h"

// xenium
#include <xenium/harris_michael_list_based_set.hpp>
#include <xenium/policy.hpp>
#include <xenium/reclamation/generic_epoch_based.hpp>

// std
#include <algorithm>
#include <functional>
#include <memory>
#include <tuple>
#include <vector>

namespace sen
{

//--------------------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------------------

namespace
{

class ListenerWalk;

/// The walk that this thread is in, if any. A callback can begin another one inside it.
thread_local ListenerWalk* innermostWalk = nullptr;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

/// A walk of this thread over the listeners of a provider, to tell them of a change. A listener that a callback adds
/// meanwhile hears of all the present objects at once. The walk must not tell it of the change once more.
class ListenerWalk final
{
public:
  SEN_NOCOPY_NOMOVE(ListenerWalk)

public:
  explicit ListenerWalk(const ObjectProvider* provider) noexcept: provider_(provider), outer_(innermostWalk)
  {
    innermostWalk = this;
  }

  ~ListenerWalk() { innermostWalk = outer_; }

public:
  [[nodiscard]] bool isUpToDate(const ObjectProviderListener* listener) const noexcept
  {
    return std::find(upToDate_.begin(), upToDate_.end(), listener) != upToDate_.end();
  }

  /// Marks a listener that hears of all the present objects of the provider.
  static void setUpToDate(const ObjectProvider* provider, const ObjectProviderListener* listener)
  {
    for (auto* walk = innermostWalk; walk != nullptr; walk = walk->outer_)
    {
      if (walk->provider_ == provider)
      {
        walk->upToDate_.push_back(listener);
      }
    }
  }

private:
  const ObjectProvider* provider_;
  ListenerWalk* outer_;
  std::vector<const ObjectProviderListener*> upToDate_;
};

}  // namespace

//--------------------------------------------------------------------------------------------------------------
// ObjectProviderListener
//--------------------------------------------------------------------------------------------------------------

/// Lock-free Harris-Michael list using epoch-based reclamation.
/// Inherits directly from xenium to eliminate wrapper boilerplate within the Pimpl idiom.
struct ObjectProviderListener::ConcurrentProviderList
  : xenium::harris_michael_list_based_set<ObjectProvider*,
                                          xenium::policy::reclaimer<xenium::reclamation::epoch_based<>>,
                                          xenium::policy::compare<std::less<ObjectProvider*>>>
{
};

ObjectProviderListener::ObjectProviderListener(): providers_(std::make_unique<ConcurrentProviderList>()) {}

ObjectProviderListener::ObjectProviderListener(ObjectProviderListener&& other) noexcept = default;

ObjectProviderListener& ObjectProviderListener::operator=(ObjectProviderListener&& other) noexcept = default;

ObjectProviderListener::~ObjectProviderListener()
{
  // guard against moved-from state where unique_ptr ownership was transferred
  if (!providers_)
  {
    return;
  }

  // Explicit copy before notifying, as the vector version did: listenerDeleted() erases from
  // this very container, so iterating it live walks a set the callback is mutating.
  const std::vector<ObjectProvider*> providers(providers_->begin(), providers_->end());
  for (auto* provider: providers)
  {
    if (provider != nullptr)
    {
      provider->listenerDeleted(this);
    }
  }
}

void ObjectProviderListener::addProvider(ObjectProvider* provider) { providers_->emplace(provider); }

void ObjectProviderListener::removeProvider(ObjectProvider* provider) { providers_->erase(provider); }

kernel::impl::RemoteParticipant* ObjectProviderListener::isRemoteParticipant() noexcept { return nullptr; }

kernel::impl::LocalParticipant* ObjectProviderListener::isLocalParticipant() noexcept { return nullptr; }

//--------------------------------------------------------------------------------------------------------------
// ObjectProvider
//--------------------------------------------------------------------------------------------------------------

/// Lock-free Harris-Michael list using epoch-based reclamation.
/// Inherits directly from xenium to eliminate wrapper boilerplate within the Pimpl idiom.
struct ObjectProvider::ConcurrentListenerList
  : xenium::harris_michael_list_based_set<ObjectProviderListener*,
                                          xenium::policy::reclaimer<xenium::reclamation::epoch_based<>>,
                                          xenium::policy::compare<std::less<ObjectProviderListener*>>>
{
};

ObjectProvider::ObjectProvider(): listeners_(std::make_unique<ConcurrentListenerList>()) {}

ObjectProvider::~ObjectProvider()
{
  // Explicit copy, as above: removeProvider() erases from this container.
  const std::vector<ObjectProviderListener*> listeners(listeners_->begin(), listeners_->end());
  for (auto* listener: listeners)
  {
    if (listener != nullptr)
    {
      listener->removeProvider(this);
    }
  }
}

void ObjectProvider::forEachListener(const std::function<void(ObjectProviderListener*)>& callback) const
{
  // Walked live, as the notify paths are. A copy would be a second pass over a container that does
  // not promise one, and would go on to call a listener the callback had already removed.
  // The null check is not in the notify paths: this one hands the pointer to a subclass.
  for (auto* listener: *listeners_)
  {
    if (listener != nullptr)
    {
      callback(listener);
    }
  }
}

void ObjectProvider::notifyRemovedOnExistingObjectsForAllListeners()
{
  // Explicit copy, as above.
  const std::vector<ObjectProviderListener*> listeners(listeners_->begin(), listeners_->end());
  for (auto* listener: listeners)
  {
    notifyRemovedOnExistingObjects(listener);
  }
}

void ObjectProvider::replaceListener(ObjectProviderListener* oldListener, ObjectProviderListener* newListener)
{
  if (listeners_->erase(oldListener))
  {
    listeners_->emplace(newListener);
  }
  // NOTE: the links to the providers in the listeners are NOT updated in this method (the old listener cannot be
  // modified after moving it in the Subscription move constructor)
}

bool ObjectProvider::hasListener(ObjectProviderListener* listener) const noexcept
{
  return listeners_->contains(listener);
}

bool ObjectProvider::hasListeners() const noexcept { return listeners_->begin() != listeners_->end(); }

void ObjectProvider::addListener(ObjectProviderListener* listener, bool notifyAboutExistingObjects)
{
  if (listeners_->emplace(listener))
  {
    listener->addProvider(this);

    if (notifyAboutExistingObjects)
    {
      ListenerWalk::setUpToDate(this, listener);
      notifyAddedOnExistingObjects(listener);
    }

    listenerAdded(listener, notifyAboutExistingObjects);
  }
}

void ObjectProvider::removeListener(ObjectProviderListener* listener, bool notifyAboutExistingObjects)
{
  if (listeners_->erase(listener))
  {
    listener->removeProvider(this);

    if (notifyAboutExistingObjects)
    {
      notifyRemovedOnExistingObjects(listener);
    }

    listenerRemoved(listener, notifyAboutExistingObjects);
  }
}

void ObjectProvider::listenerDeleted(ObjectProviderListener* listener) { listeners_->erase(listener); }

void ObjectProvider::notifyObjectsAdded(const ObjectAdditionList& additions)
{
  const ListenerWalk walk(this);
  for (auto* listener: *listeners_)
  {
    if (!walk.isUpToDate(listener))
    {
      callOnObjectsAdded(listener, additions);
    }
  }
}

void ObjectProvider::notifyObjectsRemoved(const ObjectRemovalList& removals)
{
  const ListenerWalk walk(this);
  for (auto* listener: *listeners_)
  {
    if (!walk.isUpToDate(listener))
    {
      callOnObjectsRemoved(listener, removals);
    }
  }
}

void ObjectProvider::listenerAdded(ObjectProviderListener* listener, bool notifyAboutExistingObjects)
{
  std::ignore = listener;
  std::ignore = notifyAboutExistingObjects;
}

void ObjectProvider::listenerRemoved(ObjectProviderListener* listener, bool notifyAboutExistingObjects)  // NOSONAR
{
  std::ignore = listener;
  std::ignore = notifyAboutExistingObjects;
}

void ObjectProvider::callOnObjectsAdded(ObjectProviderListener* listener, const ObjectAdditionList& additions) const
{
  listener->onObjectsAdded(additions);
}

void ObjectProvider::callOnObjectsRemoved(ObjectProviderListener* listener, const ObjectRemovalList& removals) const
{
  listener->onObjectsRemoved(removals);
}

}  // namespace sen
