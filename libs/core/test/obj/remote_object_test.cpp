// === remote_object_test.cpp ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/memory_block.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/result.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/callable.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/time_types.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/unit_registry.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/detail/event_buffer.h"
#include "sen/core/obj/detail/remote_object.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_provider.h"

// generated code
#include "stl/example_class.stl.h"

// google test
#include <gtest/gtest.h>

// spdlog
#include <spdlog/logger.h>
#include <spdlog/sinks/ringbuffer_sink.h>
#include <spdlog/spdlog.h>

// std
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

using sen::EventCallback;
using sen::MemberHash;
using sen::MethodCallback;
using sen::MethodResult;
using sen::TransportMode;
using sen::Var;
using sen::VarList;
using sen::impl::CallId;
using sen::impl::MethodResponseData;
using sen::impl::NoteCallFunc;
using sen::impl::RemoteCallResult;
using sen::impl::RemoteObjectInfo;
using sen::impl::WorkQueue;

namespace
{

class TestRemoteObject final: public example_class::ExampleClassRemoteProxy
{
public:
  using ExampleClassRemoteProxy::ExampleClassRemoteProxy;
  using RemoteObject::adaptAndMakeRemoteCall;
  using RemoteObject::checkMemberTypesInSyncInDetail;
  using RemoteObject::dispatchEventFromStream;
  using RemoteObject::invalidateTransport;
  using RemoteObject::makeRemoteCall;
  using RemoteObject::memberTypesInSync;
  using RemoteObject::propertyUpdatesReceived;
  using RemoteObject::readOrAdapt;
  using RemoteObject::responseReceived;
  using RemoteObject::sendCall;
  using RemoteObject::senImplEventEmitted;
  using RemoteObject::senImplRemoveUntypedConnection;
};

/// A network that takes every call, all with this ticket.
[[nodiscard]] sen::impl::SendCallFunc takeCallsAs(CallId ticket)
{
  return [ticket](TransportMode,
                  sen::ObjectOwnerId,
                  sen::ObjectId,
                  MemberHash,
                  const sen::MemBlockPtr&,
                  const NoteCallFunc& noteCall) -> sen::Result<CallId, std::string>
  {
    noteCall(ticket);
    return sen::Ok(ticket);
  };
}

/// Counts the drains that reach the generated code.
class DrainCountingRemoteObject final: public example_class::ExampleClassRemoteProxy
{
public:
  using ExampleClassRemoteProxy::ExampleClassRemoteProxy;
  using RemoteObject::drainInputsIfNeeded;
  using RemoteObject::propertyUpdatesReceived;

  void drainInputs() override
  {
    ++drainCount_;
    ExampleClassRemoteProxy::drainInputs();
  }

  [[nodiscard]] int getDrainCount() const noexcept { return drainCount_; }

private:
  int drainCount_ = 0;
};

/// The bytes of an update that sets prop2, as the owner sends them.
std::vector<uint8_t> makeProp2Update(uint32_t value)
{
  const auto* prop2 = example_class::ExampleClassInterface::meta().type()->searchPropertyByName("prop2");

  std::vector<uint8_t> payload;
  sen::ResizableBufferWriter writer(payload);
  sen::OutputStream out(writer);
  out.writeUInt32(prop2->getId().get());
  out.writeUInt32(4U);
  out.writeUInt32(value);
  return payload;
}

RemoteObjectInfo createTestInfo(WorkQueue* queue, sen::impl::SendCallFunc sendFunc = nullptr)
{
  return RemoteObjectInfo {example_class::ExampleClassInterface::meta(),
                           "TestObj",
                           sen::ObjectId {77U},
                           queue,
                           sendFunc ? std::move(sendFunc) : takeCallsAs(1U),
                           "localTestObj",
                           nullptr,
                           sen::ObjectOwnerId {1U},
                           {},
                           std::nullopt};
}

/// The class that the other program has, with only this method in it.
[[nodiscard]] sen::ConstTypeHandle<sen::ClassType> makeOtherVersion(
  const std::string& method,
  const std::vector<sen::Arg>& arguments,
  sen::ConstTypeHandle<> returnType = sen::VoidType::get())
{
  sen::CallableSpec callable;
  callable.name = method;
  callable.args = arguments;
  callable.transportMode = TransportMode::confirmed;
  sen::ClassSpec spec;
  spec.name = "OtherVersion";
  spec.qualifiedName = "pkg.OtherVersion";
  spec.methods.emplace_back(callable, std::move(returnType), sen::Constness::nonConstant, sen::NonPropertyRelated {});
  return sen::ClassType::make(spec);
}

}  // namespace

/// @test
/// Reports itself as remote with the identity given at construction, casts to both proxy and
/// remote object, and starts with no participant and no writer schema.
/// @requirements(SEN-351)
TEST(RemoteObject, IdentityAndPolymorphicCasts)
{
  WorkQueue queue(50, false);
  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));

  EXPECT_TRUE(obj->isRemote());
  EXPECT_EQ(obj->getId().get(), 77U);
  EXPECT_EQ(obj->getName(), "TestObj");
  EXPECT_EQ(obj->getLocalName(), "localTestObj");
  EXPECT_EQ(obj->getClass()->getName(), "ExampleClass");

  const TestRemoteObject* constObj = obj.get();
  EXPECT_EQ(constObj->asProxyObject(), obj.get());
  EXPECT_EQ(constObj->asRemoteObject(), obj.get());
  EXPECT_EQ(obj->asProxyObject(), obj.get());
  EXPECT_EQ(obj->asRemoteObject(), obj.get());

  EXPECT_TRUE(obj->getParticipant().expired());
  EXPECT_FALSE(obj->getWriterSchema().has_value());
}

/// @test
/// Copies the last commit time across through copyStateFrom and invokes the destruction callback
/// when the proxy is destroyed.
/// @requirements(SEN-351)
TEST(RemoteObject, StateMigrationAndDestruction)
{
  WorkQueue queue(50, false);
  bool destructionTriggered = false;

  auto info = createTestInfo(&queue);
  info.destructionCallback = [&](sen::impl::RemoteObject*) { destructionTriggered = true; };

  {
    const auto obj = std::make_shared<TestRemoteObject>(std::move(info));
    const auto obj2 = std::make_shared<TestRemoteObject>(createTestInfo(&queue));

    obj2->initializeState({}, sen::TimeStamp {404});

    static_cast<sen::impl::RemoteObject&>(*obj).copyStateFrom(*obj2);
    EXPECT_EQ(obj->getLastCommitTime().sinceEpoch().getNanoseconds(), 404);
  }

  EXPECT_TRUE(destructionTriggered);
}

/// @test
/// Routes emitted property-change and event payloads to untyped subscriptions, stops delivering
/// once the connection guard is destroyed, and tolerates removing an unknown connection.
/// @requirements(SEN-351, SEN-574)
TEST(RemoteObject, UntypedEventSubscriptionAndRouting)
{
  WorkQueue queue(50, false);
  queue.enable();

  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));
  const auto* meta = example_class::ExampleClassInterface::meta().type();
  const auto* prop1 = meta->searchPropertyByName("prop1");
  const auto* ev = meta->searchEventByName("prop1Changed");

  obj->senImplRemoveUntypedConnection(sen::ConnId {1}, MemberHash {123U});

  bool propertyTriggered = false;
  {
    auto cb = EventCallback<VarList>(&queue, [&](const sen::EventInfo&, VarList) { propertyTriggered = true; });
    auto guard = obj->onPropertyChangedUntyped(prop1, std::move(cb));

    obj->senImplEventEmitted(prop1->getId(), [] { return VarList {}; }, sen::EventInfo {sen::TimeStamp {0}});
    std::ignore = queue.executeAll();
    EXPECT_TRUE(propertyTriggered);
    propertyTriggered = false;
  }

  obj->senImplEventEmitted(prop1->getId(), [] { return VarList {}; }, sen::EventInfo {sen::TimeStamp {0}});
  std::ignore = queue.executeAll();
  EXPECT_FALSE(propertyTriggered);

  bool eventTriggered = false;
  auto evCb = EventCallback<VarList>(&queue, [&](const sen::EventInfo&, VarList) { eventTriggered = true; });
  auto evGuard = obj->onEventUntyped(ev, std::move(evCb));

  obj->senImplEventEmitted(ev->getId(), [] { return VarList {}; }, sen::EventInfo {sen::TimeStamp {0}});
  std::ignore = queue.executeAll();
  EXPECT_TRUE(eventTriggered);
}

/// @test
/// Survives subscribing to untyped events and property changes with default-constructed, invalid
/// callbacks.
/// @requirements(SEN-351)
TEST(RemoteObject, IgnoresInvalidatedCallbacks)
{
  WorkQueue queue(50, false);
  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));
  const auto* meta = example_class::ExampleClassInterface::meta().type();
  const auto* prop = meta->searchPropertyByName("prop1");
  const auto* ev = meta->searchEventByName("prop1Changed");

  EventCallback<VarList> emptyCb1;
  EventCallback<VarList> emptyCb2;

  auto guard1 = obj->onEventUntyped(ev, std::move(emptyCb1));
  auto guard2 = obj->onPropertyChangedUntyped(prop, std::move(emptyCb2));
}

