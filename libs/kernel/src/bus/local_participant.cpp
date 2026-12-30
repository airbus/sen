// === local_participant.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "local_participant.h"

// implementation
#include "bus_protocol.stl.h"
#include "kernel_impl.h"
#include "runner.h"

// bus
#include "bus/participant.h"
#include "bus/proxy_manager.h"
#include "bus/remote_participant.h"
#include "bus/util.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/class_helpers.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/obj/detail/event_buffer.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_provider.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"

// spdlog
#include <spdlog/logger.h>

// std
#include <cstddef>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace sen::kernel::impl
{

namespace
{

/// Number of drains between expired proxy cleanups
constexpr std::size_t proxyCleanupPeriod = 64U;

}  // namespace

LocalParticipant::LocalParticipant(ObjectOwnerId id,
                                   const BusAddress& busAddress,
                                   std::shared_ptr<impl::Session> session,
                                   impl::Runner* owner,
                                   ::sen::impl::WorkQueue& workQueue)
  : ObjectSource(id)
  , owner_(owner)
  , session_(std::move(session))
  , bus_(session_->getOrOpenBus(busAddress.busName).get())
  , id_(id)
  , remoteInterestsManager_(id_, this)
  , workQueue_(workQueue)
  , logger_(KernelImpl::getKernelLogger())
  , targetNewObjects_ {&localObjects_.newObjects}
{
  debugName_ = owner_->getComponentContext().info.name;
  debugName_.append(".");
  debugName_.append(getBusAddress().sessionName);
  debugName_.append(".");
  debugName_.append(getBusAddress().busName);

  logger_->debug("LP {}: created with id {}", debugName_, getId().get());
}

void LocalParticipant::markTornDown()
{
  Bus* bus = nullptr;
  std::shared_ptr<Session> session;
  {
    std::lock_guard<std::recursive_mutex> lock(teardownMutex_);
    if (tornDown_)
    {
      return;
    }
    tornDown_ = true;

    // Publish the torn-down state and invalidate the lifetime-sensitive pointers atomically with
    // respect to add(), remove(), and the bus accessors. Keep the session alive until disconnect()
    // has completed because Bus stores its Session as a non-owning pointer.
    bus = bus_;
    bus_ = nullptr;
    owner_ = nullptr;
    session = std::move(session_);
  }

  if (bus != nullptr)
  {
    SEN_ASSERT(session != nullptr);
    bus->disconnect(this);
  }
}

LocalParticipant::~LocalParticipant()
{
  SEN_DEBUG_ASSERT(!hasActiveListeners() &&
                   "All subscription instances must be destroyed before its component's runner is stopped.");

  if (owner_ != nullptr)
  {
    owner_->localParticipantDeleted(this);
  }

  markTornDown();
}

BusId LocalParticipant::getBusId() const noexcept
{
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  return bus_ != nullptr ? bus_->getId() : BusId {};
}

BusAddress LocalParticipant::getBusAddress() const noexcept
{
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  return bus_ != nullptr ? bus_->getAddress() : BusAddress {};
}

bool LocalParticipant::add(const Span<std::shared_ptr<NativeObject>>& instances)
{
  // Session lock first: the dispatcher's control-message chain takes these two in that order,
  // and taking them the other way round here can wedge against it. The copy keeps the session
  // alive while we wait for it, as markTornDown() does.
  std::shared_ptr<Session> session;
  {
    std::lock_guard<std::recursive_mutex> earlyTeardownLock(teardownMutex_);
    if (tornDown_)
    {
      return false;
    }
    session = session_;
  }

  Session::PublicLock sessionLock(*session);

  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return false;
  }

  bool result = true;

  // A refused instance must not reach the runner: it would be registered, updated and committed
  // every cycle while this participant has no record of it and the caller has been told the add
  // failed.
  std::vector<std::shared_ptr<NativeObject>> accepted;
  accepted.reserve(instances.size());

  targetNewObjects_->reserve(targetNewObjects_->size() + instances.size());
  for (const auto& instance: instances)
  {
    const auto id = instance->getId();

    instance->setLocalPrefix(objectsNamePrefix_);
    const auto& localName = instance->getLocalName();
    if (localObjectNames_.count(localName) != 0 || bus_->isObjectNameUsedLocally(instance->getName()).has_value())
    {
      result = false;

      getLogger().error("Repeated object name '{}'. Sen doesn't allow name repetitions on the same bus.",
                        instance->getLocalName());

      // undo the changes to the object
      instance->setLocalPrefix({});
    }
    else if (const auto* holder = idUsedByAnotherObject(*instance); holder != nullptr)
    {
      result = false;

      getLogger().error(
        "Repeated object id: '{}' has the id of '{}'. Sen doesn't allow id repetitions on the "
        "same bus; an object created again gets a new id.",
        instance->getLocalName(),
        holder->getLocalName());

      // undo the changes to the object
      instance->setLocalPrefix({});
    }
    else
    {
      // store the object in the toAdd list, remove it from the toRemove list (if present)
      localObjectNames_.insert(localName);
      localObjectIds_.emplace(id, instance.get());
      targetNewObjects_->try_emplace(id, instance);
      localObjects_.deletedObjects.erase(id);
      accepted.push_back(instance);
    }
  }

  // this will call commit() on all the accepted instances
  owner_->registerObjects(id_, accepted);

  return result;
}

