// === calls.cpp =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "calls.h"

#include "sen/c/glue.h"
#include "sen/c/sen.h"

// implementation
#include "counts.h"
#include "handles.h"
#include "held_handles.h"
#include "last_error.h"
#include "objects.h"
#include "owned.h"
#include "packages.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/callable.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/detail/proxy_object.h"
#include "sen/core/obj/detail/remote_object.h"
#include "sen/core/obj/object.h"
#include "sen/kernel/component_api.h"

// std
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <utility>
#include <variant>

namespace sen::c::impl
{

void CallRecord::complete(const Completion& completion)
{
  if (!pending_)
  {
    return;
  }
  pending_ = false;
  recorded_.reset();
  // A withhold from any thread either comes first and on_done never runs, or comes while it runs and is refused.
  Delivery expected = Delivery::open;
  if (onDone_ != nullptr && delivery_.compare_exchange_strong(expected, Delivery::delivering))
  {
    clearLastError();
    const RunnerMark mark(owner_->kind() == OwnerKind::pipelineObject);
    onDone_(user_,
            handle(),
            static_cast<int32_t>(completion.outcome),
            completion.result.data(),
            completion.result.size(),
            completion.message.c_str());
    delivery_.store(Delivery::delivered);
  }
  retire();
}

void CallRecord::retire()
{
  pending_ = false;
  invalidateHandle();
  freeUserOnce(userFree_, user_);
  std::ignore = dropOwner(completionOwns);
}

bool CallRecord::deliverRecorded()
{
  if (!recorded_.has_value())
  {
    return false;
  }
  const Completion completion = std::move(*recorded_);
  recorded_.reset();
  complete(completion);
  return true;
}

void CallRecord::disownUser() noexcept
{
  if (userFree_ != nullptr)
  {
    userFree_ = nullptr;
    counts().heldUsers.fetch_sub(1U);
  }
}

bool CallRecord::releaseByCaller() { return dropOwner(callerOwns); }

bool CallRecord::dropOwner(uint8_t owner)
{
  const auto others = static_cast<uint8_t>(~owner);
  const uint8_t before = owners_.fetch_and(others);
  if ((before & owner) == 0U)
  {
    return false;
  }
  const auto after = static_cast<uint8_t>(before & others);
  if (after == callerOwns)
  {
    counts().detachedHandles.fetch_add(1U);  // completed, the caller's alone: a detached handle until its release
  }
  else if (before == callerOwns)
  {
    counts().detachedHandles.fetch_sub(1U);
  }
  if (after == 0U)
  {
    delete this;  // NOLINT(cppcoreguidelines-owning-memory)
  }
  return true;
}

Completion completionOf(const std::exception_ptr& error, sen_call_outcome otherwise)
{
  Completion completion;
  try
  {
    std::rethrow_exception(error);
  }
  catch (const sen::MethodCallError& err)
  {
    switch (err.getReason())
    {
      case sen::MethodCallErrorReason::objectNoLongerExists:
        completion.outcome = SEN_CALL_OBJECT_GONE;
        break;
      case sen::MethodCallErrorReason::connectionLost:
        completion.outcome = SEN_CALL_CONNECTION_LOST;
        break;
      case sen::MethodCallErrorReason::objectRemoved:
        completion.outcome = SEN_CALL_OBJECT_GONE;
        break;
    }
    completion.message = err.what();
  }
  catch (const std::exception& err)
  {
    completion.outcome = otherwise;
    completion.message = err.what();
  }
  catch (...)
  {
    completion.outcome = otherwise;
    completion.message = "an exception of an unknown type";
  }
  return completion;
}

}  // namespace sen::c::impl

//--------------------------------------------------------------------------------------------------------------
// The entries
//--------------------------------------------------------------------------------------------------------------

