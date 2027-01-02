// === remote_object.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/obj/detail/remote_object.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/base/result.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/detail/event_buffer.h"
#include "sen/core/obj/detail/proxy_object.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_provider.h"

// spdlog
#include <spdlog/spdlog.h>

// std
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace sen::impl
{

// NOLINTNEXTLINE(google-default-arguments, readability-function-size)
void RemoteObject::invokeUntyped(const Method* method, const VarList& args, MethodCallback<Var>&& onDone)
{
  const auto methodId = method->getId();
  const auto mode = method->getTransportMode();

  SEN_ASSERT(args.size() == method->getArgs().size());

  // the arguments travel in the types of the other program, and the answer comes in them
  const auto* writerMethod = info_.writerSchema ? info_.writerSchema.value()->searchMethodById(methodId) : nullptr;
  if (info_.writerSchema && writerMethod == nullptr)
  {
    refuseCall(*method, std::move(onDone), "It is not defined in the remote object.");
    return;
  }
  MaybeConstTypeHandle<> writerReturnType;
  if (writerMethod != nullptr)
  {
    writerReturnType = writerMethod->getReturnType();
  }

  // create a buffer containing the arguments
  auto argsBuffer = std::make_shared<ResizableHeapBlock>();

  if (!method->getArgs().empty())
  {
    // a value that does not fit is the answer of the call, as with an object of the same program
    try
    {
      argsBuffer->reserve(args.size() * 14U);  // reserve some space for each argument NOLINT
      ResizableBufferWriter writer(*argsBuffer);
      OutputStream out(writer);

      if (writerMethod != nullptr)
      {
        const auto& readerArgs = method->getArgs();
        const auto& writerArgs = writerMethod->getArgs();
        for (std::size_t i = 0U; i < writerArgs.size(); ++i)
        {
          // an argument that has another name there is taken by its place
          const bool isRenamed = i < readerArgs.size() && method->getArgFromName(writerArgs[i].name) == nullptr &&
                                 writerMethod->getArgFromName(readerArgs[i].name) == nullptr;
          const auto index = isRenamed ? i : getLocalArgIndex(*method, writerArgs[i]);
          writeToStream(args.at(index), out, *writerArgs[i].type, readerArgs[index].type);
        }
      }
      else
      {
        serializeMethodArgumentsFromVariants(methodId, args, out);
      }
    }
    catch (const std::exception& error)
    {
      refuseCall(*method, std::move(onDone), std::string("The arguments do not fit: ") + error.what() + ".");
      return;
    }
  }

  const auto noteCall = [&](CallId callId)
  {
    // when receiving the response, add the callback to the work queue
    auto responseHandler = [cb = std::move(onDone),
                            returnType = method->getReturnType(),
                            writerReturnType = std::move(writerReturnType),
                            id = method->getId(),
                            us = weak_from_this(),
                            this,
                            mode](const auto& response) mutable
    {
      // if we are still alive, try to send a response to the caller
      if (auto ourselves = us.lock(); ourselves)
      {
        // if there's a callback, notify the user about the result
        if (auto lock = cb.lock(); lock.isValid())
        {
          auto result =
            makeMethodResult<Var>(response,
                                  [returnType, writerReturnType, id, this](const auto& buffer) -> MethodResult<Var>
                                  {
                                    if (returnType->isVoidType())
                                    {
                                      return Ok(Var {});
                                    }

                                    InputStream in(buffer);
                                    if (!writerReturnType)
                                    {
                                      return Ok(deserializeMethodReturnValueAsVariant(id, in));
                                    }

                                    // an answer that does not fit here is an error of the call
                                    try
                                    {
                                      Var var {};
                                      readFromStream(var, in, *writerReturnType.value());
                                      std::ignore = adaptVariant(*returnType, var, writerReturnType);
                                      return Ok(std::move(var));
                                    }
                                    catch (const std::exception&)
                                    {
                                      return Err(std::current_exception());
                                    }
                                  });

          lock.pushAnswer([res = std::move(result), callback = std::move(cb)]() mutable { callback.invoke({}, res); },
                          impl::cannotBeDropped(mode));
        }
      }
      else
      {
        // if we are gone, notify the user (if there's a callback)
        if (auto lock = cb.lock(); lock.isValid())
        {
          // the remote object is gone
          lock.pushAnswer(
            [callback = std::move(cb)]() mutable
            { callback.invoke({}, ::sen::Err(std::make_exception_ptr(std::runtime_error("object deleted")))); },
            impl::cannotBeDropped(mode));
        }
      }
    };

    MutexLock pendingResponsesLock(pendingResponsesMutex_);
    pendingResponses_.emplace(callId, std::move(responseHandler));
  };

  const auto sent = sendCall(mode, info_.ownerId, info_.id, method->getId(), std::move(argsBuffer), std::ref(noteCall));
  if (sent.isError())
  {
    refuseCall(*method, std::move(onDone), sent.getError() + ".");
  }
}

ConnectionGuard RemoteObject::onEventUntyped(const Event* ev, EventCallback<VarList>&& callback)
{
  std::scoped_lock<std::recursive_mutex> lock(eventCallbacksMutex_);

  if (!eventCallbacks_)
  {
    eventCallbacks_ = std::make_unique<EventCallbackMap>();
  }

  if (auto callbackLock = callback.lock(); callbackLock.isValid())
  {
    const auto connId = nextConnection_.fetch_add(1U);
    const auto memberHash = ev->getId();
    auto [itr, done] = eventCallbacks_->try_emplace(memberHash, EventCallbackInfo {{}, ev->getTransportMode()});
    itr->second.list.push_back({connId, std::make_shared<EventCallback<VarList>>(std::move(callback))});
    return senImplMakeConnectionGuard(connId, memberHash, false);
  }

  return senImplMakeConnectionGuard(0, {}, false);
}

ConnectionGuard RemoteObject::onPropertyChangedUntyped(const Property* prop, EventCallback<VarList>&& callback)
{
  std::scoped_lock<std::recursive_mutex> lock(eventCallbacksMutex_);

  if (!eventCallbacks_)
  {
    eventCallbacks_ = std::make_unique<EventCallbackMap>();
  }

  if (auto callbackLock = callback.lock(); callbackLock.isValid())
  {
    const auto connId = nextConnection_.fetch_add(1U);
    const auto memberHash = prop->getId();
    auto [itr, done] = eventCallbacks_->try_emplace(memberHash, EventCallbackInfo {{}, prop->getTransportMode()});
    itr->second.list.push_back({connId, std::make_shared<EventCallback<VarList>>(std::move(callback))});

    return senImplMakeConnectionGuard(connId, memberHash, false);
  }

  return senImplMakeConnectionGuard(0, {}, false);
}

void RemoteObject::senImplRemoveUntypedConnection(ConnId id, MemberHash memberHash)
{
  std::scoped_lock<std::recursive_mutex> lock(eventCallbacksMutex_);

  if (!eventCallbacks_)
  {
    return;
  }

  auto itr = eventCallbacks_->find(memberHash.get());
  if (itr != eventCallbacks_->end())
  {
    auto& list = itr->second.list;
    for (auto elemItr = list.begin(); elemItr != list.end(); ++elemItr)
    {
      if (elemItr->id == id.get())
      {
        elemItr->callback->lock().invalidate();
        list.erase(elemItr);
        return;
      }
    }
  }
}

void RemoteObject::senImplEventEmitted(MemberHash id, std::function<VarList()>&& argsGetter, const EventInfo& info)
{
  // The map is created by the first subscription, so the test for it belongs under the same mutex.
  std::scoped_lock<std::recursive_mutex> lock(eventCallbacksMutex_);

  if (!eventCallbacks_)
  {
    return;
  }

  auto us = shared_from_this();

  if (auto itr = eventCallbacks_->find(id); itr != eventCallbacks_->end())
  {
    const auto args = argsGetter();

    // iterate over all the registered callbacks
    for (const auto& elem: itr->second.list)
    {
      if (auto callbackLock = elem.callback->lock(); callbackLock.isValid())
      {
        // The work holds the callback rather than a pointer into the list: the entry can be erased
        // before the queue drains, and a later registration moves the vector's elements. The
        // arguments go by value too, since argsGetter reads a buffer this thread owns.
        callbackLock.pushAnswer([callback = elem.callback, info, args, us]() { callback->invoke(info, args); },
                                impl::cannotBeDropped(itr->second.transportMode));
      }
    }
  }
}

void RemoteObject::initializeState(Span<const uint8_t> state, const TimeStamp& time)
{
  InputStream in(state);

  uint32_t id = 0U;
  uint32_t size = 0U;

  // set first: a read that throws leaves values to drain
  drainsNeeded_ = drainsAfterNewValues;

  // read all the properties from the stream
  while (!in.atEnd())
  {
    in.readUInt32(id);
    in.readUInt32(size);

    if (!readPropertyFromStream(id, in, true))
    {
      std::ignore = in.advance(size);
      SPDLOG_TRACE("could not find matching property with id {} and size {} in the reading schema - ignoring", id);
    }
  }

  lastCommitTime_ = time;
}

bool RemoteObject::responseReceived(MethodResponseData& response)
{
  PendingResponseContainerType::node_type pendingResponseHandle;
  {  // try to find a matching handle
    MutexLock pendingResponsesLock(pendingResponsesMutex_);
    const auto itr = pendingResponses_.find(response.callId);
    if (itr == pendingResponses_.end())
    {
      return false;
    }

    pendingResponseHandle = pendingResponses_.extract(itr);
  }

  // put the response handling in the work queue of the caller
  pendingResponseHandle.mapped()(std::move(response));
  return true;
}

void RemoteObject::propertyUpdatesReceived(const Span<const uint8_t>& properties, TimeStamp commitTime)
{
  const std::lock_guard lock(*this);
  InputStream in(properties);

  uint32_t id;
  uint32_t size;
  std::exception_ptr unreadable;

  // set first: a read that throws leaves values to drain
  drainsNeeded_ = drainsAfterNewValues;
  while (!in.atEnd())
  {
    in.readUInt32(id);
    in.readUInt32(size);

    // The next value begins where the size says, so one that cannot be read does not take the others with it.
    InputStream value(makeConstSpan(in.advance(size), size));
    try
    {
      if (!readPropertyFromStream(id, value, false))
      {
        SPDLOG_TRACE("could not update matching property with id {} and size {} in the reading schema - ignoring", id);
      }
    }
    catch (const std::exception&)
    {
      unreadable = std::current_exception();
    }
  }

  lastCommitTime_ = commitTime;

  if (unreadable)
  {
    std::rethrow_exception(unreadable);
  }
}

void RemoteObject::drainInputsIfNeeded()
{
  if (drainsNeeded_ == 0U)
  {
    return;
  }

  --drainsNeeded_;
  drainInputs();
}

RemoteObject::RemoteObject(RemoteObjectInfo&& info): info_(std::move(info)) {}

RemoteObject::~RemoteObject()
{
  if (info_.destructionCallback)
  {
    info_.destructionCallback(this);
  }
}

void RemoteObject::copyStateFrom(const RemoteObject& other)
{
  lastCommitTime_ = other.getLastCommitTime();
  drainsNeeded_ = drainsAfterNewValues;
}

bool RemoteObject::isRemote() const noexcept { return true; }

void RemoteObject::clearDestructionCallback() noexcept { info_.destructionCallback = nullptr; }

ObjectId RemoteObject::getId() const noexcept { return info_.id; }

const std::string& RemoteObject::getName() const noexcept { return info_.name; }

const std::string& RemoteObject::getLocalName() const noexcept { return info_.localName; }

TimeStamp RemoteObject::getLastCommitTime() const noexcept { return lastCommitTime_.load(); }

ConstTypeHandle<ClassType> RemoteObject::getClass() const noexcept { return info_.type; }

const ProxyObject* RemoteObject::asProxyObject() const noexcept { return this; }

ProxyObject* RemoteObject::asProxyObject() noexcept { return this; }

RemoteObject* RemoteObject::asRemoteObject() noexcept { return this; }

const RemoteObject* RemoteObject::asRemoteObject() const noexcept { return this; }

Var RemoteObject::getPropertyUntyped(const Property* prop) const { return senImplGetPropertyImpl(prop->getId()); }

ConnId RemoteObject::senImplMakeConnectionId() noexcept { return {nextConnection_.fetch_add(1U)}; }

bool RemoteObject::checkMemberTypesInSyncInDetail(MemberHash id) const noexcept
{
  auto readerSchema = getClass();

  // search properties
  if (const auto* prop = readerSchema->searchPropertyById(id); prop != nullptr)
  {
    SEN_ASSERT(info_.writerSchema.has_value() && "WriterSchema is expected");
    if (const auto* writerProp = info_.writerSchema.value()->searchPropertyById(id);
        writerProp != nullptr && writerProp->getHash() == prop->getHash())
    {
      return true;
    }
  }

  // search methods
  if (const auto* method = readerSchema->searchMethodById(id); method != nullptr)
  {
    SEN_ASSERT(info_.writerSchema.has_value() && "WriterSchema is expected");
    if (const auto* writerMethod = info_.writerSchema.value()->searchMethodById(id);
        writerMethod != nullptr && writerMethod->getHash() == method->getHash())
    {
      return true;
    }
  }

  // search events
  if (const auto* event = readerSchema->searchEventById(id); event != nullptr)
  {
    SEN_ASSERT(info_.writerSchema.has_value() && "WriterSchema is expected");
    if (const auto* writerEvent = info_.writerSchema.value()->searchEventById(id);
        writerEvent != nullptr && writerEvent->getHash() == event->getHash())
    {
      return true;
    }
  }

  return false;
}

void RemoteObject::warnOfUnsentCall(const Method& method, const std::string& why) const
{
  if (!isFirstWarningOf(method.getId()))
  {
    return;
  }

  SPDLOG_WARN("A call of {} on object {} was not sent. {} This is said once for each method of an object.",
              method.getName(),
              getName(),
              why);
}

void RemoteObject::logEventArgsWarning(const std::string& eventName,
                                       size_t numOfWriterEventArgs,
                                       size_t numOfReaderEventArgs)
{
  SPDLOG_WARN(
    "Cannot dispatch incoming event {}. Remote object implementation has {} arguments. The local "
    "implementation has {} arguments.",
    eventName,
    numOfWriterEventArgs,
    numOfReaderEventArgs);
}

void RemoteObject::warnOfReceivedValue(MemberHash id, const Type& type, const std::string& why) const
{
  if (!isFirstWarningOf(id))
  {
    return;
  }

  SPDLOG_WARN(
    "A value received from object {} cannot be converted to {}, its default is shown. Reason: {}. This is said once "
    "for each property or event of an object.",
    getName(),
    type.getName(),
    why);
}

bool RemoteObject::isFirstWarningOf(MemberHash id) const
{
  MutexLock lock(pendingResponsesMutex_);
  if (std::find(warnedMembers_.begin(), warnedMembers_.end(), id) != warnedMembers_.end())
  {
    return false;
  }
  warnedMembers_.push_back(id);
  return true;
}

std::size_t RemoteObject::getLocalArgIndex(const Method& method, const Arg& writerArg)
{
  const auto& args = method.getArgs();
  for (std::size_t i = 0U; i < args.size(); ++i)
  {
    if (args[i].getNameHash() == writerArg.getNameHash())
    {
      return i;
    }
  }

  throwRuntimeError("the other program has an argument '" + writerArg.name + "' that is not known here");
}

std::weak_ptr<kernel::impl::RemoteParticipant> RemoteObject::getParticipant() const { return info_.remoteParticipant; }

MaybeConstTypeHandle<ClassType> RemoteObject::getWriterSchema() const noexcept { return info_.writerSchema; }

Result<CallId, std::string> RemoteObject::sendCall(TransportMode mode,
                                                   ObjectOwnerId ownerId,
                                                   ObjectId receiverId,
                                                   MemberHash id,
                                                   MemBlockPtr&& args,
                                                   const NoteCallFunc& noteCall) const
{

  if (info_.sendCallFunc)
  {
    CallId noted = 0U;
    const NoteCallFunc noteAndRemember = [&](CallId callId)
    {
      noted = callId;
      noteCall(callId);
    };

    try
    {
      return info_.sendCallFunc(mode, ownerId, receiverId, id, std::move(args), noteAndRemember);
    }
    catch (...)
    {
      // the caller hears of it here, and no answer will come
      PendingResponseContainerType::node_type unsent;
      {
        MutexLock pendingResponsesLock(pendingResponsesMutex_);
        unsent = pendingResponses_.extract(noted);
      }
      throw;
    }
  }
  return Err(std::string("invalidated transport"));
}

void RemoteObject::cancelPendingCalls() { endPendingCalls("connection lost"); }

void RemoteObject::endPendingCalls(const std::string& why)
{
  PendingResponseContainerType cancelled;
  {
    MutexLock lock(pendingResponsesMutex_);
    cancelled.swap(pendingResponses_);
  }

  for (auto& [id, callback]: cancelled)
  {
    MethodResponseData responseData {};
    responseData.callId = id;
    responseData.result = RemoteCallResult::runtimeError;
    responseData.error = why;

    // this will put this response in the caller's work queue
    callback(std::move(responseData));
  }
}

}  // namespace sen::impl