/// @test
/// An event emitted before a second subscription arrives still reaches the first callback.
///
/// The work waits in the queue while the subscription list grows, and a vector moves its elements
/// when it does.
/// @requirements(SEN-351)
TEST(RemoteObject, AnEventQueuedBeforeAnotherSubscriptionStillArrives)
{
  WorkQueue queue(50, false);
  queue.enable();

  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));
  const auto* meta = example_class::ExampleClassInterface::meta().type();
  const auto* prop = meta->searchPropertyByName("prop1");

  int firstCalls = 0;
  int secondCalls = 0;

  auto firstCb = EventCallback<VarList>(&queue, [&](const sen::EventInfo&, VarList) { ++firstCalls; });
  auto firstGuard = obj->onPropertyChangedUntyped(prop, std::move(firstCb));

  obj->senImplEventEmitted(prop->getId(), [] { return VarList {}; }, sen::EventInfo {sen::TimeStamp {0}});

  auto secondCb = EventCallback<VarList>(&queue, [&](const sen::EventInfo&, VarList) { ++secondCalls; });
  auto secondGuard = obj->onPropertyChangedUntyped(prop, std::move(secondCb));

  std::ignore = queue.executeAll();

  EXPECT_EQ(firstCalls, 1) << "the subscription that was live when the event was emitted";
  EXPECT_EQ(secondCalls, 0) << "this one subscribed after the emission";
}

/// @test
/// An event emitted before its subscription ends is dropped, not delivered through the ended one.
/// @requirements(SEN-351)
TEST(RemoteObject, AnEventQueuedBeforeItsSubscriptionEndsIsDropped)
{
  WorkQueue queue(50, false);
  queue.enable();

  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));
  const auto* meta = example_class::ExampleClassInterface::meta().type();
  const auto* prop = meta->searchPropertyByName("prop1");

  int calls = 0;
  {
    auto cb = EventCallback<VarList>(&queue, [&](const sen::EventInfo&, VarList) { ++calls; });
    auto guard = obj->onPropertyChangedUntyped(prop, std::move(cb));
    obj->senImplEventEmitted(prop->getId(), [] { return VarList {}; }, sen::EventInfo {sen::TimeStamp {0}});
  }

  std::ignore = queue.executeAll();

  EXPECT_EQ(calls, 0) << "the subscription ended while the work was still queued";
}

/// @test
/// Deserializes a successful non-void method response and delivers the decoded Duration value to
/// the pending callback.
/// @requirements(SEN-351, SEN-1051)
TEST(RemoteObject, ProcessSuccessfulNonVoidMethodResponses)
{
  WorkQueue queue(50, false);
  queue.enable();

  auto info = createTestInfo(&queue, takeCallsAs(42U));
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  bool callbackInvoked = false;
  auto cb = MethodCallback<sen::Duration>(&queue,
                                          [&](const sen::MethodCallInfo&, const MethodResult<sen::Duration>& res)
                                          {
                                            callbackInvoked = true;
                                            EXPECT_TRUE(res.isOk());
                                            EXPECT_EQ(res.getValue().getNanoseconds(), 999);
                                          });

  obj->makeRemoteCall<sen::Duration>(MemberHash {123U}, TransportMode::confirmed, std::move(cb));

  MethodResponseData resp;
  resp.callId = 42U;
  resp.result = RemoteCallResult::success;

  const auto buf = std::make_shared<std::vector<uint8_t>>();
  sen::ResizableBufferWriter writer(*buf);
  sen::OutputStream out(writer);
  sen::SerializationTraits<sen::Duration>::write(out, sen::Duration(999));

  resp.returnValBuffer = buf;

  EXPECT_TRUE(obj->responseReceived(resp));
  std::ignore = queue.executeAll();
  EXPECT_TRUE(callbackInvoked);
}

/// @test
/// Turns each remote error code, logic error, object not found, runtime error, and unknown
/// exception, into an error result on the pending callback.
/// @requirements(SEN-351, SEN-1049)
TEST(RemoteObject, ProcessErrorMethodResponses)
{
  WorkQueue queue(50, false);
  queue.enable();

  auto info = createTestInfo(&queue, takeCallsAs(1U));
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  auto executeErrorTest = [&](const RemoteCallResult code)
  {
    bool invoked = false;
    auto cb = MethodCallback<void>(&queue,
                                   [&](const sen::MethodCallInfo&, const MethodResult<void>& res)
                                   {
                                     invoked = true;
                                     EXPECT_TRUE(res.isError());
                                   });

    obj->makeRemoteCall<void>(MemberHash {123U}, TransportMode::confirmed, std::move(cb));

    MethodResponseData resp;
    resp.callId = 1U;
    resp.result = code;
    resp.error = "test error message injection";
    resp.returnValBuffer = std::make_shared<std::vector<uint8_t>>();

    std::ignore = obj->responseReceived(resp);
    std::ignore = queue.executeAll();

    EXPECT_TRUE(invoked);
  };

  executeErrorTest(RemoteCallResult::logicError);
  executeErrorTest(RemoteCallResult::objectNotFound);
  executeErrorTest(RemoteCallResult::runtimeError);
  executeErrorTest(RemoteCallResult::unknownException);
}

/// @test
/// Tells the caller of an error when the value of the answer does not fit the type it expects, and when the
/// answer carries a result that this program does not know.
/// @requirements(SEN-351)
TEST(RemoteObject, AnAnswerThatDoesNotFitIsAnErrorForTheCaller)
{
  WorkQueue queue(50, false);
  queue.enable();

  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));

  auto expectError = [&](const RemoteCallResult code, std::vector<uint8_t> value)
  {
    bool invoked = false;
    auto cb = MethodCallback<sen::Duration>(&queue,
                                            [&](const sen::MethodCallInfo&, const MethodResult<sen::Duration>& res)
                                            {
                                              invoked = true;
                                              EXPECT_TRUE(res.isError());
                                            });

    obj->makeRemoteCall<sen::Duration>(MemberHash {123U}, TransportMode::confirmed, std::move(cb));

    MethodResponseData resp;
    resp.callId = 1U;
    resp.result = code;
    resp.returnValBuffer = std::make_shared<std::vector<uint8_t>>(std::move(value));

    EXPECT_TRUE(obj->responseReceived(resp));
    EXPECT_NO_THROW(std::ignore = queue.executeAll());
    EXPECT_TRUE(invoked);
  };

  constexpr uint8_t unknownResult = 200U;
  expectError(RemoteCallResult::success, {});
  expectError(RemoteCallResult::success, {1U, 2U});
  expectError(static_cast<RemoteCallResult>(unknownResult), {});
}

/// @test
/// Completes a void remote call with an ok result when the success response arrives.
/// @requirements(SEN-351)
TEST(RemoteObject, MakeRemoteCall_VoidMethodSuccess)
{
  WorkQueue queue(50, false);
  queue.enable();

  auto info = createTestInfo(&queue, takeCallsAs(99U));
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  bool successHit = false;
  auto cb = MethodCallback<void>(&queue,
                                 [&](const auto&, const auto& res)
                                 {
                                   successHit = true;
                                   EXPECT_TRUE(res.isOk());
                                 });

  obj->makeRemoteCall<void>(MemberHash {123U}, TransportMode::confirmed, std::move(cb));

  MethodResponseData resp;
  resp.callId = 99U;
  resp.result = RemoteCallResult::success;
  resp.returnValBuffer = std::make_shared<std::vector<uint8_t>>();

  EXPECT_TRUE(obj->responseReceived(resp));
  std::ignore = queue.executeAll();
  EXPECT_TRUE(successHit);
}

/// @test
/// Serializes a string and a uint32 argument into the outgoing call buffer, the transport-side
/// reader decodes the same values back.
/// @requirements(SEN-351)
TEST(RemoteObject, MakeRemoteCall_WithArguments_SerializesCorrectly)
{
  WorkQueue queue(50, false);
  queue.enable();

  std::string capturedStr;
  uint32_t capturedU32 = 0;

  auto info = createTestInfo(
    &queue,
    [&](TransportMode, sen::ObjectOwnerId, sen::ObjectId, MemberHash, sen::MemBlockPtr&& args, const NoteCallFunc&)
      -> sen::Result<CallId, std::string>
    {
      sen::InputStream in(sen::makeConstSpan(args->data(), args->size()));
      sen::SerializationTraits<std::string>::read(in, capturedStr);
      sen::SerializationTraits<uint32_t>::read(in, capturedU32);
      return sen::Ok(CallId {1U});
    });
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  auto cb = MethodCallback<void>(&queue, [](const auto&, const auto&) {});

  obj->makeRemoteCall<void, std::string, uint32_t>(
    MemberHash {1}, TransportMode::confirmed, std::move(cb), "hello_world", 42U);

  EXPECT_EQ(capturedStr, "hello_world");
  EXPECT_EQ(capturedU32, 42U);
}