namespace
{

using sen::c::impl::CallExpiry;
using sen::c::impl::CallRecord;
using sen::c::impl::Completion;
using sen::c::impl::fail;
using sen::c::impl::guard;
using sen::c::impl::LinkedClass;
using sen::c::impl::ObjectOwner;
using sen::c::impl::ObjectRecord;

/// The class a call's id is resolved against: the writer's schema for a remote proxy that carries one, else
/// the object's own class.
[[nodiscard]] const sen::ClassType& dispatchClassOf(const sen::Object& object)
{
  if (const auto* proxy = object.asProxyObject(); proxy != nullptr)
  {
    if (const auto* remote = proxy->asRemoteObject(); remote != nullptr)
    {
      if (const auto schema = remote->getWriterSchema(); schema.has_value())
      {
        return **schema;
      }
    }
  }
  return *object.getClass();
}

/// The deadline's checks and its expiry on the owner's clock, or nothing for none named. An owner with no clock yet
/// has the timeout start at its first sweep.
[[nodiscard]] sen_status expiryOf(const sen_deadline* deadline, ObjectOwner& owner, CallExpiry& out)
{
  out = {};
  if (deadline == nullptr)
  {
    return SEN_OK;
  }
  if (deadline->size != sizeof(sen_deadline))
  {
    return fail(SEN_E_INVALID_ARGUMENT, "deadline.size is not this library's sizeof(sen_deadline)");
  }
  if (deadline->timeout_ns <= 0)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "a deadline is a positive duration");
  }
  const sen::Duration timeout {std::chrono::nanoseconds(deadline->timeout_ns)};
  if (sen::kernel::RunApi* run = owner.runApi(); run != nullptr)
  {
    out.at = run->getTime() + timeout;
  }
  else
  {
    out.fromFirstSweep = timeout;
  }
  return SEN_OK;
}

/// The glue a call goes through (see nearestLinked). nullptr sends it by name, as for no glue linked, a method only a
/// writer's subclass declares, or a property's getter or setter, which no caller declares.
[[nodiscard]] const LinkedClass* typedCallOf(ObjectRecord& record, const sen::Method& method)
{
  if (!std::holds_alternative<sen::NonPropertyRelated>(method.getPropertyRelation()))
  {
    return nullptr;
  }
  return record.owner().linkedPaths().find(
    record.object().getClass(), method.getId().get(), sen::c::impl::GluePath::call);
}

/// A call whose entry fails: out of the table, both owners dropped, and its user given back to the binding (see
/// sen_free_fn in sen.h).
void abandon(CallRecord* entry)
{
  entry->owner().heldHandles().removePendingCall(entry);
  entry->disownUser();
  entry->retire();
  std::ignore = entry->releaseByCaller();
}

/// One value's bare encoding read into a Var; the bytes must be exactly consumed by the arguments together.
[[nodiscard]] bool readArgument(sen::InputStream& in, const sen::Type& type, sen::Var& out)
{
  try
  {
    sen::impl::readFromStream(out, in, type);
    return true;
  }
  catch (const std::exception&)
  {
    return false;
  }
}

/// Whether the bytes are exactly the method's arguments by Sen's own reader, which applies no range: after the glue's
/// typed read refused them, it tells a value refused from bytes that are not the arguments.
[[nodiscard]] bool decodesAsArguments(const sen::Method& method, const uint8_t* args, size_t argsLen)
{
  sen::InputStream in(sen::Span<const uint8_t>(args, argsLen));
  for (const auto& arg: method.getArgs())
  {
    sen::Var value;
    if (!readArgument(in, *arg.type, value))
    {
      return false;
    }
  }
  return in.atEnd();
}