[[nodiscard]] std::optional<TimeStamp> LocalParticipant::objectNameUsed(std::string_view name) const
{
  std::string localName = objectsNamePrefix_;
  localName.append(".").append(name);

  if (localObjectNames_.count(localName) != 0)
  {
    const auto findRegistrationTime = [name](const auto& objects) -> std::optional<TimeStamp>
    {
      for (const auto& [id, object]: objects)
      {
        std::ignore = id;
        if (object->getName() == name)
        {
          return object->asNativeObject()->getRegistrationTime();
        }
      }

      return std::nullopt;
    };

    if (auto registrationTime = findRegistrationTime(localObjects_.currentObjects); registrationTime.has_value())
    {
      return registrationTime;
    }
    if (auto registrationTime = findRegistrationTime(localObjects_.newObjects); registrationTime.has_value())
    {
      return registrationTime;
    }

    return findRegistrationTime(tempNewObjects_);
  }
  return std::nullopt;
}

const Object* LocalParticipant::objectIdUsed(ObjectId id) const
{
  const auto itr = localObjectIds_.find(id);
  return itr != localObjectIds_.end() ? itr->second : nullptr;
}

const Object* LocalParticipant::idUsedByAnotherObject(const Object& instance) const
{
  if (const auto* holder = bus_->isObjectIdUsedLocally(instance.getId()); holder != nullptr && holder != &instance)
  {
    return holder;
  }

  // a removed object keeps its id until the next flush
  const auto current = localObjects_.currentObjects.find(instance.getId());
  return current != localObjects_.currentObjects.end() && current->second.get() != &instance ? current->second.get()
                                                                                             : nullptr;
}

void LocalParticipant::remove(const Span<std::shared_ptr<NativeObject>>& instances)
{
  // Session lock first: the dispatcher's control-message chain takes these two in that order,
  // and taking them the other way round here can wedge against it. The copy keeps the session
  // alive while we wait for it, as markTornDown() does.
  std::shared_ptr<Session> session;
  {
    std::lock_guard<std::recursive_mutex> earlyTeardownLock(teardownMutex_);
    if (tornDown_)
    {
      return;
    }
    session = session_;
  }

  Session::PublicLock sessionLock(*session);

  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  for (const auto& instance: instances)
  {
    // an object refused for its id must not remove the one holding it
    if (const auto* holder = objectIdUsed(instance->getId()); holder != nullptr && holder != instance.get())
    {
      continue;
    }

    // add() inside a listener callback lands the object in tempNewObjects_, so erasing only from
    // newObjects would leave it queued as new. Erased here and not inside removeSingleObject: the
    // other caller of that is handleRejectedPublications, which runs on a MessageDispatcher worker
    // (Session::remoteMessageReceived enqueues the work), and tempNewObjects_ is the map the
    // component thread is redirected into while it evaluates.
    tempNewObjects_.erase(instance->getId());
    removeSingleObject(instance.get());
  }

  // Every instance, not a filtered subset. A participant-side record of what it handed the runner
  // would hold intents rather than facts, because the runner can refuse a registration and has no
  // way to say so. The cost of forwarding everything is that a removal addressed to a participant
  // that never held the object still reaches the runner, which is pre-existing.
  owner_->unregisterObjects(id_, instances);
}