/// @test
/// Reports an error to the callback right away when the transport send function fails.
/// @requirements(SEN-351)
TEST(RemoteObject, MakeRemoteCall_SendCallFails_ReturnsErrorImmediately)
{
  WorkQueue queue(50, false);
  queue.enable();

  auto info = createTestInfo(
    &queue, [](auto...) -> sen::Result<CallId, std::string> { return sen::Err(std::string("transport offline")); });
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  bool errorHit = false;
  auto cb = MethodCallback<void>(&queue,
                                 [&](const auto&, const auto& res)
                                 {
                                   errorHit = true;
                                   EXPECT_TRUE(res.isError());
                                 });

  obj->makeRemoteCall<void>(MemberHash {123U}, TransportMode::confirmed, std::move(cb));

  std::ignore = queue.executeAll();
  EXPECT_TRUE(errorHit);
}

/// @test
/// Dismisses the response of a call made with an empty callback, responseReceived reports it as
/// unconsumed.
/// @requirements(SEN-351)
TEST(RemoteObject, MakeRemoteCall_DismissesResponseIfNoCallback)
{
  WorkQueue queue(50, false);
  queue.enable();

  auto info = createTestInfo(&queue, takeCallsAs(42U));
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  MethodCallback<void> emptyCb;
  obj->makeRemoteCall<void>(MemberHash {123U}, TransportMode::confirmed, std::move(emptyCb));

  MethodResponseData resp;
  resp.callId = 42U;
  resp.result = RemoteCallResult::success;
  resp.returnValBuffer = std::make_shared<std::vector<uint8_t>>();

  EXPECT_FALSE(obj->responseReceived(resp));
}

/// @test
/// Cancels the pending call when the transport is invalidated, the callback receives an error
/// instead of waiting forever.
/// @requirements(SEN-351)
TEST(RemoteObject, CancelsPendingCallsWhenTransportInvalidated)
{
  WorkQueue queue(50, false);
  queue.enable();

  auto info = createTestInfo(&queue, takeCallsAs(42U));
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  bool errorHit = false;
  auto cb = MethodCallback<void>(&queue,
                                 [&](const sen::MethodCallInfo&, const MethodResult<void>& res)
                                 {
                                   errorHit = true;
                                   EXPECT_TRUE(res.isError());
                                 });

  obj->makeRemoteCall<void>(MemberHash {123U}, TransportMode::confirmed, std::move(cb));
  obj->invalidateTransport();

  std::ignore = queue.executeAll();
  EXPECT_TRUE(errorHit);
}

/// @test
/// The callback of a cancelled call runs from the queue, also when the object is gone by then. It runs once: neither a
/// second cancellation nor an answer that comes late reaches it.
/// @requirements(SEN-351)
TEST(RemoteObject, AnswersACancelledCallOnceAndFromTheQueue)
{
  WorkQueue queue(50, false);
  queue.enable();

  auto info = createTestInfo(&queue, takeCallsAs(42U));
  auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  int answers = 0;
  auto cb = MethodCallback<void>(&queue,
                                 [&](const sen::MethodCallInfo&, const MethodResult<void>& res)
                                 {
                                   ++answers;
                                   EXPECT_TRUE(res.isError());
                                 });

  obj->makeRemoteCall<void>(MemberHash {123U}, TransportMode::confirmed, std::move(cb));
  obj->invalidateTransport();
  obj->invalidateTransport();

  MethodResponseData late;
  late.callId = 42U;
  late.result = RemoteCallResult::success;
  late.returnValBuffer = std::make_shared<std::vector<uint8_t>>();
  EXPECT_FALSE(obj->responseReceived(late));

  obj.reset();
  EXPECT_EQ(answers, 0);
  while (queue.executeAll())
  {
  }
  EXPECT_EQ(answers, 1);
}

/// @test
/// Gives a caller the answer that is back before its call has been sent to the end: of a typed call, of one to a
/// program with another version of the class, and of a call by name.
/// @requirements(SEN-351)
TEST(RemoteObject, AnAnswerThatIsBackAtOnceFindsItsCall)
{
  WorkQueue queue(50, false);
  queue.enable();

  std::weak_ptr<TestRemoteObject> called;
  const auto answerAtOnce = [&called](TransportMode,
                                      sen::ObjectOwnerId,
                                      sen::ObjectId,
                                      MemberHash,
                                      const sen::MemBlockPtr&,
                                      const NoteCallFunc& noteCall) -> sen::Result<CallId, std::string>
  {
    noteCall(5U);
    MethodResponseData answer;
    answer.callId = 5U;
    answer.result = RemoteCallResult::objectNotFound;
    answer.error = "object not found";
    EXPECT_TRUE(called.lock()->responseReceived(answer));
    return sen::Ok(CallId {5U});
  };

  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue, answerAtOnce));
  auto otherInfo = createTestInfo(&queue, answerAtOnce);
  otherInfo.writerSchema = makeOtherVersion("setNextProp2", {{"prop2", {}, sen::UInt64Type::get()}});
  const auto other = std::make_shared<TestRemoteObject>(std::move(otherInfo));

  int errors = 0;
  const auto count = [&errors](const auto& /*info*/, const auto& result) { errors += result.isError() ? 1 : 0; };
  const auto* method = example_class::ExampleClassInterface::meta()->searchMethodByName("setNextProp2");

  called = obj;
  obj->makeRemoteCall<void>(method->getId(), TransportMode::confirmed, MethodCallback<void>(&queue, count), 1U);
  obj->invokeUntyped(method, {Var(2U)}, MethodCallback<Var>(&queue, count));
  called = other;
  other->adaptAndMakeRemoteCall<void>(
    method->getId(), method, TransportMode::confirmed, MethodCallback<void>(&queue, count), 3U);

  while (queue.executeAll())
  {
  }
  EXPECT_EQ(errors, 3);
}

/// @test
/// Forgets a call whose sending throws: the caller has the exception, and its callback is not called as well.
/// @requirements(SEN-351)
TEST(RemoteObject, ACallThatCannotBeSentIsForgotten)
{
  WorkQueue queue(50, false);
  queue.enable();

  const auto throwAfterNoting = [](TransportMode,
                                   sen::ObjectOwnerId,
                                   sen::ObjectId,
                                   MemberHash,
                                   const sen::MemBlockPtr&,
                                   const NoteCallFunc& noteCall) -> sen::Result<CallId, std::string>
  {
    noteCall(5U);
    throw std::runtime_error("too large");
  };
  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue, throwAfterNoting));

  int called = 0;
  const auto* method = example_class::ExampleClassInterface::meta()->searchMethodByName("setNextProp2");
  EXPECT_THROW(
    obj->makeRemoteCall<void>(method->getId(),
                              TransportMode::unicast,
                              MethodCallback<void>(&queue, [&called](const auto&, const auto&) { ++called; }),
                              1U),
    std::runtime_error);

  MethodResponseData answer;
  answer.callId = 5U;
  answer.result = RemoteCallResult::objectNotFound;
  EXPECT_FALSE(obj->responseReceived(answer));
  while (queue.executeAll())
  {
  }
  EXPECT_EQ(called, 0);
}

/// @test
/// Returns an error from sendCall immediately when the transport has already been invalidated.
/// @requirements(SEN-351)
TEST(RemoteObject, FastFailsSendCallOnInvalidTransport)
{
  WorkQueue queue(50, false);
  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));

  obj->invalidateTransport();

  const auto result =
    obj->sendCall(TransportMode::confirmed, sen::ObjectOwnerId {1U}, sen::ObjectId {1U}, MemberHash {1U}, nullptr, {});
  EXPECT_TRUE(result.isError());
}

/// @test
/// Carries an untyped method invocation through the remote-call path and delivers an ok variant
/// result when the success response arrives.
/// @requirements(SEN-351)
TEST(RemoteObject, InvokeUntyped_SerializesArgsAndProcessesSuccess)
{
  WorkQueue queue(50, false);
  queue.enable();

  auto info = createTestInfo(&queue, takeCallsAs(99U));
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  const auto* meta = example_class::ExampleClassInterface::meta().type();
  const auto* method = meta->searchMethodByName("setNextProp1");

  bool invoked = false;
  auto cb = MethodCallback<Var>(&queue,
                                [&](const sen::MethodCallInfo&, const MethodResult<Var>& res)
                                {
                                  invoked = true;
                                  EXPECT_TRUE(res.isOk());
                                });

  const VarList args = {Var(std::string("dynamic_test_string"))};
  obj->invokeUntyped(method, args, std::move(cb));

  MethodResponseData resp;
  resp.callId = 99U;
  resp.result = RemoteCallResult::success;
  resp.returnValBuffer = std::make_shared<std::vector<uint8_t>>();

  std::ignore = obj->responseReceived(resp);
  std::ignore = queue.executeAll();

  EXPECT_TRUE(invoked);
}

/// @test
/// Reports an error to the callback immediately when invokeUntyped runs against an invalidated
/// transport.
/// @requirements(SEN-351)
TEST(RemoteObject, InvokeUntyped_FailsGracefullyOnInvalidTransport)
{
  WorkQueue queue(50, false);
  queue.enable();

  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));
  const auto* method = example_class::ExampleClassInterface::meta().type()->searchMethodByName("setNextProp1");

  obj->invalidateTransport();

  bool errorHit = false;
  auto cb = MethodCallback<Var>(&queue,
                                [&](const sen::MethodCallInfo&, const MethodResult<Var>& res)
                                {
                                  errorHit = true;
                                  EXPECT_TRUE(res.isError());
                                });

  obj->invokeUntyped(method, {Var(std::string("test"))}, std::move(cb));

  std::ignore = queue.executeAll();
  EXPECT_TRUE(errorHit);
}