/// What sen_object_call and sen_object_request share once the method and the arguments are known: the pending call,
/// its callback, the call into Sen.
[[nodiscard]] sen_status invoke(ObjectRecord& object,
                                const sen::Method& method,
                                sen::VarList&& args,
                                const CallExpiry& expiry,
                                sen_call_outcome failureOutcome,
                                sen_call_done_fn onDone,
                                void* user,
                                sen_free_fn userFree,
                                sen_call* out)
{
  ObjectOwner& owner = object.owner();
  auto* entry = new CallRecord(owner, onDone, user, userFree);  // NOLINT(cppcoreguidelines-owning-memory)
  sen::c::impl::holdUser(userFree);
  entry->setExpiry(expiry);
  owner.heldHandles().addPendingCall(entry);

  const sen::ConstTypeHandle<> returnType = method.getReturnType();
  sen::MethodCallback<sen::Var> callback(
    owner.kernelApi()->getWorkQueue(),
    [entry, returnType, failureOutcome](const sen::MethodCallInfo&, const sen::MethodResult<sen::Var>& result)
    {
      if (!entry->isPending())
      {
        return;  // completed or retired by the sweep already; one completion per call
      }
      Completion completion;
      if (result.isOk())
      {
        completion.outcome = SEN_CALL_OK;
        if (!returnType->isVoidType())
        {
          try
          {
            sen::ResizableBufferWriter writer(completion.result);
            sen::OutputStream stream(writer);
            sen::impl::writeToStream(result.getValue(), stream, *returnType);
          }
          catch (const std::exception& err)
          {
            completion = Completion {};
            completion.outcome = SEN_CALL_BODY_THREW;
            completion.message = err.what();
          }
        }
      }
      else
      {
        completion = sen::c::impl::completionOf(result.getError(), failureOutcome);
      }
      if (entry->isInsideCall())
      {
        entry->record(std::move(completion));
        return;
      }
      entry->owner().heldHandles().removePendingCall(entry);
      entry->complete(completion);
    });
  entry->keepHandle(callback);

  entry->enterCall();
  try
  {
    // The object is const to this library; Sen's reflection entry is not, and a call changes nothing of the proxy.
    const_cast<sen::Object&>(object.object()).invokeUntyped(&method, args, std::move(callback));  // NOLINT
  }
  catch (const std::exception& err)
  {
    entry->leaveCall();
    abandon(entry);
    return fail(SEN_E_INTERNAL, err.what());
  }
  entry->leaveCall();

  *out = entry->handle();
  sen::c::impl::clearLastError();
  return SEN_OK;
}

/// A call through the glue's generated interface: the glue reads the arguments and hands Sen a typed callback,
/// whose answer reaches the pending call as a by-name call's does, an error's kind kept.
[[nodiscard]] sen_status invokeTyped(ObjectRecord& object,
                                     const LinkedClass& linked,
                                     const sen::Method& method,
                                     uint32_t methodId,
                                     const uint8_t* args,
                                     size_t argsLen,
                                     const CallExpiry& expiry,
                                     sen_call_done_fn onDone,
                                     void* user,
                                     sen_free_fn userFree,
                                     sen_call* out)
{
  ObjectOwner& owner = object.owner();
  auto* entry = new CallRecord(owner, onDone, user, userFree);  // NOLINT(cppcoreguidelines-owning-memory)
  sen::c::impl::holdUser(userFree);
  entry->setExpiry(expiry);
  owner.heldHandles().addPendingCall(entry);

  sen::c::GlueAnswerFn answer = [entry](sen::c::GlueAnswer&& given)
  {
    if (!entry->isPending())
    {
      return;  // completed or retired by the sweep already; one completion per call
    }
    Completion completion;
    if (given.error == nullptr)
    {
      completion.outcome = SEN_CALL_OK;
      completion.result = std::move(given.result);
    }
    else
    {
      completion = sen::c::impl::completionOf(given.error, SEN_CALL_BODY_THREW);
    }
    if (entry->isInsideCall())
    {
      entry->record(std::move(completion));
      return;
    }
    entry->owner().heldHandles().removePendingCall(entry);
    entry->complete(completion);
  };

  std::optional<sen::impl::CallbackBase> handle;
  std::string why;
  sen::InputStream in(sen::Span<const uint8_t>(args, argsLen));
  bool sent = false;
  entry->enterCall();
  try
  {
    // The object is const to this library; the generated interface's methods are not, and a call changes nothing of it.
    sent = linked.call(const_cast<sen::Object&>(object.object()),  // NOLINT
                       methodId,
                       in,
                       owner.kernelApi()->getWorkQueue(),
                       std::move(answer),
                       handle,
                       why);
  }
  catch (const std::exception& err)
  {
    entry->leaveCall();
    if (handle.has_value())
    {
      entry->keepHandle(*handle);  // so a callback Sen may hold already is invalidated with the entry
    }
    abandon(entry);
    return fail(SEN_E_INTERNAL, err.what());
  }
  entry->leaveCall();

  if (!sent)
  {
    abandon(entry);
    // Bytes Sen's own reader takes whole are the arguments, and the glue's typed read refused one of their values,
    // as a quantity's range does: a refusal with the type's text, as staging a property answers.
    if (decodesAsArguments(method, args, argsLen))
    {
      return fail(SEN_E_REFUSED, why);
    }
    return fail(SEN_E_TYPE_MISMATCH, "the argument bytes do not decode as the method's arguments: " + why);
  }
  if (handle.has_value())
  {
    entry->keepHandle(*handle);
  }

  *out = entry->handle();
  sen::c::impl::clearLastError();
  return SEN_OK;
}

}  // namespace

