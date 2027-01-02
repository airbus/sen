// === remote_interest_manager.cpp =====================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "remote_interest_manager.h"

// implementation
#include "bus/containers.h"
#include "bus/remote_interest_handler.h"
#include "remote_participant.h"
#include "runner.h"
#include "util.h"

// sen
#include "sen/core/base/memory_block.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/detail/event_buffer.h"
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_filter.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// spdlog
#include <spdlog/logger.h>

// std
#include <list>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace sen::kernel::impl
{

//---------------------------------------------------------------------------------------------//
// Helpers
//---------------------------------------------------------------------------------------------//

namespace
{

template <typename Pool>
inline void writeEventToBestEffortStream(Pool& pool,
                                         const ::sen::impl::SerializableEvent& serializableEvent,
                                         BestEffortBlockPtr& currentBuffer,
                                         BestEffortBufferList& bufferList)
{
  const auto maxSize = getMaxEventSerializedSize(serializableEvent);
  auto writer = getBestEffortBuffer(pool, currentBuffer, bufferList, maxSize);

  OutputStream out(writer);
  writeEventToStream(out, serializableEvent);
}

/// One remote participant that has an interest here and is not going away, kept alive by the result.
[[nodiscard]] std::shared_ptr<RemoteParticipant> keepOneRemote(const RemoteInterestsHandler& handler)
{
  std::shared_lock lock(handler.handlerMutex_);

  for (auto itr = handler.remotesInterestsBMMap.begin<InterestId>();  // NOLINT(modernize-loop-convert) NOSONAR
       itr != handler.remotesInterestsBMMap.end<InterestId>();
       ++itr)
  {
    for (auto* remote: itr->second)
    {
      if (auto kept = remote->weak_from_this().lock())
      {
        return kept;
      }
    }
  }

  return nullptr;
}

}  // namespace

//---------------------------------------------------------------------------------------------//
// RemoteInterestsManager
//---------------------------------------------------------------------------------------------//

RemoteInterestsManager::RemoteInterestsManager(ObjectOwnerId ownerIdRef, LocalParticipant* owner)
  : ObjectFilter(ownerIdRef), owner_(owner), bestEffortPool_(BestEffortPool::make())
{
  interestsHandler_.onInterestRemoved(
    [this](InterestId interestId)
    {
      owner_->getLogger().debug("Interest {} removed", interestId.get());

      // One step: the thread that sends erases updates without an interest. Their receivers must be unlinked by then.
      std::lock_guard lock(objectsMutex_);
      for (auto* update: remoteInterestsHandler_.removeInterest(interestId))
      {
        if (const auto* objectId = updatesObjectIdsBiMap_.tryGet(update); objectId != nullptr)
        {
          unlinkObjectUpdate(*objectId, interestId);
        }
      }
    });
}

RemoteInterestsManager::~RemoteInterestsManager()
{
  objectUpdates_.clear();  // clear allocated blocks before destroying the pool
  objectIdToUpdateItr_.clear();
  updatesObjectIdsBiMap_.clear();
}

void RemoteInterestsManager::sendToRelevantRemoteParticipants(const std::list<::sen::impl::SerializableEvent>& events)
{
  sendObjectUpdates();
  sendEvents(events);
}

void RemoteInterestsManager::markObjectAsRejected(ObjectId objectId, ObjectProviderListener* listener)
{
  if (auto* remote = listener->isRemoteParticipant(); remote != nullptr)
  {
    remoteInterestsHandler_.removeRejectedObject(remote, &*objectIdToUpdateItr_[objectId]);
  }
}

inline void RemoteInterestsManager::sendEvents(const std::list<::sen::impl::SerializableEvent>& events)
{
  SEN_TRACE_ZONE(owner_->getOwner()->getTracer());

  // early exit
  if (events.empty())
  {
    return;
  }

  // Any remote serves to send the multicast events to all. It is asked for once: it can leave while we collect.
  const auto multicastRemote = keepOneRemote(remoteInterestsHandler_);
  if (multicastRemote == nullptr)
  {
    return;
  }

  // a process hands what it receives to all its participants, so each event goes once to each process
  struct ProcessData
  {
    // Kept until the events are sent. Never let go under the locks below: the destructor takes them.
    std::shared_ptr<RemoteParticipant> participant;
    const ::sen::impl::SerializableEvent* lastEvent = nullptr;
    std::shared_ptr<ResizableHeapBlock> confirmedBuffer = std::make_shared<ResizableHeapBlock>();
    BestEffortBufferList unicastBuffers;
    BestEffortBlockPtr unicastBuffer;
  };

  BestEffortBufferList multicastBuffers;
  BestEffortBlockPtr multicastBuffer;

  // Stays above the lock, so the participants in it are let go after the lock.
  std::unordered_map<ProcessId, ProcessData> processDataMap;

  // Held only while collecting, not while sending: another thread adds objects when a subscriber arrives.
  std::unique_lock lock(objectsMutex_);

  // collect all the data to be sent
  for (const auto& element: events)
  {
    const auto* const updatePtr = updatesObjectIdsBiMap_.tryGet(element.producerId);  // NOSONAR

    // discard the event if we don't have an update for it
    if (updatePtr == nullptr)
    {
      continue;
    }

    // get the update
    auto* update = *updatePtr;

    // tackle direct communication
    if (element.transportMode == TransportMode::confirmed || element.transportMode == TransportMode::unicast)
    {
      remoteInterestsHandler_.forEachRemoteWithUpdate(
        update,
        [this, &processDataMap, &element](RemoteParticipant* remote)
        {
          auto& processData = processDataMap[remote->getAddress().proc];
          if (processData.lastEvent == &element)
          {
            return;
          }
          if (processData.participant == nullptr)
          {
            processData.participant = remote->weak_from_this().lock();
          }
          if (processData.participant == nullptr)
          {
            return;  // it is going away
          }
          processData.lastEvent = &element;

          if (element.transportMode == TransportMode::confirmed)
          {
            // compute the size the event will take
            auto maxEventSize = getMaxEventSerializedSize(element);

            // reserve space for potential resizes
            processData.confirmedBuffer->reserve(processData.confirmedBuffer->size() + maxEventSize);

            // write the event - ResizableBufferWriter as we already reserved enough space
            ResizableBufferWriter confirmedWriter(*processData.confirmedBuffer);
            OutputStream reliableStream(confirmedWriter);
            writeEventToStream(reliableStream, element);
          }
          else
          {
            // unicast
            writeEventToBestEffortStream(
              *bestEffortPool_, element, processData.unicastBuffer, processData.unicastBuffers);
          }
        });
    }
    else
    {
      // multicast
      writeEventToBestEffortStream(*bestEffortPool_, element, multicastBuffer, multicastBuffers);
    }
  }

  lock.unlock();

  const auto& ownerId = getOwnerId();

  if (!multicastBuffers.empty())
  {
    multicastRemote->sendEventsMulticast(std::move(multicastBuffers), ownerId);
  }

  for (auto& [process, data]: processDataMap)
  {
    if (!data.unicastBuffers.empty())
    {
      data.participant->sendEventsUnicast(std::move(data.unicastBuffers), ownerId);
    }

    if (!data.confirmedBuffer->empty())
    {
      data.participant->sendEventsConfirmed(data.confirmedBuffer, ownerId);
    }
  }
}

void RemoteInterestsManager::sendObjectUpdates()
{
  SEN_TRACE_ZONE(owner_->getOwner()->getTracer());

  // Before the return below, not after: dropping the last subscriber is what sets
  // aRemoteParticipant_ to null, so an apply behind that guard would never run again and the
  // recorded removals would accumulate for the life of the manager.
  applyPendingUpdateRemovals();

  // only collect updates if there's at least one remote
  if (aRemoteParticipant_ == nullptr)
  {
    return;
  }

  {
    std::lock_guard lock(objectsMutex_);
    // serialize the objects that require updates
    for (auto& update: objectUpdates_)
    {
      update.collect(*bestEffortPool_);
    }
  }

  {
    remoteInterestsHandler_.forEachRemoteUpdate(
      [ownerId = getOwnerId()](ObjectUpdate* update, const List<RemoteParticipant*>& remotes)
      {
        std::unordered_set<ProcessId> used;
        used.reserve(remotes.size());

        for (auto* remote: remotes)
        {
          if (auto proc = remote->getAddress().proc; used.find(proc) == used.end())
          {
            remote->sendObjectUpdate(ownerId, update);
            used.insert(proc);
          }
        }
      });
  }
}

void RemoteInterestsManager::subscriberAdded(std::shared_ptr<Interest> interest,
                                             ObjectProviderListener* listener,
                                             bool notifyAboutExisting)
{
  std::ignore = notifyAboutExisting;

  const auto interestId = interest->getId();
  const bool isANewInterest = interestsHandler_.addInterest(interestId);

  if (auto* remote = listener->isRemoteParticipant())
  {
    owner_->getLogger().debug("LP {}: remote participant {} subscribed to interest {}",
                              owner_->getDebugName(),
                              remote->getId().get(),
                              interest->getQueryString());

    // add to the interest list of participants
    {
      aRemoteParticipant_ = remote;
    }
    remoteInterestsHandler_.addSubscriber(interestId, remote, isANewInterest);
  }
}

void RemoteInterestsManager::subscriberRemoved(std::shared_ptr<Interest> interest,
                                               ObjectProviderListener* listener,
                                               bool notifyAboutExisting)
{
  std::ignore = notifyAboutExisting;

  const auto interestId = interest->getId();
  interestsHandler_.removeInterest(interestId);

  auto* remote = listener->isRemoteParticipant();
  if (remote == nullptr)
  {
    return;
  }

  owner_->getLogger().debug("LP {}: remote participant {} unsubscribed from interest {}",
                            owner_->getDebugName(),
                            remote->getId().get(),
                            interestId.get());

  std::ignore = remoteInterestsHandler_.removeSubscriber(interestId, remote);

  {
    // update the reference
    if (aRemoteParticipant_ == remote)
    {
      aRemoteParticipant_ = nullptr;
      updateRemoteReference();
    }
  }
}

void RemoteInterestsManager::subscriberRemoved(ObjectProviderListener* listener, bool notifyAboutExisting)
{
  std::ignore = notifyAboutExisting;
  auto* remote = listener->isRemoteParticipant();
  if (remote == nullptr)
  {
    return;
  }

  owner_->getLogger().debug("LP {}: remote participant {} unsubscribed", owner_->getDebugName(), remote->getId().get());

  for (const auto interestId: remoteInterestsHandler_.removeSubscriber(remote))
  {
    interestsHandler_.removeInterest(interestId);
  }

  // update the reference
  if (aRemoteParticipant_ == remote)
  {
    aRemoteParticipant_ = nullptr;
    updateRemoteReference();
  }
}

void RemoteInterestsManager::updateRemoteReference()
{
  aRemoteParticipant_ = remoteInterestsHandler_.getFirstRemoteParticipant();
}

void RemoteInterestsManager::objectsAdded(std::shared_ptr<Interest> interest, ObjectAdditionList additions)
{
  const auto interestId = interest->getId();

  for (const auto& addition: additions)
  {
    auto* instance = getObjectInstance(addition);
    if (instance == nullptr)
    {
      continue;
    }

    auto* local = instance->asNativeObject();
    if (local == nullptr)
    {
      continue;
    }

    owner_->getLogger().debug("Object added {}: with interest {} ", local->getName(), interest->getId().get());

    {
      std::lock_guard lock(objectsMutex_);

      // create new object update if a new object is added
      ObjectUpdate* updatePtr;
      if (auto itr = objectIdToUpdateItr_.find(local->getId()); itr == objectIdToUpdateItr_.end())
      {
        auto updateItr = objectUpdates_.insert(objectUpdates_.end(), ObjectUpdate {local});
        updatePtr = &(*updateItr);
        updatesObjectIdsBiMap_.add(updatePtr, local->getId());
        objectIdToUpdateItr_.try_emplace(local->getId(), updateItr);
      }
      else
      {
        updatePtr = &(*itr->second);
      }

      // add update to interested remote participants
      remoteInterestsHandler_.addObject(interestId, updatePtr);
    }
  }
}

void RemoteInterestsManager::objectsRemoved(std::shared_ptr<Interest> interest, ObjectRemovalList removals)
{
  for (const auto& removal: removals)
  {
    removeObjectUpdatesByInterest(removal.objectid, interest->getId());
  }
}

void RemoteInterestsManager::removeObjectUpdatesByInterest(ObjectId objectId, InterestId interestId)
{
  std::lock_guard lock(objectsMutex_);
  unlinkObjectUpdate(objectId, interestId);
}

void RemoteInterestsManager::unlinkObjectUpdate(ObjectId objectId, InterestId interestId)
{
  const auto updateItr = objectIdToUpdateItr_.find(objectId);
  if (updateItr == objectIdToUpdateItr_.end())
  {
    return;
  }

  // Unlinking here is what stops the update reaching a remote that has just unsubscribed. The
  // erase is not done here: this runs on the thread that drops the interest, while another walks
  // objectUpdates_, and erasing frees the node under that walk. It is recorded instead and the
  // walking thread applies it.
  if (remoteInterestsHandler_.removeObjectUpdateByInterest(&(*updateItr->second), interestId))
  {
    updateRemovalsPending_.push_back(objectId);
  }
}

void RemoteInterestsManager::applyPendingUpdateRemovals()
{
  std::lock_guard lock(objectsMutex_);

  for (const auto objectId: updateRemovalsPending_)
  {
    const auto updateItr = objectIdToUpdateItr_.find(objectId);
    if (updateItr == objectIdToUpdateItr_.end())
    {
      continue;
    }

    // A re-subscribe between the record and here relinks this same update rather than making a
    // new one, so the recorded id is a hint. The handler is asked again, exactly as the recording
    // side asked it, and only an update nothing links to is erased.
    if (remoteInterestsHandler_.hasAnyInterest(&(*updateItr->second)))
    {
      continue;
    }

    objectUpdates_.erase(updateItr->second);
    updatesObjectIdsBiMap_.remove(objectId);
    objectIdToUpdateItr_.erase(updateItr);
  }

  updateRemovalsPending_.clear();
}

}  // namespace sen::kernel::impl
