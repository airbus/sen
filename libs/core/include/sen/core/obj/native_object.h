// === native_object.h =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_CORE_OBJ_NATIVE_OBJECT_H
#define SEN_CORE_OBJ_NATIVE_OBJECT_H

// sen
#include "sen/core/base/class_helpers.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/move_only_function.h"
#include "sen/core/base/result.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/detail/class_levels.h"
#include "sen/core/obj/detail/event_buffer.h"
#include "sen/core/obj/detail/native_object_impl.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/object.h"

// std
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace sen
{

/// \addtogroup obj
/// @{

namespace impl
{

/// Ranks the two overloads of keepsDefaultUpdate: the one that names `&T::update` first.
struct UpdateNotNamed
{
};

struct UpdateNamed: UpdateNotNamed
{
};

template <typename T>
constexpr auto keepsDefaultUpdate(UpdateNamed /*tag*/) noexcept -> decltype(static_cast<void>(&T::update), true)
{
  return std::is_same_v<decltype(&T::update), void (NativeObject::*)(kernel::RunApi&)>;
}

template <typename T>
constexpr bool keepsDefaultUpdate(UpdateNotNamed /*tag*/) noexcept
{
  return false;
}

/// True when `T` does not override NativeObject::update(). False when `&T::update` cannot be named here, as when it is
/// protected or overloaded.
template <typename T>
struct KeepsDefaultUpdate: std::bool_constant<keepsDefaultUpdate<T>(UpdateNamed {})>
{
};

}  // namespace impl

using StreamCall = sen::std_util::move_only_function<void(OutputStream&)>;
using VariantCall = sen::std_util::move_only_function<void(Var&)>;
using StreamCallForwarder = sen::std_util::move_only_function<void(StreamCall&&)>;
using VariantCallForwarder = sen::std_util::move_only_function<void(VariantCall&&)>;

/// An object instantiated in this process.
/// This is the base class for all user-implemented objects.
class SEN_EXPORT NativeObject: public Object
{
  SEN_NOCOPY_NOMOVE(NativeObject)

public:
  ~NativeObject() override;

public:
  /// Implement this function to react to the fact that the object
  /// has been created and registered into the execution context.
  virtual void registered(kernel::RegistrationApi& api);

  /// Implement this function to perform changes to your object state
  /// or interactions with other objects. This method is typically
  /// called in an execution loop. Does nothing by default.
  virtual void update(kernel::RunApi& runApi);

  /// True if update() needs to be called for this object. Asked once, when the object is added.
  /// Not asked when Sen knows at compile time that the class does not override update(). A class that declares
  /// `using NativeObject::update;` counts as one that does not.
  [[nodiscard]] virtual bool needsUpdate() const noexcept { return true; }

  /// Notes whether `T`, the object's own class, overrides update(). Called by Sen.
  template <typename T>
  void senImplNoteOwnClass() noexcept
  {
    keepsDefaultUpdate_.store(impl::KeepsDefaultUpdate<T>::value, std::memory_order_relaxed);
  }

  /// Implement this function to react to the fact that the object
  /// has been unregistered from the execution context.
  virtual void unregistered(kernel::RegistrationApi& api);

  /// True if preUpdate and postUpdate needs to be called for this object.
  /// Defaults to false.
  [[nodiscard]] virtual bool needsPreDrainOrPreCommit() const noexcept { return false; }

  /// Implement this function if you need to perform some action before
  /// the draining inputs the component where the object lives. The
  /// needsPreDrainOrPreCommit() function should return true for this
  /// function to be called.
  virtual void preDrain() {}

  /// Implement this function if you need to perform some action before
  /// the commit is called in the component where the object lives. The
  /// needsPreDrainOrPreCommit() function should return true for this
  /// function to be called.
  virtual void preCommit() {}

  /// Untyped version of the setNext family of methods that get generated by subclasses.
  void setNextPropertyUntyped(const Property* property, const Var& value);

  /// Untyped version of the getNext family of methods that get generated by subclasses.
  [[nodiscard]] Var getNextPropertyUntyped(const Property* property) const;

public:  // implements Object
  [[nodiscard]] ObjectId getId() const noexcept final;
  [[nodiscard]] const std::string& getName() const noexcept final;
  [[nodiscard]] Var getPropertyUntyped(const Property* prop) const final;
  [[nodiscard]] NativeObject* asNativeObject() noexcept final;
  [[nodiscard]] const NativeObject* asNativeObject() const noexcept final;
  [[nodiscard]] const std::string& getLocalName() const noexcept final;
  [[nodiscard]] TimeStamp getLastCommitTime() const noexcept override;
  [[nodiscard]] ConnectionGuard onEventUntyped(const Event* ev, EventCallback<VarList>&& callback) final;
  void invokeUntyped(const Method* method, const VarList& args, MethodCallback<Var>&& onDone) final;
  [[nodiscard]] ConnectionGuard onPropertyChangedUntyped(const Property* prop, EventCallback<VarList>&& callback) final;

protected:
  explicit NativeObject(const std::string& name);
  void commit(TimeStamp time);

protected:  // provided by the generated code
  [[nodiscard]] virtual Var senImplGetPropertyImpl(MemberHash propertyId) const = 0;
  virtual void senImplSetNextPropertyUntyped(MemberHash propertyId, const Var& value) = 0;
  [[nodiscard]] virtual Var senImplGetNextPropertyUntyped(MemberHash propertyId) const = 0;
  [[nodiscard]] uint32_t senImplComputeMaxReliableSerializedPropertySize() const
  {
    auto readLock = createReaderLock();
    return senImplComputeMaxReliableSerializedPropertySizeImpl();
  }
  virtual void senImplCommitImpl(TimeStamp time) = 0;
  virtual void senImplWriteChangedPropertiesToStream(OutputStream& confirmed,
                                                     impl::BufferProvider uni,
                                                     impl::BufferProvider multi) = 0;
  virtual void senImplStreamCall(MemberHash methodId, InputStream& in, StreamCallForwarder&& fwd) = 0;
  virtual void senImplVariantCall(MemberHash methodId, const VarList& args, VariantCallForwarder&& fwd) = 0;

  [[nodiscard]] virtual impl::FieldValueGetter senImplGetFieldValueGetter(MemberHash propertyId,
                                                                          Span<uint16_t> fields) const = 0;

private:
  [[nodiscard]] virtual uint32_t senImplComputeMaxReliableSerializedPropertySizeImpl() const = 0;

protected:  // called by the generated code
  [[nodiscard]] ConnId senImplMakeConnectionId() noexcept;

  void senImplRemoveUntypedConnection(ConnId id, MemberHash memberHash) override;

  /// Queues a call to a method for future execution (non-const version).
  template <typename R, typename... Args, typename F, class C>
  inline void senImplAsyncCall(C* instance, MethodCallback<R>&& callback, F&& f, bool forcePush, Args... args);

  /// Queues a call to a method for future execution (const version).
  template <typename R, typename... Args, typename F, class C>
  inline void senImplAsyncCall(const C* instance, MethodCallback<R>&& callback, F&& f, bool forcePush, Args... args)
    const;

  /// Queues a call to a method using a variant-based approach.
  void senImplAsyncCall(const Method* method, const VarList& args, MethodCallback<Var>&& callback);

  /// Queues a call to a method for future execution with deferred semantics (non-const version).
  template <typename R, typename... Args, typename F, class C>
  inline void senImplAsyncDeferredCall(C* instance, MethodCallback<R>&& callback, F&& f, bool forcePush, Args... args);

  /// Tries to get a result from the future, queuing back the check until timed out
  template <typename R>
  static inline void tryToGetResult(std::shared_ptr<std::future<R>> future,
                                    MethodCallback<R>&& callback,
                                    bool forcePush);

  /// Helper to call eventBuffer.produce() with our data
  template <typename... T>
  inline void senImplProduceEvent(impl::EventBuffer<T...>& eventBuffer,
                                  Emit emissionMode,
                                  MemberHash eventId,
                                  TransportMode transportMode,
                                  bool addToTransportQueue,
                                  MaybeRef<T>... args);

  /// Called by EventBuffer when emitting an event
  void senImplEventEmitted(MemberHash id, std::function<VarList()>&& argsGetter, const EventInfo& info) final;

  /// Queues a function (no specific task) into the work queue.
  void addWorkToQueue(sen::std_util::move_only_function<void()>&& call, bool forcePush) const;

  /// Notes that the next commit changes values, of whatever classes. Called under the writer lock.
  void senImplNoteNextValueSet() noexcept { nextChangedLevels_ = impl::allClassLevels; }

  [[nodiscard]] impl::SerializableEventQueue* getOutputEventQueue() noexcept;

private:
  void setLocalPrefix(std::string_view localPrefix) noexcept;

  /// Called by the execution environment, replaces the queues
  /// the object uses to postpone pending work.
  void setQueues(impl::WorkQueue* workQueue, impl::SerializableEventQueue* eventQueue) noexcept;

  /// The classes that the commits with changes after the given one changed. Called under the reader lock.
  [[nodiscard]] impl::ClassLevels getClassLevelsChangedSince(std::uint64_t commitWithChanges) const noexcept;

  /// Whether somebody runs the work of this object. Nobody does once it is taken off.
  [[nodiscard]] bool hasWorkQueue() const noexcept;

  /// This method gets called by the kernel runner when the object gets registered.
  /// The object will carry this registration time until it gets unregistered.
  void setRegistrationTime(TimeStamp time) noexcept { registrationTime_ = time; }

  /// The time set by the runner at the point of registration.
  [[nodiscard]] TimeStamp getRegistrationTime() const noexcept { return registrationTime_; }

private:
  template <typename... T>
  friend class impl::EventBuffer;

  struct EventCallbackData
  {
    uint32_t id;
    std::shared_ptr<EventCallback<VarList>> callback;
  };

  using EventCallbackList = std::vector<EventCallbackData>;

  struct EventCallbackInfo
  {
    EventCallbackList list;
    TransportMode transportMode;
  };

  using EventCallbackMap = std::unordered_map<MemberHash, EventCallbackInfo>;

protected:
  /// Locks the object to set a value, and notes that the next commit changes one in the given classes.
  [[nodiscard]] std::lock_guard<std::shared_mutex> createWriterLock(
    impl::ClassLevels levels = impl::allClassLevels) const
  {
    dataAccessMutex_.lock();
    nextChangedLevels_ |= levels;
    return {dataAccessMutex_, std::adopt_lock};
  }

  [[nodiscard]] std::shared_lock<std::shared_mutex> createReaderLock() const
  {
    return std::shared_lock(dataAccessMutex_);
  }

private:  // access to the kernel and generated proxies
  friend class impl::NativeObjectProxy;
  friend class impl::FilteredProvider;
  friend class kernel::impl::RemoteParticipant;
  friend class kernel::impl::LocalParticipant;
  friend class kernel::impl::Runner;
  friend class kernel::impl::ObjectUpdate;
  friend class NativeObjectTestAccess;
  friend class kernel::PipelineComponent;
  friend impl::WorkQueue* impl::getWorkQueue(NativeObject* object) noexcept;

private:
  mutable std::atomic<impl::WorkQueue*> workQueue_;
  mutable std::atomic<impl::SerializableEventQueue*> outputEventQueue_;
  mutable impl::WorkQueue postCommitEvents_;
  TimeStamp lastCommitTime_;
  // Number of commits that changed a value. Guarded by dataAccessMutex_.
  std::uint64_t commitsWithChanges_ = 0U;
  // For each of the last commits that changed a value, the classes it changed. Guarded by dataAccessMutex_.
  std::array<impl::ClassLevels, 4U> changedLevels_ {};
  mutable std::shared_mutex dataAccessMutex_;
  ObjectId id_;
  // The classes with a value that the next commit changes. Guarded by dataAccessMutex_.
  mutable impl::ClassLevels nextChangedLevels_ = 0U;
  // Set by senImplNoteOwnClass().
  std::atomic_bool keepsDefaultUpdate_ = false;
  std::string name_;
  std::string localName_;
  std::atomic_uint32_t nextConnection_ = 1U;
  std::unique_ptr<EventCallbackMap> eventCallbacks_;
  std::recursive_mutex eventCallbacksMutex_;
  TimeStamp registrationTime_;
};

/// @}

//----------------------------------------------------------------------------------------------------------------------
// Inline implementation
//----------------------------------------------------------------------------------------------------------------------

namespace impl
{
inline WorkQueue* getWorkQueue(NativeObject* object) noexcept { return object->workQueue_.load(); }

//--------------------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------------------

template <typename R, typename... Args, typename F, class C>
[[nodiscard]] inline MethodResult<R> executeCallWithArgs(C instance, F&& f, const Args&... args) noexcept
{
  try
  {
    if constexpr (std::is_void_v<R>)
    {
      (*instance.*f)(args...);
      return ::sen::Ok();
    }
    else
    {
      return ::sen::Ok((*instance.*f)(args...));
    }
  }
  catch (...)
  {
    return ::sen::Err(std::current_exception());
  }
}

template <typename R, typename... Args, typename F, class C>
[[nodiscard]] inline std::exception_ptr executeDeferredCallWithArgs(C instance,
                                                                    F&& f,
                                                                    std::promise<R> promise,
                                                                    const Args&... args) noexcept
{
  try
  {
    (*instance.*f)(args..., std::move(promise));
    return nullptr;
  }
  catch (...)
  {
    return std::current_exception();
  }
}

}  // namespace impl

template <typename R, typename... Args, typename F, class C>
void NativeObject::senImplAsyncCall(C* instance, MethodCallback<R>&& callback, F&& f, bool forcePush, Args... args)
{
  // add work to our queue. Our runner will execute it during the drain stage. If the caller provided a callback,
  // then we need to provide the result and ensure that the caller executes the callback in its own execution context.
  addWorkToQueue(
    [instance,
     forcePush,
     args...,
     func = std::forward<F>(f),
     responseCallback = std::move(callback),
     us = weak_from_this()]() mutable
    {
      // try to execute the call on us, but first check if we have been deleted in the meantime
      if (us.expired())
      {
        if (auto callbackLock = responseCallback.lock(); callbackLock.isValid())
        {
          auto err = MethodResult<R> {Err(std::make_exception_ptr(std::runtime_error("object no longer exists")))};
          auto work = [rcb = std::move(responseCallback), err = std::move(err)]() mutable { rcb.invoke({}, err); };
          callbackLock.pushAnswer(std::move(work), forcePush);
        }
      }
      else
      {
        auto result = impl::executeCallWithArgs<R, Args...>(instance, std::move(func), args...);  // NOLINT
        if (auto callbackLock = responseCallback.lock(); callbackLock.isValid())
        {
          auto work = [ret = std::move(result), rcb = std::move(responseCallback)]() mutable { rcb.invoke({}, ret); };
          callbackLock.pushAnswer(std::move(work), forcePush);
        }
      }
    },
    forcePush);
}

inline void NativeObject::invokeUntyped(const Method* method, const VarList& args, MethodCallback<Var>&& onDone)
{
  senImplAsyncCall(method, args, std::move(onDone));
}

// add work to our queue. Our runner will execute it during the drain stage. If the caller provided a callback,
// then we need to provide the result and ensure that the caller executes the callback in its own execution context.
template <typename R, typename... Args, typename F, class C>
void NativeObject::senImplAsyncCall(const C* instance,
                                    MethodCallback<R>&& callback,
                                    F&& f,
                                    bool forcePush,
                                    Args... args) const
{
  addWorkToQueue(
    [instance,
     forcePush,
     args...,
     func = std::forward<F>(f),
     responseCallback = std::move(callback),
     us = weak_from_this()]() mutable
    {
      if (us.expired())
      {
        if (auto callbackLock = responseCallback.lock(); callbackLock.isValid())
        {
          auto err = MethodResult<R> {Err(std::make_exception_ptr(std::runtime_error("object no longer exists")))};
          auto work = [rcb = std::move(responseCallback), err = std::move(err)]() mutable { rcb.invoke({}, err); };
          callbackLock.pushAnswer(std::move(work), forcePush);
        }
      }
      else
      {
        auto result = impl::executeCallWithArgs<R, Args...>(instance, std::move(func), args...);
        if (auto callbackLock = responseCallback.lock(); callbackLock.isValid())
        {
          auto work = [ret = std::move(result), rcb = std::move(responseCallback)]() mutable { rcb.invoke({}, ret); };
          callbackLock.pushAnswer(std::move(work), forcePush);
        }
      }
    },
    forcePush);
}

template <typename R, typename... Args, typename F, class C>
void NativeObject::senImplAsyncDeferredCall(C* instance,
                                            MethodCallback<R>&& callback,
                                            F&& f,
                                            bool forcePush,
                                            Args... args)
{
  addWorkToQueue(
    [instance,
     forcePush,
     args...,
     func = std::forward<F>(f),
     responseCallback = std::move(callback),
     us = weak_from_this()]() mutable
    {
      if (us.expired())
      {
        if (auto callbackLock = responseCallback.lock(); callbackLock.isValid())
        {
          auto err = MethodResult<R> {Err(std::make_exception_ptr(std::runtime_error("object no longer exists")))};
          auto work = [err = std::move(err), rcb = std::move(responseCallback)]() mutable { rcb.invoke({}, err); };
          callbackLock.pushAnswer(std::move(work), forcePush);
        }
      }
      else
      {
        std::promise<R> promise;
        auto future = std::make_shared<std::future<R>>(promise.get_future());
        auto exceptionPtr = impl::executeDeferredCallWithArgs(instance, func, std::move(promise), args...);

        if (auto callbackLock = responseCallback.lock(); callbackLock.isValid())
        {
          if (exceptionPtr)
          {
            auto err = MethodResult<R> {::sen::Err(exceptionPtr)};
            auto work = [err = std::move(err), rcb = std::move(responseCallback)]() mutable { rcb.invoke({}, err); };
            callbackLock.pushAnswer(std::move(work), forcePush);
          }
          else
          {
            callbackLock.pushAnswer([fut = std::move(future), cb = std::move(responseCallback), forcePush]() mutable
                                    { tryToGetResult<R>(std::move(fut), std::move(cb), forcePush); },
                                    forcePush);
          }
        }
      }
    },
    forcePush);
}

template <typename R>
void NativeObject::tryToGetResult(std::shared_ptr<std::future<R>> future, MethodCallback<R>&& callback, bool forcePush)
{
  if (!future->valid())
  {
    // if the future is not valid, keep trying to get the result
    if (auto callbackLock = callback.lock(); callbackLock.isValid())
    {
      callbackLock.pushAnswer([fut = std::move(future), cb = std::move(callback), forcePush]() mutable
                              { tryToGetResult<R>(std::move(fut), std::move(cb), forcePush); },
                              forcePush);
    }
  }
  else
  {
    // poll the future
    auto status = future->wait_for(std::chrono::microseconds(0));

    // check the status
    try
    {
      switch (status)
      {
        case std::future_status::deferred:
        {
          if constexpr (std::is_same_v<R, void>)
          {
            future->get();
            callback.invoke({}, Ok());
          }
          else
          {
            callback.invoke({}, Ok(future->get()));
          }
        }
        break;
        case std::future_status::ready:
        {
          if constexpr (std::is_same_v<R, void>)
          {
            future->get();
            callback.invoke({}, Ok());
          }
          else
          {
            auto value = future->get();
            callback.invoke({}, Ok(value));
          }
        }
        break;
        case std::future_status::timeout:
        {
          // keep trying
          if (auto callbackLock = callback.lock(); callbackLock.isValid())
          {
            callbackLock.pushAnswer([fut = std::move(future), cb = std::move(callback), forcePush]() mutable
                                    { tryToGetResult<R>(std::move(fut), std::move(cb), forcePush); },
                                    forcePush);
          }
        }
        break;
        default:
          break;
      }
    }
    catch (...)
    {
      callback.invoke({}, Err(std::current_exception()));
    }
  }
}

template <typename... T>
void NativeObject::senImplProduceEvent(impl::EventBuffer<T...>& eventBuffer,
                                       Emit emissionMode,
                                       MemberHash eventId,
                                       TransportMode transportMode,
                                       bool addToTransportQueue,
                                       MaybeRef<T>... args)
{
  eventBuffer.produce(emissionMode,
                      eventId,
                      &lastCommitTime_,
                      id_,
                      transportMode,
                      addToTransportQueue,
                      outputEventQueue_.load(),
                      &postCommitEvents_,
                      this,
                      args...);
}

}  // namespace sen

#endif  // SEN_CORE_OBJ_NATIVE_OBJECT_H