extern "C"
{

sen_status sen_object_call(sen_object obj,
                           uint32_t method_id,
                           const uint8_t* args,
                           size_t args_len,
                           const sen_deadline* deadline,
                           sen_call_done_fn on_done,
                           void* user,
                           sen_free_fn user_free,
                           sen_call* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (obj == nullptr || out == nullptr || (args == nullptr && args_len != 0U))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "obj and out are required, and args when args_len is not zero");
      }
      *out = nullptr;
      ObjectRecord* record = sen::c::impl::toObjectRecord(obj);
      if (const sen_status checked = record->checkRunnerEntry(); checked != SEN_OK)
      {
        return checked;
      }
      if (const sen_status made = record->owner().checkMaker(); made != SEN_OK)
      {
        return made;
      }
      if (record->owner().heldHandles().isReleasing())
      {
        return fail(SEN_E_STATE, "the host is releasing what it holds, and starts no call");
      }
      if (sen::c::impl::insideAccepts())
      {
        return fail(SEN_E_STATE, "nothing is staged, called, subscribed or published from inside an accepts hook");
      }
      // Sen queues a call on an object never added where no runner drains it.
      if (const auto* state = record->owned(); state != nullptr && state->source == nullptr && !state->removed)
      {
        return fail(SEN_E_STATE, "an owned object answers calls and requests once it is published");
      }

      const sen::ClassType& klass = dispatchClassOf(record->object());
      const sen::Method* method = klass.searchMethodById(sen::MemberHash {method_id});
      if (method == nullptr)
      {
        return fail(SEN_E_NO_SUCH_MEMBER, "the object's class declares no method with that id");
      }
      if (method->getLocalOnly())
      {
        return fail(SEN_E_UNSUPPORTED, "a local method can only be called by its owner's own code");
      }

      CallExpiry expiry;
      if (const sen_status status = expiryOf(deadline, record->owner(), expiry); status != SEN_OK)
      {
        return status;
      }

      if (const LinkedClass* linked = typedCallOf(*record, *method); linked != nullptr)
      {
        return invokeTyped(*record, *linked, *method, method_id, args, args_len, expiry, on_done, user, user_free, out);
      }

      sen::VarList arguments;
      const auto metaArgs = method->getArgs();
      arguments.reserve(metaArgs.size());
      sen::InputStream in(sen::Span<const uint8_t>(args, args_len));
      for (const auto& arg: metaArgs)
      {
        sen::Var value;
        if (!readArgument(in, *arg.type, value))
        {
          return fail(SEN_E_TYPE_MISMATCH, "the argument bytes do not decode as the method's arguments");
        }
        arguments.push_back(std::move(value));
      }
      if (!in.atEnd())
      {
        return fail(SEN_E_TYPE_MISMATCH, "bytes are left over after the method's last argument");
      }

      const sen_status status =
        invoke(*record, *method, std::move(arguments), expiry, SEN_CALL_BODY_THREW, on_done, user, user_free, out);
      if (status == SEN_OK)
      {
        sen::c::impl::counts().byNameUses.fetch_add(1U);
      }
      return status;
    });
}