/// @test
/// A call by name is written in the types that the other program has for the arguments, and its answer is read in the
/// type of that program and given in the one here. The bytes of a number of another type would mean another number.
/// @requirements(SEN-351, SEN-573)
TEST(RemoteObject, ACallByNameIsAdaptedToTheClassOfTheOtherProgram)
{
  WorkQueue queue(50, false);
  queue.enable();
  const auto meta = example_class::ExampleClassInterface::meta();

  float32_t sent = 0.0F;
  auto setterInfo = createTestInfo(
    &queue,
    [&sent](TransportMode, sen::ObjectOwnerId, sen::ObjectId, MemberHash, sen::MemBlockPtr&& args, const NoteCallFunc&)
      -> sen::Result<CallId, std::string>
    {
      sen::InputStream in(sen::makeConstSpan(args->data(), args->size()));
      in.readFloat32(sent);
      return sen::Ok(CallId {1U});
    });
  setterInfo.writerSchema = makeOtherVersion("setNextProp2", {{"prop2", {}, sen::Float32Type::get()}});
  const auto setter = std::make_shared<TestRemoteObject>(std::move(setterInfo));
  setter->invokeUntyped(meta->searchMethodByName("setNextProp2"), {Var(5U)}, {});
  EXPECT_EQ(sent, 5.0F);

  auto getterInfo = createTestInfo(&queue);
  getterInfo.writerSchema = makeOtherVersion("getProp2", {}, sen::Float32Type::get());
  const auto getter = std::make_shared<TestRemoteObject>(std::move(getterInfo));
  std::optional<uint32_t> answer;
  getter->invokeUntyped(meta->searchMethodByName("getProp2"),
                        {},
                        MethodCallback<Var>(&queue,
                                            [&answer](const auto&, const auto& res)
                                            {
                                              if (res.isOk())
                                              {
                                                answer = res.getValue().template getCopyAs<uint32_t>();
                                              }
                                            }));

  MethodResponseData response;
  response.callId = 1U;
  response.result = RemoteCallResult::success;
  response.returnValBuffer = std::make_shared<std::vector<uint8_t>>();
  sen::ResizableBufferWriter writer(*response.returnValBuffer);
  sen::OutputStream out(writer);
  out.writeFloat32(7.0F);
  EXPECT_TRUE(getter->responseReceived(response));
  std::ignore = queue.executeAll();
  EXPECT_EQ(answer, 7U);
}

/// @test
/// A call by name is an error when its answer cannot be converted: it has a unit here and none in the other program.
/// @requirements(SEN-351)
TEST(RemoteObject, ACallByNameWhoseAnswerDoesNotFitIsAnError)
{
  WorkQueue queue(50, false);
  queue.enable();
  const auto metre = sen::UnitRegistry::get().searchUnitByAbbreviation("m");
  ASSERT_TRUE(metre.has_value());
  const auto distanceHere = sen::QuantityType::make({"Distance", "pkg.Distance", "", sen::Float64Type::get(), metre});
  const auto distanceThere = sen::QuantityType::make({"Distance", "pkg.Distance", "", sen::Float64Type::get()});

  const auto here = makeOtherVersion("getProp2", {}, distanceHere);
  auto info = createTestInfo(&queue);
  info.writerSchema = makeOtherVersion("getProp2", {}, distanceThere);
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));
  bool isError = false;
  obj->invokeUntyped(
    here->searchMethodByName("getProp2"),
    {},
    MethodCallback<Var>(&queue, [&isError](const auto&, const auto& res) { isError = res.isError(); }));

  MethodResponseData response;
  response.callId = 1U;
  response.result = RemoteCallResult::success;
  response.returnValBuffer = std::make_shared<std::vector<uint8_t>>();
  sen::ResizableBufferWriter writer(*response.returnValBuffer);
  sen::OutputStream out(writer);
  out.writeFloat64(7.0);
  EXPECT_NO_THROW(std::ignore = obj->responseReceived(response));
  std::ignore = queue.executeAll();
  EXPECT_TRUE(isError);
}

/// @test
/// A call by name is an error when the other program does not have the method, or needs an argument that is not given
/// here.
/// @requirements(SEN-351)
TEST(RemoteObject, ACallByNameThatTheOtherProgramCannotTakeIsAnError)
{
  WorkQueue queue(50, false);
  queue.enable();
  const auto* method = example_class::ExampleClassInterface::meta()->searchMethodByName("setNextProp2");

  const std::vector<sen::ConstTypeHandle<sen::ClassType>> otherVersions {
    makeOtherVersion("anotherMethod", {}),
    makeOtherVersion("setNextProp2", {{"prop2", {}, sen::UInt32Type::get()}, {"more", {}, sen::UInt32Type::get()}}),
  };
  for (const auto& otherVersion: otherVersions)
  {
    auto info = createTestInfo(&queue);
    info.writerSchema = otherVersion;
    const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

    bool isError = false;
    EXPECT_NO_THROW(obj->invokeUntyped(
      method,
      {Var(5U)},
      MethodCallback<Var>(&queue, [&isError](const auto&, const auto& res) { isError = res.isError(); })));
    std::ignore = queue.executeAll();
    EXPECT_TRUE(isError);

    EXPECT_NO_THROW(obj->invokeUntyped(method, {Var(5U)}, {}));
  }
}

/// @test
/// An argument that has another name in the other program is found by its place in a call by name, and one with the
/// same name wherever it is.
/// @requirements(SEN-351)
TEST(RemoteObject, ACallByNameFindsARenamedArgumentByItsPlace)
{
  WorkQueue queue(50, false);
  queue.enable();
  const auto number = sen::UInt32Type::get();
  const auto here = makeOtherVersion("mix", {{"red", {}, number}, {"green", {}, number}, {"blue", {}, number}});

  std::vector<uint32_t> sent;
  const auto call = [&](const std::vector<sen::Arg>& argumentsThere)
  {
    sent.clear();
    auto info = createTestInfo(
      &queue,
      [&](TransportMode, sen::ObjectOwnerId, sen::ObjectId, MemberHash, sen::MemBlockPtr&& args, const NoteCallFunc&)
        -> sen::Result<CallId, std::string>
      {
        sen::InputStream in(sen::makeConstSpan(args->data(), args->size()));
        while (!in.atEnd())
        {
          in.readUInt32(sent.emplace_back());
        }
        return sen::Ok(CallId {1U});
      });
    info.writerSchema = makeOtherVersion("mix", argumentsThere);
    std::make_shared<TestRemoteObject>(std::move(info))
      ->invokeUntyped(here->searchMethodByName("mix"), {Var(1U), Var(2U), Var(3U)}, {});
    return sent;
  };

  EXPECT_EQ(call({{"red", {}, number}, {"lime", {}, number}, {"blue", {}, number}}), (std::vector<uint32_t> {1, 2, 3}));
  EXPECT_EQ(call({{"blue", {}, number}, {"red", {}, number}}), (std::vector<uint32_t> {3, 1}));
  EXPECT_TRUE(call({{"green", {}, number}, {"lime", {}, number}}).empty());
}

/// @test
/// A call made in the error callback of a lost connection ends with an error too, by name or not, and its callback runs
/// from the queue.
/// @requirements(SEN-351)
TEST(RemoteObject, ACallRepeatedAfterTheLossIsAnError)
{
  WorkQueue queue(50, false);
  queue.enable();
  const auto* method = example_class::ExampleClassInterface::meta()->searchMethodByName("setNextProp2");
  auto info = createTestInfo(&queue);
  info.writerSchema = makeOtherVersion("setNextProp2", {{"prop2", {}, sen::UInt64Type::get()}});
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  int errors = 0;
  const auto count = [&errors](const auto&, const auto& result) { errors += result.isError() ? 1 : 0; };
  obj->adaptAndMakeRemoteCall<void>(
    method->getId(),
    method,
    TransportMode::confirmed,
    MethodCallback<void>(
      &queue,
      [&](const auto&, const auto& result)
      {
        errors += result.isError() ? 1 : 0;
        obj->adaptAndMakeRemoteCall<void>(
          method->getId(), method, TransportMode::confirmed, MethodCallback<void>(&queue, count), uint32_t {5U});
        obj->invokeUntyped(method, {Var(5U)}, MethodCallback<Var>(&queue, count));
        EXPECT_EQ(errors, 1);
      }),
    uint32_t {5U});
  obj->invalidateTransport();
  EXPECT_EQ(errors, 0);

  while (queue.executeAll())
  {
  }
  EXPECT_EQ(errors, 3);
}