void LocalParticipant::removeSingleObject(Object* instance)
{

  // store the object in the toRemove list, remove it from the toAdd list (if present)
  const auto id = instance->getId();

  localObjects_.newObjects.erase(id);

  if (localObjects_.currentObjects.find(id) != localObjects_.currentObjects.end())
  {
    localObjects_.deletedObjects.insert(id);
  }

  localObjectNames_.erase(instance->getLocalName());
  localObjectIds_.erase(id);
}

std::shared_ptr<sen::impl::ProxyObject> LocalParticipant::lookUpProxyByObjectId(ObjectId id) const
{
  if (const auto itr = objectIdToProxy_.find(id); itr != objectIdToProxy_.end())
  {
    if (auto proxy = itr->second.lock())
    {
      return proxy;
    }

    objectIdToProxy_.erase(itr);
  }

  return nullptr;
}

void LocalParticipant::registerProxy(const ObjectId id, std::shared_ptr<sen::impl::ProxyObject> proxy)
{
  if (proxy)
  {
    objectIdToProxy_.insert_or_assign(id, std::move(proxy));
  }
}

void LocalParticipant::cleanupExpiredProxies()
{
  for (auto itr = objectIdToProxy_.begin(); itr != objectIdToProxy_.end();)
  {
    if (itr->second.expired())
    {
      itr = objectIdToProxy_.erase(itr);
      continue;
    }

    ++itr;
  }
}

bool LocalParticipant::handleRejectedPublications(const PublicationRejection& rejections, RemoteParticipant* whom)
{

  std::vector<Object*> objectsToRemove;
  std::vector<Object*> objectsToIgnore;
  objectsToRemove.reserve(rejections.rejections.size());
  objectsToIgnore.reserve(rejections.rejections.size());

  for (const auto& rejection: rejections.rejections)
  {

    if (auto itr = localObjects_.currentObjects.find(rejection.objectId); itr != localObjects_.currentObjects.end())
    {
      std::visit(
        sen::Overloaded {
          [&](const RepeatedName& reason)
          {
            if (itr->second->asNativeObject()->getRegistrationTime() >= reason.myObjectRegistrationTime)
            {
              objectsToRemove.push_back(itr->second.get());
              logger_->error(
                "Remote participant {} rejected the publication of object {} due to name repetitions on the bus. Will "
                "unpublish the object. \033[1m\033[31m\033[5mObjects with this name are now invalid for this "
                "process!\033[m",
                whom->getAddress().id.get(),
                itr->second->getLocalName());
            }
            else
            {
              // The surviving side reports it too. Only the participant that gives way used to say
              // anything above debug, so an operator watching this one saw a publisher disappear from
              // its bus with nothing in the log to explain it.
              logger_->warn(
                "Remote participant {} tried to publish object {}, whose name this process already uses. The "
                "remote object is being unpublished; this one is older and stays.",
                whom->getAddress().id.get(),
                itr->second->getLocalName());
            }
          },
          [&](const RuntimeIncompatibleType& reason)
          {
            std::ignore = reason;
            objectsToIgnore.push_back(itr->second.get());
            logger_->error(
              "Remote participant {} rejected the publication of object {}, of type {}, because the local and remote "
              "definitions of this type are runtime-incompatible",
              whom->getAddress().id.get(),
              itr->second->getLocalName(),
              itr->second->getClass()->getName());
          },
          [&](const Timeout& reason)
          {
            std::ignore = reason;
            objectsToIgnore.push_back(itr->second.get());
            // TODO: there are false positives here when having two participants for the same interest
            // logger_->error(
            //   "Remote participant {} rejected the publication of object {}, of type {}, because the timeout for
            //   object " "resolution was reached.", whom->getAddress().id.get(), itr->second->getLocalName(),
            //   itr->second->getClass()->getName());
          }},
        rejection.reason);
    }
  }

  // return false in case there are not local objects affected by the rejection
  if (objectsToRemove.empty() && objectsToIgnore.empty())
  {
    return false;
  }

  for (auto* instance: objectsToRemove)
  {
    removeSingleObject(instance);
  }

  for (const auto* instance: objectsToIgnore)
  {
    remoteInterestsManager_.markObjectAsRejected(instance->getId(), whom);
  }

  return true;
}