sen_status sen_object_request(sen_object obj,
                              uint32_t property_id,
                              const uint8_t* value,
                              size_t value_len,
                              const sen_deadline* deadline,
                              sen_call_done_fn on_done,
                              void* user,
                              sen_free_fn user_free,
                              sen_call* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (obj == nullptr || out == nullptr || (value == nullptr && value_len != 0U))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "obj and out are required, and value when value_len is not zero");
      }
      *out = nullptr;
      ObjectRecord* record = sen::c::impl::toObjectRecord(obj);
      if (const sen_status checked = record->checkRunnerEntry(); checked != SEN_OK)
      {
        return checked;
      }
      if (const sen_status made = record->owner().checkMaker(); made != SEN_OK)
      {
        return made;
      }
      if (record->owner().heldHandles().isReleasing())
      {
        return fail(SEN_E_STATE, "the host is releasing what it holds, and starts no call");
      }
      if (sen::c::impl::insideAccepts())
      {
        return fail(SEN_E_STATE, "nothing is staged, called, subscribed or published from inside an accepts hook");
      }
      // Sen queues a call on an object never added where no runner drains it.
      if (const auto* state = record->owned(); state != nullptr && state->source == nullptr && !state->removed)
      {
        return fail(SEN_E_STATE, "an owned object answers calls and requests once it is published");
      }

      const sen::ClassType& klass = dispatchClassOf(record->object());
      const sen::Property* property = klass.searchPropertyById(sen::MemberHash {property_id});
      if (property == nullptr)
      {
        return fail(SEN_E_NO_SUCH_MEMBER, "the object's class declares no property with that id");
      }
      if (property->getCategory() != sen::PropertyCategory::dynamicRW)
      {
        return fail(SEN_E_UNSUPPORTED, "only a writable property takes a request");
      }

      CallExpiry expiry;
      if (const sen_status status = expiryOf(deadline, record->owner(), expiry); status != SEN_OK)
      {
        return status;
      }

      sen::VarList arguments;
      sen::Var decoded;
      sen::InputStream in(sen::Span<const uint8_t>(value, value_len));
      if (!readArgument(in, *property->getType(), decoded) || !in.atEnd())
      {
        return fail(SEN_E_TYPE_MISMATCH, "the value bytes do not decode as the property's type");
      }
      arguments.push_back(std::move(decoded));

      return invoke(*record,
                    property->getSetterMethod(),
                    std::move(arguments),
                    expiry,
                    SEN_CALL_REFUSED,
                    on_done,
                    user,
                    user_free,
                    out);
    });
}

sen_status sen_call_withhold_completion(sen_call call)
{
  return guard(
    [&]() -> sen_status
    {
      if (call == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "call is required");
      }
      if (!sen::c::impl::toCallRecord(call)->withhold())
      {
        return fail(SEN_E_STATE, "a completion cannot withhold the call it is delivering");
      }
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_call_release(sen_call call)
{
  return guard(
    [&]() -> sen_status
    {
      if (call == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "call is required");
      }
      if (!sen::c::impl::toCallRecord(call)->releaseByCaller())
      {
        return fail(SEN_E_STATE, "the call was already released");
      }
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