/// @test
/// Adapts a property value written under a writer schema with a different type, a uint64 payload
/// lands in the local uint32 prop2 during initializeState.
/// @requirements(SEN-351, SEN-573)
TEST(RemoteObject, InitializesStateWithWriterSchemaAdaptation)
{
  WorkQueue queue(50, false);

  sen::ClassSpec spec;
  spec.name = "CustomSchemaProp";
  spec.qualifiedName = "pkg.CustomSchemaProp";
  spec.properties.emplace_back(
    "prop2", "", sen::UInt64Type::get(), sen::PropertyCategory::dynamicRW, TransportMode::multicast);
  auto customSchema = sen::ClassType::make(spec);

  auto info = createTestInfo(&queue);
  info.writerSchema = customSchema;
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  std::vector<uint8_t> payload;
  sen::ResizableBufferWriter writer(payload);
  sen::OutputStream out(writer);

  const auto* writerProp2 = customSchema->searchPropertyByName("prop2");
  out.writeUInt32(writerProp2->getId().get());
  out.writeUInt32(8U);
  out.writeUInt64(123456ULL);

  obj->initializeState(sen::makeConstSpan(payload), sen::TimeStamp {100});
  EXPECT_EQ(obj->getProp2(), 123456U);
}

/// @test
/// Fails an adapted call with an error when the writer schema's method expects more arguments
/// than the local caller supplies.
/// @requirements(SEN-351, SEN-573)
TEST(RemoteObject, AdaptRemoteCall_FailsOnArgumentMismatch)
{
  WorkQueue queue(50, false);
  queue.enable();

  sen::CallableSpec cSpec;
  cSpec.name = "testMethod";
  cSpec.args.push_back(sen::Arg {"arg1", {}, sen::StringType::get()});
  cSpec.transportMode = TransportMode::confirmed;
  sen::MethodSpec readerSpec(cSpec, sen::VoidType::get(), sen::Constness::nonConstant, sen::NonPropertyRelated {});
  auto localSchema = sen::ClassType::make(
    sen::ClassSpec {"Local", "pkg.Local", "", {}, {readerSpec}, {}, {}, {}, false, false, nullptr, nullptr});
  const auto* readerMethod = localSchema->searchMethodByName("testMethod");

  sen::CallableSpec cSpecWriter;
  cSpecWriter.name = "testMethod";
  cSpecWriter.args.push_back(sen::Arg {"arg1", {}, sen::StringType::get()});
  cSpecWriter.args.push_back(sen::Arg {"arg2", {}, sen::UInt32Type::get()});
  cSpecWriter.transportMode = TransportMode::confirmed;
  sen::MethodSpec writerSpec(
    cSpecWriter, sen::VoidType::get(), sen::Constness::nonConstant, sen::NonPropertyRelated {});
  auto writerSchema = sen::ClassType::make(
    sen::ClassSpec {"Writer", "pkg.Writer", "", {}, {writerSpec}, {}, {}, {}, false, false, nullptr, nullptr});

  auto info = createTestInfo(&queue);
  info.writerSchema = writerSchema;
  auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  bool errorHit = false;
  auto cb = MethodCallback<void>(&queue,
                                 [&](const auto&, const auto& res)
                                 {
                                   errorHit = true;
                                   EXPECT_TRUE(res.isError());
                                 });

  obj->adaptAndMakeRemoteCall<void>(
    readerMethod->getId(), readerMethod, TransportMode::confirmed, std::move(cb), std::string("test"));

  std::ignore = queue.executeAll();
  EXPECT_TRUE(errorHit);
}

namespace
{

/// How many lines with this text the log gets.
[[nodiscard]] std::size_t countInTheLog(const std::string& text, const std::function<void()>& work)
{
  const auto lines = std::make_shared<spdlog::sinks::ringbuffer_sink_st>(64U);
  const auto before = spdlog::default_logger();
  spdlog::set_default_logger(std::make_shared<spdlog::logger>("unsent", lines));
  work();
  spdlog::set_default_logger(before);

  const auto said = lines->last_formatted();
  return static_cast<std::size_t>(std::count_if(
    said.begin(), said.end(), [&text](const std::string& line) { return line.find(text) != std::string::npos; }));
}

/// How many lines the log gets of a call that was not sent.
[[nodiscard]] std::size_t countUnsentCallsInTheLog(const std::function<void()>& work)
{
  return countInTheLog("was not sent", work);
}

}  // namespace

/// @test
/// A call whose arguments do not fit the class of the other program is not sent and throws nothing. The callback is
/// given the error, and without one the log tells it once.
/// @requirements(SEN-351, SEN-573)
TEST(RemoteObject, TellsOfACallWhoseArgumentsDoNotFit)
{
  WorkQueue queue(50, false);
  queue.enable();
  const auto* method = example_class::ExampleClassInterface::meta()->searchMethodByName("setNextProp1");
  const auto tank = sen::StructType::make({"Tank", "pkg.Tank", "", {{"litres", "", sen::UInt32Type::get()}}});

  const std::vector<sen::Arg> argumentsThere {
    {"prop1", {}, tank},                        // a text is no structure
    {"prop1", {}, sen::UInt32Type::get()},      // a text that is no number
    {"otherName", {}, sen::StringType::get()},  // nothing here has this name
  };
  for (const auto& argument: argumentsThere)
  {
    std::size_t sent = 0U;
    auto info = createTestInfo(&queue,
                               [&sent](auto...) -> sen::Result<CallId, std::string>
                               {
                                 ++sent;
                                 return sen::Ok(CallId {1U});
                               });
    info.writerSchema = makeOtherVersion("setNextProp1", {argument});
    const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

    std::size_t errors = 0U;
    auto callback =
      MethodCallback<void>(&queue, [&errors](const auto&, const auto& res) { errors += res.isError() ? 1U : 0U; });
    EXPECT_NO_THROW(obj->adaptAndMakeRemoteCall<void>(
      method->getId(), method, TransportMode::confirmed, std::move(callback), std::string("no number at all")));
    std::ignore = queue.executeAll();
    EXPECT_EQ(errors, 1U) << argument.name;

    const auto setTwice = [&obj]()
    {
      obj->setNextProp1("no number at all");
      obj->setNextProp1("again none");
    };
    EXPECT_EQ(countUnsentCallsInTheLog([&]() { EXPECT_NO_THROW(setTwice()); }), 1U) << argument.name;
    EXPECT_EQ(sent, 0U) << argument.name;
  }
}

/// @test
/// A call by name with a value that does not fit throws nothing and is not sent, whether the other program has the same
/// class or another one. The callback is given the error, and without one the log tells it once.
/// @requirements(SEN-351)
TEST(RemoteObject, TellsOfACallByNameWithAValueThatDoesNotFit)
{
  WorkQueue queue(50, false);
  queue.enable();
  const auto* method = example_class::ExampleClassInterface::meta()->searchMethodByName("setNextProp2");

  for (const bool hasAnotherClass: {false, true})
  {
    std::size_t sent = 0U;
    auto info = createTestInfo(&queue,
                               [&sent](auto...) -> sen::Result<CallId, std::string>
                               {
                                 ++sent;
                                 return sen::Ok(CallId {1U});
                               });
    if (hasAnotherClass)
    {
      info.writerSchema = makeOtherVersion("setNextProp2", {{"prop2", {}, sen::UInt64Type::get()}});
    }
    const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

    std::size_t errors = 0U;
    auto callback =
      MethodCallback<Var>(&queue, [&errors](const auto&, const auto& res) { errors += res.isError() ? 1U : 0U; });
    EXPECT_NO_THROW(obj->invokeUntyped(method, {Var(std::string("no number at all"))}, std::move(callback)));
    std::ignore = queue.executeAll();
    EXPECT_EQ(errors, 1U) << hasAnotherClass;

    const auto setTwice = [&]()
    {
      obj->invokeUntyped(method, {Var(std::string("no number at all"))}, {});
      obj->invokeUntyped(method, {Var(std::string("again none"))}, {});
    };
    EXPECT_EQ(countUnsentCallsInTheLog([&]() { EXPECT_NO_THROW(setTwice()); }), 1U) << hasAnotherClass;
    EXPECT_EQ(sent, 0U) << hasAnotherClass;
  }
}

/// @test
/// Rejects an adapted call with an error when the writer schema lacks the target method.
/// @requirements(SEN-351)
TEST(RemoteObject, FailsCallingMissingMethodInWriterSchema)
{
  WorkQueue queue(50, false);
  queue.enable();

  sen::ClassSpec spec;
  spec.name = "EmptySchema";
  spec.qualifiedName = "pkg.EmptySchema";
  auto customSchema = sen::ClassType::make(spec);

  auto info = createTestInfo(&queue, takeCallsAs(42U));
  info.writerSchema = customSchema;
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  const auto* meta = example_class::ExampleClassInterface::meta().type();
  const auto* readerMethod = meta->searchMethodByName("setNextProp1");

  bool errorHit = false;
  auto cb = MethodCallback<void>(&queue,
                                 [&](const auto&, const auto& res)
                                 {
                                   errorHit = true;
                                   EXPECT_TRUE(res.isError());
                                 });

  obj->adaptAndMakeRemoteCall<void>(
    readerMethod->getId(), readerMethod, TransportMode::confirmed, std::move(cb), std::string("test"));

  std::ignore = queue.executeAll();
  EXPECT_TRUE(errorHit);
}