void LocalParticipant::flushOutputs()
{
  // Only Runner::commit() calls this, from the runner's component thread. Runner::stopThread()
  // joins that thread before calling markTornDown(), so owner_ remains valid and no teardown lock
  // is needed here.
  SEN_TRACE_ZONE(owner_->getTracer());

  flushLocalObjectsState(owner_->getSerializableEvents().getContents());
  flushLocalAdditionsAndRemovals();
}

void LocalParticipant::drainInputs()
{
  for (const auto& proxyManager: interestsOnOthers_)
  {
    if (proxyManager == nullptr)
    {
      continue;
    }

    proxyManager->notifyChangesToLocalListeners();
  }

  // Avoid scanning the cache on every drain, lookups also remove expired entries
  if (++drainsSinceProxyCleanup_ >= proxyCleanupPeriod)
  {
    cleanupExpiredProxies();
    drainsSinceProxyCleanup_ = 0U;
  }
}

void LocalParticipant::flushLocalAdditionsAndRemovals()
{

  // let local listeners know
  evaluateLocalObjects(localObjects_);

  // let other participants know
  remoteInterestsManager_.evaluate(localObjects_);

  // add new objects to the list of current objects
  for (auto& newObject: localObjects_.newObjects)
  {
    localObjects_.currentObjects.insert(std::move(newObject));
  }

  // we recover the objects that were created during the evaluation
  localObjects_.newObjects = tempNewObjects_;
  tempNewObjects_.clear();

  // remove deleted objects from the list of current objects
  for (auto& deletedObject: localObjects_.deletedObjects)
  {
    localObjects_.currentObjects.erase(deletedObject);
  }
  localObjects_.deletedObjects.clear();
}

void LocalParticipant::flushLocalObjectsState(const std::list<::sen::impl::SerializableEvent>& events)
{
  // send our state and events to the interested *remote* participants
  // note: for local participants we already use
  //       the local object queues
  remoteInterestsManager_.sendToRelevantRemoteParticipants(events);
}

void LocalParticipant::connect()
{
  // Called only by Runner::getOrCreateLocalParticipant(), immediately after construction -- but
  // after the participant is in localParticipants_, which the component thread walks in
  // drainInputs() and commit(). So this is not an unpublished window: a caller on another thread
  // leaves a participant reachable with an empty name prefix and no bus connection. The
  // scan-then-create above it is unsynchronised too, and the pair wants one answer.
  Session::PublicLock sessionLock(*session_);

  const auto busAddress = getBusAddress();

  objectsNamePrefix_ = getOwner()->getComponentContext().info.name;
  objectsNamePrefix_.append(".");
  objectsNamePrefix_.append(busAddress.sessionName);
  objectsNamePrefix_.append(".");
  objectsNamePrefix_.append(busAddress.busName);

  bus_->connect(this);
}

void LocalParticipant::localSubscriberAdded(const std::shared_ptr<Interest>& interest,
                                            ObjectProviderListener* listener,
                                            bool notifyAboutExisting)
{
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  if (const auto* localParticipant = listener->isLocalParticipant();
      localParticipant == nullptr && listener->isRemoteParticipant() == nullptr)
  {
    logger_->debug("LP {}: local subscriber (mux) added for interest (id {})", debugName_, interest->getId().get());
  }
  else if (localParticipant != nullptr)
  {
    logger_->debug("LP {}: local subscriber {} added for interest (id {})",
                   debugName_,
                   localParticipant->getDebugName(),
                   interest->getId().get());
  }

  // Look if we already have a manager for this interest. The lookup and the emplace below have to
  // be one step: teardownMutex_, taken at the top of this function and held throughout, is what
  // makes them so. The container being lock-free does not, because it keys on the manager and
  // two threads looking at once would each create one.
  if (auto* proxyManager = interestsOnOthersIndex_.find(*interest); proxyManager != nullptr)
  {
    // the callbacks of this call can end the last subscription that the manager serves
    const auto keptAlive = proxyManager->shared_from_this();
    proxyManager->addListener(listener, notifyAboutExisting);
    return;
  }

  // we need to create a manager for this interest
  auto newProxyManager = std::make_shared<ProxyManager>(*this, interest, workQueue_, objectsNamePrefix_);
  interestsOnOthers_.emplace(newProxyManager);
  interestsOnOthersIndex_.add(*newProxyManager);

  newProxyManager->addListener(listener, notifyAboutExisting);

  std::lock_guard participantLock(participantsMutex_);
  // Make other participants notify us when it is the case. All are listened to before the first is asked: one question
  // reaches every participant of the other program, and an answer that nobody listens to is dropped.
  for (auto* participant: participants_)
  {
    newProxyManager->startListeningToParticipant(participant, notifyAboutExisting);
  }
  for (auto* participant: participants_)
  {
    newProxyManager->askParticipant(participant);
  }
}