/// @test
/// Completes an adapted call with an ok result when the writer schema's method matches the local
/// signature.
/// @requirements(SEN-351, SEN-573)
TEST(RemoteObject, AdaptsMethodSuccessfully)
{
  WorkQueue queue(50, false);
  queue.enable();

  sen::CallableSpec cSpec;
  cSpec.name = "setNextProp1";
  cSpec.args.push_back(sen::Arg {"prop1", {}, sen::StringType::get()});
  cSpec.transportMode = TransportMode::confirmed;

  const sen::MethodSpec mSpecMatch(
    cSpec, sen::VoidType::get(), sen::Constness::nonConstant, sen::NonPropertyRelated {});

  sen::ClassSpec spec;
  spec.name = "CustomSchemaMatch";
  spec.qualifiedName = "pkg.CustomSchemaMatch";
  spec.methods.push_back(mSpecMatch);
  auto customSchema = sen::ClassType::make(spec);

  auto info = createTestInfo(&queue, takeCallsAs(42U));
  info.writerSchema = customSchema;
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  const auto* meta = example_class::ExampleClassInterface::meta().type();
  const auto* readerMethod = meta->searchMethodByName("setNextProp1");

  bool hit = false;
  auto cb = MethodCallback<void>(&queue,
                                 [&](const auto&, const auto& res)
                                 {
                                   hit = true;
                                   EXPECT_TRUE(res.isOk());
                                 });

  obj->adaptAndMakeRemoteCall<void>(
    readerMethod->getId(), readerMethod, TransportMode::confirmed, std::move(cb), std::string("test"));

  MethodResponseData resp;
  resp.callId = 42U;
  resp.result = RemoteCallResult::success;
  resp.returnValBuffer = std::make_shared<std::vector<uint8_t>>();

  std::ignore = obj->responseReceived(resp);
  std::ignore = queue.executeAll();

  EXPECT_TRUE(hit);
}

/// @test
/// Matches adapted-call arguments to the writer schema's parameter list and completes with an ok
/// result once the response arrives.
/// @requirements(SEN-351)
TEST(RemoteObject, AdaptAndMakeRemoteCall_SerializesArgumentsProperly)
{
  WorkQueue queue(50, false);
  queue.enable();

  sen::CallableSpec cSpec;
  cSpec.name = "setNextProp1";
  cSpec.args.push_back(sen::Arg {"prop1", {}, sen::StringType::get()});
  cSpec.transportMode = TransportMode::confirmed;
  const sen::MethodSpec mSpecMatch(
    cSpec, sen::VoidType::get(), sen::Constness::nonConstant, sen::NonPropertyRelated {});

  sen::ClassSpec spec;
  spec.name = "CustomSchemaArgs";
  spec.qualifiedName = "pkg.CustomSchemaArgs";
  spec.methods.push_back(mSpecMatch);
  auto customSchema = sen::ClassType::make(spec);

  auto info = createTestInfo(&queue, takeCallsAs(42U));
  info.writerSchema = customSchema;
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  const auto* meta = example_class::ExampleClassInterface::meta().type();
  const auto* readerMethod = meta->searchMethodByName("setNextProp1");
  const auto* writerMethod = customSchema->searchMethodByName("setNextProp1");

  bool successHit = false;
  auto cb = MethodCallback<void>(&queue,
                                 [&](const auto&, const auto& res)
                                 {
                                   successHit = true;
                                   EXPECT_TRUE(res.isOk());
                                 });

  obj->adaptAndMakeRemoteCall<void>(
    writerMethod->getId(), readerMethod, TransportMode::confirmed, std::move(cb), std::string("adapted_test"));

  MethodResponseData resp;
  resp.callId = 42U;
  resp.result = RemoteCallResult::success;
  resp.returnValBuffer = std::make_shared<std::vector<uint8_t>>();

  std::ignore = obj->responseReceived(resp);
  std::ignore = queue.executeAll();

  EXPECT_TRUE(successHit);
}

/// @test
/// Delivers only the locally expected leading argument when a writer event carries an extra
/// trailing argument, the surplus payload value is dropped during stream dispatch.
/// @requirements(SEN-351, SEN-573)
TEST(RemoteObject, FiltersExtendedEventArgsDuringStreamDispatch)
{
  WorkQueue queue(50, false);
  queue.enable();

  sen::CallableSpec evSpec;
  evSpec.name = "testEvent";
  evSpec.args.push_back(sen::Arg {"prop1", {}, sen::StringType::get()});
  evSpec.args.push_back(sen::Arg {"extra", {}, sen::UInt32Type::get()});
  evSpec.transportMode = TransportMode::multicast;

  sen::ClassSpec spec;
  spec.name = "CustomSchemaEvent";
  spec.qualifiedName = "pkg.CustomSchemaEvent";
  spec.events.push_back(sen::EventSpec {evSpec});
  auto customSchema = sen::ClassType::make(spec);

  auto info = createTestInfo(&queue);
  info.writerSchema = customSchema;
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  std::vector<uint8_t> payload;
  sen::ResizableBufferWriter writer(payload);
  sen::OutputStream out(writer);
  sen::SerializationTraits<std::string>::write(out, "hello");
  sen::SerializationTraits<uint32_t>::write(out, 99U);

  sen::impl::EventBuffer<std::string> localBuffer;
  bool eventFired = false;
  std::string receivedVal;

  auto cb = EventCallback<std::string>(&queue,
                                       [&](const sen::EventInfo&, const std::string& val)
                                       {
                                         eventFired = true;
                                         receivedVal = val;
                                       });
  auto guard = localBuffer.addConnection(obj.get(), std::move(cb), sen::ConnId {1});

  const auto* writerEvent = customSchema->searchEventByName("testEvent");

  std::vector readerArgs = {sen::Arg {"prop1", {}, sen::StringType::get()}};

  obj->dispatchEventFromStream(localBuffer,
                               false,
                               readerArgs,
                               writerEvent->getId(),
                               sen::TimeStamp {0},
                               sen::ObjectId {1},
                               TransportMode::multicast,
                               sen::makeConstSpan(payload),
                               obj.get());

  std::ignore = queue.executeAll();

  EXPECT_TRUE(eventFired);
  EXPECT_EQ(receivedVal, "hello");
}

/// @test
/// Skips an unknown property id and its payload during initializeState and still decodes the
/// following known property.
/// @requirements(SEN-351)
TEST(RemoteObject, InitializeState_SafelySkipsUnknownProperties)
{
  WorkQueue queue(50, false);
  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));

  std::vector<uint8_t> payload;
  sen::ResizableBufferWriter writer(payload);
  sen::OutputStream out(writer);

  out.writeUInt32(0x99999999U);
  out.writeUInt32(4U);
  out.writeUInt32(0xFFFFFFFFU);

  const auto* prop2 = example_class::ExampleClassInterface::meta().type()->searchPropertyByName("prop2");
  out.writeUInt32(prop2->getId().get());
  out.writeUInt32(4U);
  out.writeUInt32(42U);

  obj->initializeState(sen::makeConstSpan(payload), sen::TimeStamp {100});

  EXPECT_EQ(obj->getProp2(), 42U);
}

/// @test
/// Throws from readOrAdapt when the member id is absent from the writer schema.
TEST(RemoteObject, ReadOrAdapt_MissingPropertyInWriterSchema_Throws)
{
  WorkQueue queue(50, false);

  sen::ClassSpec spec;
  spec.name = "EmptySchema";
  spec.qualifiedName = "pkg.EmptySchema";
  auto customSchema = sen::ClassType::make(spec);

  auto info = createTestInfo(&queue);
  info.writerSchema = customSchema;
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  const std::vector<uint8_t> buffer = {0, 0, 0, 0};
  sen::InputStream in(sen::makeConstSpan(buffer.data(), buffer.size()));
  uint32_t val;

  EXPECT_ANY_THROW({ obj->readOrAdapt(in, val, MemberHash {123U}, *sen::UInt32Type::get(), false); });
}

/// @test
/// A received text that is no number is shown as the default where a number is here, in a property and in an event. As
/// an answer it is an error for the caller. The log tells it once for each property and event.
/// @requirements(SEN-351, SEN-573)
TEST(RemoteObject, AReceivedTextThatIsNoNumberIsTheDefault)
{
  WorkQueue queue(50, false);
  queue.enable();

  sen::ClassSpec spec;
  spec.name = "WithTexts";
  spec.qualifiedName = "pkg.WithTexts";
  spec.properties.emplace_back(
    "prop2", "", sen::StringType::get(), sen::PropertyCategory::dynamicRW, TransportMode::confirmed);

  sen::CallableSpec eventSpec;
  eventSpec.name = "counted";
  eventSpec.args.emplace_back("count", std::string(), sen::StringType::get());
  eventSpec.args.emplace_back("litres", std::string(), sen::StringType::get());
  eventSpec.transportMode = TransportMode::confirmed;
  spec.events.push_back(sen::EventSpec {eventSpec});

  sen::CallableSpec methodSpec;
  methodSpec.name = "setNextProp1";
  methodSpec.args.emplace_back("prop1", std::string(), sen::StringType::get());
  methodSpec.transportMode = TransportMode::confirmed;
  spec.methods.emplace_back(
    methodSpec, sen::StringType::get(), sen::Constness::nonConstant, sen::NonPropertyRelated {});
  const auto writerSchema = sen::ClassType::make(spec);

  auto info = createTestInfo(&queue, takeCallsAs(42U));
  info.writerSchema = writerSchema;
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  const auto write = [](const std::string& text)
  {
    std::vector<uint8_t> buffer;
    sen::ResizableBufferWriter writer(buffer);
    sen::OutputStream out(writer);
    sen::SerializationTraits<std::string>::write(out, text);
    return buffer;
  };

  const auto receiveProperty = [&](const std::string& text)
  {
    const auto value = write(text);
    std::vector<uint8_t> state;
    sen::ResizableBufferWriter writer(state);
    sen::OutputStream out(writer);
    out.writeUInt32(writerSchema->searchPropertyByName("prop2")->getId().get());
    out.writeUInt32(static_cast<uint32_t>(value.size()));
    state.insert(state.end(), value.begin(), value.end());
    obj->initializeState(sen::makeConstSpan(state), sen::TimeStamp {100});
    return obj->getProp2();
  };
  EXPECT_EQ(receiveProperty("7"), 7U);
  const auto receiveTwo = [&]()
  {
    EXPECT_EQ(receiveProperty("seven"), 0U);
    EXPECT_EQ(receiveProperty("eight"), 0U);
  };
  EXPECT_EQ(countInTheLog("its default is shown", receiveTwo), 1U);

  // a quantity takes another way than a number
  std::vector<float64_t> received;
  sen::impl::EventBuffer<uint32_t, float64_t> buffer;
  auto guard =
    buffer.addConnection(obj.get(),
                         EventCallback<uint32_t, float64_t>(&queue,
                                                            [&](const sen::EventInfo&, uint32_t a, float64_t b)
                                                            {
                                                              received.push_back(a);
                                                              received.push_back(b);
                                                            }),
                         sen::ConnId {1});
  const auto litres = sen::QuantityType::make({"Litres", "pkg.Litres", "", sen::Float64Type::get()});
  const std::vector readerArgs = {sen::Arg {"count", {}, sen::UInt32Type::get()}, sen::Arg {"litres", {}, litres}};
  const auto receiveEvent = [&](const std::string& text)
  {
    received.clear();
    const auto argument = write(text);
    auto arguments = argument;
    arguments.insert(arguments.end(), argument.begin(), argument.end());
    obj->dispatchEventFromStream(buffer,
                                 false,
                                 readerArgs,
                                 writerSchema->searchEventByName("counted")->getId(),
                                 sen::TimeStamp {0},
                                 sen::ObjectId {1},
                                 TransportMode::confirmed,
                                 sen::makeConstSpan(arguments),
                                 obj.get());
    std::ignore = queue.executeAll();
    return received;
  };
  EXPECT_EQ(receiveEvent("7"), (std::vector<float64_t> {7.0, 7.0}));
  EXPECT_EQ(receiveEvent("seven"), (std::vector<float64_t> {0.0, 0.0}));

  const auto* readerMethod = example_class::ExampleClassInterface::meta().type()->searchMethodByName("setNextProp1");
  const auto answer = [&](const std::string& text)
  {
    std::optional<uint32_t> value;
    obj->adaptAndMakeRemoteCall<uint32_t>(readerMethod->getId(),
                                          readerMethod,
                                          TransportMode::confirmed,
                                          MethodCallback<uint32_t>(&queue,
                                                                   [&](const auto&, const auto& result)
                                                                   {
                                                                     if (result.isOk())
                                                                     {
                                                                       value = result.getValue();
                                                                     }
                                                                   }),
                                          std::string("text"));
    MethodResponseData response;
    response.callId = 42U;
    response.result = RemoteCallResult::success;
    response.returnValBuffer = std::make_shared<std::vector<uint8_t>>(write(text));
    std::ignore = obj->responseReceived(response);
    std::ignore = queue.executeAll();
    return value;
  };
  EXPECT_EQ(answer("7"), std::optional<uint32_t> {7U});
  EXPECT_EQ(answer("seven"), std::nullopt);
}

/// @test
/// Survives dispatching a writer event that carries fewer arguments than the local receiver
/// declares, no out-of-bounds read occurs.
/// @requirements(SEN-351)
TEST(RemoteObject, EventDispatch_FiltersMismatchArgs)
{
  WorkQueue queue(50, false);
  sen::CallableSpec writerSpec;
  writerSpec.name = "testEv";
  writerSpec.args.push_back(sen::Arg {"arg1", {}, sen::StringType::get()});
  writerSpec.transportMode = TransportMode::multicast;
  auto writerSchema = sen::ClassType::make(sen::ClassSpec {
    "Writer", "pkg.Writer", "", {}, {}, {sen::EventSpec {writerSpec}}, {}, {}, false, false, nullptr, nullptr});
  const auto* writerEvent = writerSchema->searchEventByName("testEv");

  auto info = createTestInfo(&queue);
  info.writerSchema = writerSchema;
  const auto obj = std::make_shared<TestRemoteObject>(std::move(info));

  const sen::impl::EventBuffer<std::string, uint32_t> evBuffer;

  std::vector readerArgs = {sen::Arg {"arg1", {}, sen::StringType::get()},
                            sen::Arg {"arg2", {}, sen::UInt32Type::get()}};

  const std::vector<uint8_t> buffer;

  obj->dispatchEventFromStream(evBuffer,
                               false,
                               readerArgs,
                               writerEvent->getId(),
                               sen::TimeStamp {0},
                               sen::ObjectId {1},
                               TransportMode::multicast,
                               sen::makeConstSpan(buffer),
                               obj.get());

  SUCCEED();
}

/// @test
/// Discards the pending callback when the object is destroyed before a response arrives, the
/// callback never fires.
/// @requirements(SEN-351)
TEST(RemoteObject, SafelyDropsPendingCallsOnDestruction)
{
  WorkQueue queue(50, false);
  queue.enable();

  bool callbackInvoked = false;

  {
    auto cb = MethodCallback<void>(&queue, [&](const auto&, const auto&) { callbackInvoked = true; });
    auto info = createTestInfo(&queue, takeCallsAs(42U));
    const auto obj = std::make_shared<TestRemoteObject>(std::move(info));
    obj->makeRemoteCall<void>(MemberHash {123U}, TransportMode::confirmed, std::move(cb));
  }

  std::ignore = queue.executeAll();

  EXPECT_FALSE(callbackInvoked);
}

/// @test
/// Waits for the proxy's own lock before writing its properties out, so that a reader on another
/// thread cannot walk them while the receiving thread is replacing them.
/// @requirements(SEN-351)
TEST(RemoteObject, WritingAllPropertiesWaitsForTheProxyLock)
{
  WorkQueue queue(50, false);
  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));

  std::atomic_bool written {false};

  obj->lock();

  std::thread reader(
    [&]()
    {
      std::vector<uint8_t> payload;
      sen::ResizableBufferWriter writer(payload);
      sen::OutputStream out(writer);
      sen::impl::writeAllPropertiesToStream(obj.get(), out);
      written.store(true);
    });

  // It is waiting for the lock this thread holds, so it cannot have finished.
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  EXPECT_FALSE(written.load());

  obj->unlock();
  reader.join();

  EXPECT_TRUE(written.load());
}

namespace
{

/// What the setters of a WritableExample proxy sent, in the order plain, light, sure.
struct SetterCalls
{
  std::vector<TransportMode> modes;
  std::vector<std::size_t> argSizes;
};

/// With a writer schema, the proxy converts the arguments to the types of the other side.
[[nodiscard]] SetterCalls setterCalls(sen::MaybeConstTypeHandle<sen::ClassType> writerSchema)
{
  WorkQueue queue(50, false);
  SetterCalls calls;

  auto info = createTestInfo(&queue,
                             [&calls](TransportMode mode,
                                      sen::ObjectOwnerId /*ownerId*/,
                                      sen::ObjectId /*objectId*/,
                                      MemberHash /*methodId*/,
                                      const sen::MemBlockPtr& args,
                                      const NoteCallFunc& /*noteCall*/) -> sen::Result<CallId, std::string>
                             {
                               calls.modes.push_back(mode);
                               calls.argSizes.push_back(args->size());
                               return sen::Ok(CallId {1U});
                             });
  info.type = example_class::WritableExampleInterface::meta();
  info.writerSchema = std::move(writerSchema);

  const auto obj = std::make_shared<example_class::WritableExampleRemoteProxy>(std::move(info));
  obj->setNextPlain(1U);
  obj->setNextLight(2U);
  obj->setNextSure(3U);
  return calls;
}

[[nodiscard]] std::vector<TransportMode> allConfirmed()
{
  return std::vector<TransportMode>(3U, TransportMode::confirmed);
}

}  // namespace

/// @test
/// Setting a remote property is always confirmed, whatever the property says
TEST(RemoteObject, SettingARemotePropertyIsAlwaysConfirmed)
{
  const auto calls = setterCalls(std::nullopt);

  EXPECT_EQ(calls.modes, allConfirmed());
  EXPECT_EQ(calls.argSizes, std::vector<std::size_t>(3U, sizeof(uint32_t)));
}