void LocalParticipant::localSubscriberRemoved(const std::shared_ptr<Interest>& interest,
                                              ObjectProviderListener* listener,
                                              bool notifyAboutExisting)
{
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  if (const auto* localParticipant = listener->isLocalParticipant();
      localParticipant == nullptr && listener->isRemoteParticipant() == nullptr)
  {
    logger_->debug("LP {}: local subscriber (mux) removed from interest (id {})", debugName_, interest->getId().get());
  }
  else if (localParticipant != nullptr)
  {
    logger_->debug("LP {}: local subscriber {} removed from interest (id {})",
                   debugName_,
                   localParticipant->getDebugName(),
                   interest->getId().get());
  }

  for (auto itr = interestsOnOthers_.begin(); itr != interestsOnOthers_.end(); ++itr)
  {
    if (auto* proxyManager = itr->get(); proxyManager->getInterest() == *interest)
    {
      proxyManager->removeListener(listener, notifyAboutExisting);

      // delete the manager if there are no listeners
      if (!proxyManager->hasListeners())
      {
        interestsOnOthersIndex_.remove(*proxyManager);
        interestsOnOthers_.erase(itr);
      }
      return;
    }
  }

  throw std::logic_error("proxy manager not found in local participant");
}

void LocalParticipant::localSubscriberRemoved(ObjectProviderListener* listener, bool notifyAboutExisting)
{
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  if (auto* localParticipant = listener->isLocalParticipant();
      localParticipant == nullptr && listener->isRemoteParticipant() == nullptr)
  {
    logger_->debug("LP {}: local subscriber (mux) removed", debugName_);
  }
  else if (localParticipant != nullptr)
  {
    logger_->debug("LP {}: local subscriber ({}, {}) removed",
                   debugName_,
                   localParticipant->debugName_,
                   localParticipant->getId().get());
  }

  for (auto it = interestsOnOthers_.begin(); it != interestsOnOthers_.end();)
  {
    const auto proxyManager = *it;

    proxyManager->removeListener(listener, notifyAboutExisting);

    if (!proxyManager->hasListeners())
    {
      const auto toRemove = *it;
      ++it;
      interestsOnOthersIndex_.remove(*toRemove);
      interestsOnOthers_.erase(toRemove);
      continue;
    }

    ++it;
  }
}

void LocalParticipant::replaceSubscriber(ObjectProviderListener* oldListener, ObjectProviderListener* newListener)
{
  ObjectFilter::replaceSubscriber(oldListener, newListener);

  // The managers of the objects of other participants keep the listener as well. Their lock is taken only once the
  // filter's own is let go, because adding a subscriber takes the filter's first.
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  for (const auto& proxyManager: interestsOnOthers_)
  {
    proxyManager->replaceListener(oldListener, newListener);
  }
}

void LocalParticipant::remoteSubscriberAdded(const std::shared_ptr<Interest>& interest,
                                             RemoteParticipant* listener,
                                             bool notifyAboutExisting)
{
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  logger_->debug("LP {}: remote subscriber {} added for interest {} begin '{}')",
                 debugName_,
                 listener->getId().get(),
                 interest->getId().get(),
                 interest->getQueryString().c_str());

  remoteInterestsManager_.addSubscriber(interest, listener, notifyAboutExisting);

  logger_->debug("LP {}: remote subscriber {} added for interest {} end",
                 debugName_,
                 listener->getId().get(),
                 interest->getId().get());
}