/// @test
/// The same when the two sides have different types
TEST(RemoteObject, SettingARemotePropertyOfAnotherTypeIsAlwaysConfirmed)
{
  sen::ClassSpec spec;
  spec.name = "WritableExample";
  spec.qualifiedName = "example_class.WritableExample";
  spec.properties.emplace_back(
    "plain", "", sen::UInt64Type::get(), sen::PropertyCategory::dynamicRW, TransportMode::multicast);
  spec.properties.emplace_back(
    "light", "", sen::UInt64Type::get(), sen::PropertyCategory::dynamicRW, TransportMode::unicast);
  spec.properties.emplace_back(
    "sure", "", sen::UInt64Type::get(), sen::PropertyCategory::dynamicRW, TransportMode::confirmed);

  const auto calls = setterCalls(sen::ClassType::make(spec));

  EXPECT_EQ(calls.modes, allConfirmed());
  // u64 arguments show that the values were converted
  EXPECT_EQ(calls.argSizes, std::vector<std::size_t>(3U, sizeof(uint64_t)));
}

/// @test
/// A value that cannot be read leaves its property as it was, and the other values of the message are taken.
/// @requirements(SEN-351)
TEST(RemoteObject, AValueThatCannotBeReadLeavesItsPropertyAsItWas)
{
  const auto makeUpdate = [](const std::string& text, uint32_t announcedLength, uint32_t number)
  {
    const auto* meta = example_class::ExampleClassInterface::meta().type();
    std::vector<uint8_t> update;
    sen::ResizableBufferWriter writer(update);
    sen::OutputStream out(writer);
    out.writeUInt32(meta->searchPropertyByName("prop1")->getId().get());
    out.writeUInt32(static_cast<uint32_t>(sizeof(uint32_t) + text.size()));
    out.writeUInt32(announcedLength);
    for (const auto character: text)
    {
      out.writeUInt8(static_cast<uint8_t>(character));
    }
    out.writeUInt32(meta->searchPropertyByName("prop2")->getId().get());
    out.writeUInt32(sizeof(uint32_t));
    out.writeUInt32(number);
    return update;
  };

  WorkQueue queue(50, false);
  queue.enable();
  const auto obj = std::make_shared<TestRemoteObject>(createTestInfo(&queue));
  int changes = 0;
  auto guard = obj->onProp1Changed({&queue, [&changes]() { ++changes; }});

  const auto receive = [&](const std::vector<uint8_t>& update, int64_t time)
  {
    obj->propertyUpdatesReceived(update, sen::TimeStamp {time});
    static_cast<sen::impl::ProxyObject&>(*obj).drainInputs();
  };
  receive(makeUpdate("one", 3U, 1U), 1);
  receive(makeUpdate("two", 3U, 2U), 2);

  // it announces more characters than its size holds
  EXPECT_ANY_THROW(receive(makeUpdate("six", 6U, 3U), 3));
  static_cast<sen::impl::ProxyObject&>(*obj).drainInputs();

  EXPECT_EQ(obj->getProp1(), "two");
  EXPECT_EQ(obj->getProp2(), 3U);
  EXPECT_EQ(obj->getLastCommitTime(), sen::TimeStamp {3});

  while (queue.executeAll())
  {
  }
  EXPECT_EQ(changes, 2);
}

/// @test
/// A proxy is drained twice after new values: an update, a first state or a copy.
/// @requirements(SEN-351)
TEST(RemoteObject, DrainsOnlyAfterNewValues)
{
  WorkQueue queue(50, false);
  const auto obj = std::make_shared<DrainCountingRemoteObject>(createTestInfo(&queue));
  const auto drainFiveTimes = [&obj]()
  {
    for (int i = 0; i < 5; ++i)
    {
      obj->drainInputsIfNeeded();
    }
  };

  drainFiveTimes();
  EXPECT_EQ(obj->getDrainCount(), 2);

  const auto update = makeProp2Update(7U);
  obj->propertyUpdatesReceived(sen::makeConstSpan(update), sen::TimeStamp {1});
  drainFiveTimes();
  EXPECT_EQ(obj->getDrainCount(), 4);

  obj->initializeState(sen::makeConstSpan(update), sen::TimeStamp {2});
  drainFiveTimes();
  EXPECT_EQ(obj->getDrainCount(), 6);

  const auto other = std::make_shared<TestRemoteObject>(createTestInfo(&queue));
  static_cast<sen::impl::RemoteObject&>(*obj).copyStateFrom(*other);
  drainFiveTimes();
  EXPECT_EQ(obj->getDrainCount(), 8);
}

/// @test
/// A proxy drained only when needed shows and tells the same as one drained every cycle.
/// @requirements(SEN-351)
TEST(RemoteObject, ASkippedDrainChangesNothing)
{
  WorkQueue queue(50, false);
  queue.enable();

  const auto always = std::make_shared<DrainCountingRemoteObject>(createTestInfo(&queue));
  const auto whenNeeded = std::make_shared<DrainCountingRemoteObject>(createTestInfo(&queue));
  const auto* prop2 = example_class::ExampleClassInterface::meta().type()->searchPropertyByName("prop2");

  int alwaysTold = 0;
  int whenNeededTold = 0;
  auto alwaysGuard = always->onPropertyChangedUntyped(
    prop2, EventCallback<VarList>(&queue, [&](const auto&, const auto&) { ++alwaysTold; }));
  auto whenNeededGuard = whenNeeded->onPropertyChangedUntyped(
    prop2, EventCallback<VarList>(&queue, [&](const auto&, const auto&) { ++whenNeededTold; }));

  // the value that arrives in each cycle, 0 for none
  const std::vector<uint32_t> arrivals {0U, 5U, 0U, 0U, 6U, 7U, 7U, 0U, 0U, 8U, 0U, 0U};

  for (std::size_t cycle = 0; cycle < arrivals.size(); ++cycle)
  {
    if (arrivals[cycle] != 0U)
    {
      const auto update = makeProp2Update(arrivals[cycle]);
      always->propertyUpdatesReceived(sen::makeConstSpan(update), sen::TimeStamp {static_cast<int64_t>(cycle)});
      whenNeeded->propertyUpdatesReceived(sen::makeConstSpan(update), sen::TimeStamp {static_cast<int64_t>(cycle)});
    }

    always->drainInputs();
    whenNeeded->drainInputsIfNeeded();
    std::ignore = queue.executeAll();

    EXPECT_EQ(whenNeeded->getProp2(), always->getProp2()) << "cycle " << cycle;
    EXPECT_EQ(whenNeededTold, alwaysTold) << "cycle " << cycle;
  }

  EXPECT_EQ(alwaysTold, 5);
  EXPECT_LT(whenNeeded->getDrainCount(), always->getDrainCount());
}

namespace
{

/// prop2 whole, then only a part of prop1.
std::vector<uint8_t> makeCutShortUpdate(uint32_t value)
{
  const auto* prop1 = example_class::ExampleClassInterface::meta().type()->searchPropertyByName("prop1");

  std::vector<uint8_t> cut;
  sen::ResizableBufferWriter writer(cut);
  sen::OutputStream out(writer);
  out.writeUInt32(prop1->getId().get());
  out.writeUInt32(104U);  // the size of the value
  out.writeUInt32(100U);  // the length of the string

  auto update = makeProp2Update(value);
  update.insert(update.end(), cut.begin(), cut.end());
  return update;
}

}  // namespace

/// @test
/// An update of which only a part can be read is still drained: what was read before it shows.
/// @requirements(SEN-351)
TEST(RemoteObject, AHalfReadUpdateIsStillDrained)
{
  WorkQueue queue(50, false);
  queue.enable();

  const auto obj = std::make_shared<DrainCountingRemoteObject>(createTestInfo(&queue));
  for (int i = 0; i < 5; ++i)  // use up the drains a new proxy has
  {
    obj->drainInputsIfNeeded();
  }

  const auto update = makeCutShortUpdate(7U);
  EXPECT_ANY_THROW(obj->propertyUpdatesReceived(sen::makeConstSpan(update), sen::TimeStamp {1}));
  obj->drainInputsIfNeeded();

  EXPECT_EQ(obj->getProp2(), 7U);
}

/// @test
/// A first state of which only a part can be read is still drained.
/// @requirements(SEN-351)
TEST(RemoteObject, AHalfReadFirstStateIsStillDrained)
{
  WorkQueue queue(50, false);
  queue.enable();

  const auto obj = std::make_shared<DrainCountingRemoteObject>(createTestInfo(&queue));
  for (int i = 0; i < 5; ++i)  // use up the drains a new proxy has
  {
    obj->drainInputsIfNeeded();
  }
  const auto drainsBefore = obj->getDrainCount();

  const auto state = makeCutShortUpdate(7U);
  EXPECT_ANY_THROW(obj->initializeState(sen::makeConstSpan(state), sen::TimeStamp {1}));
  obj->drainInputsIfNeeded();

  EXPECT_EQ(obj->getDrainCount(), drainsBefore + 1);
  EXPECT_EQ(obj->getProp2(), 7U);
}