void LocalParticipant::remoteSubscriberRemoved(const std::shared_ptr<Interest>& interest,
                                               RemoteParticipant* listener,
                                               bool notifyAboutExisting)
{
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  logger_->debug("LP {}: remote subscriber {} removed from interest {} begin",
                 debugName_,
                 listener->getId().get(),
                 interest->getId().get());

  remoteInterestsManager_.removeSubscriber(interest, listener, notifyAboutExisting);

  logger_->debug("LP {}: remote subscriber {} removed from interest {} end",
                 debugName_,
                 listener->getId().get(),
                 interest->getId().get());
}

void LocalParticipant::remoteSubscriberRemoved(RemoteParticipant* listener, bool notifyAboutExisting)
{

  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  logger_->debug("LP {}: remote subscriber {} removed begin", debugName_, listener->getId().get());

  remoteInterestsManager_.removeSubscriber(listener, notifyAboutExisting);

  logger_->debug("LP {}: remote subscriber {} removed end", debugName_, listener->getId().get());
}

void LocalParticipant::localParticipantAdded(LocalParticipant* other, bool notifyAboutExisting)
{
  logger_->debug("LP {}: local participant {} added", debugName_, other->debugName_);

  // The walk and the entry below are one step: a query that is added in between would miss this participant.
  std::lock_guard participantLock(participantsMutex_);
  for (const auto& proxyManager: interestsOnOthers_)
  {
    proxyManager->startListeningToParticipant(other, notifyAboutExisting);
  }
  participants_.push_back(other);
}

void LocalParticipant::localParticipantRemoved(LocalParticipant* other, bool notifyAboutExisting)
{
  logger_->debug("LP {}: local participant {} removed", debugName_, other->debugName_);

  std::lock_guard participantLock(participantsMutex_);
  for (const auto& proxyManager: interestsOnOthers_)
  {
    proxyManager->stopListeningToParticipant(other, notifyAboutExisting);
  }
  removeIfPresent<Participant*>(other, participants_);
}

void LocalParticipant::remoteParticipantAdded(RemoteParticipant* other, bool notifyAboutExisting)
{
  std::lock_guard participantLock(participantsMutex_);
  for (const auto& proxyManager: interestsOnOthers_)
  {
    proxyManager->startListeningToParticipant(other, notifyAboutExisting);
    proxyManager->askParticipant(other);
  }
  participants_.push_back(other);

  // try to connect to the remote process (ensure that the messages from the remote participant will reach their
  // recipient)
  logger_->debug("LP: {} → remoteParticipantReady → RP {}", id_.get(), other->getId().get());
  other->sendRemoteParticipantReady(getId());
}

void LocalParticipant::remoteParticipantRemoved(RemoteParticipant* other, bool notifyAboutExisting)
{
  logger_->debug("LP {}: remote participant {} removed", debugName_, other->getId().get());

  std::lock_guard participantLock(participantsMutex_);
  for (const auto& proxyManager: interestsOnOthers_)
  {
    proxyManager->stopListeningToParticipant(other, notifyAboutExisting);
  }
  removeIfPresent<Participant*>(other, participants_);

  remoteInterestsManager_.removeSubscriber(other, notifyAboutExisting);
}

void LocalParticipant::subscriberAdded(std::shared_ptr<Interest> interest,
                                       ObjectProviderListener* listener,
                                       bool notifyAboutExisting)
{
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  if (const auto& typeCondition = interest->getTypeCondition();
      std::holds_alternative<ConstTypeHandle<ClassType>>(typeCondition))
  {
    owner_->registerType(std::get<ConstTypeHandle<ClassType>>(typeCondition));
  }
  localSubscriberAdded(interest, listener, notifyAboutExisting);
}

void LocalParticipant::subscriberRemoved(std::shared_ptr<Interest> interest,
                                         ObjectProviderListener* listener,
                                         bool notifyAboutExisting)
{
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  localSubscriberRemoved(interest, listener, notifyAboutExisting);
}

void LocalParticipant::subscriberRemoved(ObjectProviderListener* listener, bool notifyAboutExisting)
{
  std::lock_guard<std::recursive_mutex> teardownLock(teardownMutex_);
  if (tornDown_)
  {
    return;
  }

  localSubscriberRemoved(listener, notifyAboutExisting);
}

}  // namespace sen::kernel::impl
