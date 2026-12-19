// === native_object_test.cpp ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "../support/call_errors.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/detail/event_buffer.h"
#include "sen/core/obj/detail/native_object_impl.h"
#include "sen/core/obj/detail/property_flags.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/native_object.h"
#include "sen/core/obj/object.h"

// generated code
#include "stl/example_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace sen::kernel::impl
{

class Runner
{
public:
  static void setRegistrationTime(NativeObject* obj, const TimeStamp timeStamp) { obj->setRegistrationTime(timeStamp); }
  static TimeStamp getRegistrationTime(const NativeObject* obj) { return obj->getRegistrationTime(); }
  static void setQueues(NativeObject* obj,
                        sen::impl::WorkQueue* workQueue,
                        sen::impl::SerializableEventQueue* eventQueue)
  {
    obj->setQueues(workQueue, eventQueue);
  }
};

}  // namespace sen::kernel::impl

namespace
{

class ExceptionThrowingObject final: public example_class::ExampleClassBase
{
public:
  using ExampleClassBase::ExampleClassBase;

  void throwError() const
  {
    std::ignore = this->getName();
    throw std::runtime_error("Test exception");
  }

  void throwErrorConst() const
  {
    std::ignore = this->getName();
    throw std::runtime_error("Test const exception");
  }

  int throwNonVoid() const
  {
    std::ignore = this->getName();
    throw std::runtime_error("Non-void err");
  }

  void testAsyncCall(sen::MethodCallback<void>&& cb)
  {
    senImplAsyncCall(this, std::move(cb), &ExceptionThrowingObject::throwError, false);
  }

  void testAsyncCallConst(sen::MethodCallback<void>&& cb) const
  {
    senImplAsyncCall(this, std::move(cb), &ExceptionThrowingObject::throwErrorConst, false);
  }

  void testAsyncCallNonVoid(sen::MethodCallback<int>&& cb) const
  {
    senImplAsyncCall(this, std::move(cb), &ExceptionThrowingObject::throwNonVoid, false);
  }
};

class DeferredObject final: public example_class::ExampleClassBase
{
public:
  using ExampleClassBase::ExampleClassBase;

  void deferredMethod(std::promise<int> promise) const
  {
    std::ignore = this->getName();
    promise.set_value(42);
  }

  void deferredMethodVoid(std::promise<void> promise) const
  {
    std::ignore = this->getName();
    promise.set_value();
  }

  void deferredMethodException(std::promise<int> /*promise*/) const
  {
    std::ignore = this->getName();
    throw std::runtime_error("Deferred execution failed immediately");
  }

  void testDeferredCall(sen::MethodCallback<int>&& cb)
  {
    senImplAsyncDeferredCall(this, std::move(cb), &DeferredObject::deferredMethod, false);
  }

  void testDeferredCallVoid(sen::MethodCallback<void>&& cb)
  {
    senImplAsyncDeferredCall(this, std::move(cb), &DeferredObject::deferredMethodVoid, false);
  }

  void testDeferredCallException(sen::MethodCallback<int>&& cb)
  {
    senImplAsyncDeferredCall(this, std::move(cb), &DeferredObject::deferredMethodException, false);
  }
};

class ReturnObject final: public example_class::ExampleClassBase
{
public:
  using ExampleClassBase::ExampleClassBase;

  sen::Duration getDuration() const
  {
    std::ignore = this->getName();
    return sen::Duration {42};
  }

  void testAsyncReturn(sen::MethodCallback<sen::Duration>&& cb) const
  {
    senImplAsyncCall(this, std::move(cb), &ReturnObject::getDuration, false);
  }
};

class ConstReturnObject final: public example_class::ExampleClassBase
{
public:
  using ExampleClassBase::ExampleClassBase;

  int getValueConst() const
  {
    std::ignore = this->getName();
    return 100;
  }

  void testAsyncConst(sen::MethodCallback<int>&& cb) const
  {
    senImplAsyncCall(this, std::move(cb), &ConstReturnObject::getValueConst, false);
  }
};

class VariantThrowingObject final: public example_class::ExampleClassBase
{
public:
  using ExampleClassBase::ExampleClassBase;
  void senImplVariantCall(const sen::MemberHash methodId,
                          const sen::VarList& args,
                          sen::VariantCallForwarder&& fwd) override
  {
    std::ignore = methodId;
    std::ignore = args;
    fwd([](sen::Var&) { throw std::runtime_error("Variant error"); });
  }
};

struct PublicNativeObject final: example_class::ExampleClassBase
{
  using ExampleClassBase::commit;
  using ExampleClassBase::ExampleClassBase;
  using ExampleClassBase::senImplWriteChangedPropertiesToStream;
  using NativeObject::senImplEventEmitted;
};

}  // namespace

/// @test
/// Defaults needsPreDrainOrPreCommit to false, runs preDrain and preCommit as no-ops, and returns
/// itself from asNativeObject.
/// @requirements(SEN-351)
TEST(NativeObject, DefaultVirtualMethods)
{
  PublicNativeObject obj("TestObj");

  EXPECT_FALSE(obj.needsPreDrainOrPreCommit());

  EXPECT_NO_THROW({
    obj.preDrain();
    obj.preCommit();
  });

  const PublicNativeObject* constObj = &obj;
  EXPECT_EQ(constObj->asNativeObject(), &obj);
  EXPECT_EQ(obj.asNativeObject(), &obj);
}

/// @test
/// Stores the registration time set through the kernel-side accessor and returns it unchanged.
/// @requirements(SEN-351)
TEST(NativeObject, RegistrationTime)
{
  PublicNativeObject obj("TestObj");

  sen::kernel::impl::Runner::setRegistrationTime(&obj, sen::TimeStamp {12345});
  EXPECT_EQ(sen::kernel::impl::Runner::getRegistrationTime(&obj).sinceEpoch().getNanoseconds(), 12345);
}

/// @test
/// Invokes an untyped property-changed subscription after the property is set and committed and
/// the work queue runs.
/// @requirements(SEN-574)
TEST(NativeObject, OnPropertyChangedUntyped)
{
  const auto obj = std::make_shared<PublicNativeObject>("TestObj");
  sen::impl::getWorkQueue(obj.get())->enable();

  const auto* prop = obj->getClass()->searchPropertyByName("prop1");

  bool invoked = false;
  auto cb = sen::EventCallback<sen::VarList>(sen::impl::getWorkQueue(obj.get()),
                                             [&](const sen::EventInfo&, sen::VarList) { invoked = true; });

  auto guard = obj->onPropertyChangedUntyped(prop, std::move(cb));

  obj->setNextProp1("updated");
  obj->commit(sen::TimeStamp {100});

  while (sen::impl::getWorkQueue(obj.get())->executeAll())
  {
  }

  EXPECT_TRUE(invoked);
}

/// @test
/// Invokes an untyped event subscription when the subscribed event is emitted and the work queue
/// runs.
/// @requirements(SEN-574)
TEST(NativeObject, UntypedEventSubscription)
{
  const auto obj = std::make_shared<PublicNativeObject>("TestObj");
  sen::impl::getWorkQueue(obj.get())->enable();
  const auto* ev = obj->getClass()->searchEventByName("prop1Changed");

  bool invoked = false;
  auto cb = sen::EventCallback<sen::VarList>(sen::impl::getWorkQueue(obj.get()),
                                             [&](const sen::EventInfo&, sen::VarList) { invoked = true; });

  auto guard = obj->onEventUntyped(ev, std::move(cb));

  obj->senImplEventEmitted(ev->getId(), [] { return sen::VarList {}; }, sen::EventInfo {sen::TimeStamp {100}});

  while (sen::impl::getWorkQueue(obj.get())->executeAll())
  {
  }

  EXPECT_TRUE(invoked);
}

/// @test
/// Stops invoking an untyped property-changed callback once its connection guard goes out of
/// scope.
/// @requirements(SEN-574)
TEST(NativeObject, UntypedConnectionRemoval)
{
  const auto obj = std::make_shared<PublicNativeObject>("TestObj");
  sen::impl::getWorkQueue(obj.get())->enable();
  const auto* prop = obj->getClass()->searchPropertyByName("prop1");

  bool invoked = false;

  {
    auto cb = sen::EventCallback<sen::VarList>(sen::impl::getWorkQueue(obj.get()),
                                               [&](const sen::EventInfo&, sen::VarList) { invoked = true; });
    auto guard = obj->onPropertyChangedUntyped(prop, std::move(cb));
  }

  obj->setNextProp1("updated");
  obj->commit(sen::TimeStamp {100});

  while (sen::impl::getWorkQueue(obj.get())->executeAll())
  {
  }

  EXPECT_FALSE(invoked);
}

/// @test
/// Survives subscribing to property changes with a default-constructed, invalid callback.
/// @requirements(SEN-574)
TEST(NativeObject, InvalidatedCallbackConnection)
{
  const auto obj = std::make_shared<PublicNativeObject>("TestObj");
  const auto* prop = obj->getClass()->searchPropertyByName("prop1");

  sen::EventCallback<sen::VarList> emptyCb;
  auto guard = obj->onPropertyChangedUntyped(prop, std::move(emptyCb));

  SUCCEED();
}

/// @test
/// Survives subscribing to an untyped event with a default-constructed, invalid callback.
/// @requirements(SEN-574)
TEST(NativeObject, InvalidatedCallbackConnectionEvent)
{
  const auto obj = std::make_shared<PublicNativeObject>("TestObj");
  const auto* ev = obj->getClass()->searchEventByName("prop1Changed");

  sen::EventCallback<sen::VarList> emptyCb;
  auto guard = obj->onEventUntyped(ev, std::move(emptyCb));

  SUCCEED();
}

/// @test
/// Reads back an untyped property write through getNextPropertyUntyped, and through
/// getPropertyUntyped after a commit.
/// @requirements(SEN-351)
TEST(NativeObject, UntypedPropertyGetSet)
{
  PublicNativeObject obj("TestObj");
  const auto* prop = obj.getClass()->searchPropertyByName("prop1");

  obj.setNextPropertyUntyped(prop, sen::Var(std::string("untyped_val")));
  EXPECT_EQ(obj.getNextPropertyUntyped(prop).get<std::string>(), "untyped_val");

  obj.commit(sen::TimeStamp {100});
  EXPECT_EQ(obj.getPropertyUntyped(prop).get<std::string>(), "untyped_val");
}

/// @test
/// Reports an error to the callback when the target object is destroyed before its queued untyped
/// invocation executes.
/// @requirements(SEN-351)
TEST(NativeObject, AsyncCallObjectDestroyed)
{
  sen::impl::WorkQueue queue(50, false);
  queue.enable();

  bool errorHit = false;

  {
    auto callBack =
      sen::MethodCallback<sen::Var>(&queue, [&](const auto&, const auto& res) { errorHit = res.isError(); });
    const auto obj = std::make_shared<PublicNativeObject>("TestObj");
    sen::kernel::impl::Runner::setQueues(obj.get(), &queue, nullptr);

    const auto* method = obj->getClass()->searchMethodByName("setNextProp1");
    obj->invokeUntyped(method, {sen::Var(std::string("val"))}, std::move(callBack));
  }

  while (queue.executeAll())
  {
  }

  EXPECT_TRUE(errorHit);
}

/// @test
/// Reports an error to the callback when the object behind a queued void-returning async call is
/// destroyed before the queue runs.
/// @requirements(SEN-351)
TEST(NativeObject, AsyncCallNonConstObjectDestroyed)
{
  sen::impl::WorkQueue queue(50, false);
  queue.enable();

  bool errorHit = false;

  {
    auto callBack = sen::MethodCallback<void>(&queue, [&](const auto&, const auto& res) { errorHit = res.isError(); });
    const auto obj = std::make_shared<ExceptionThrowingObject>("ThrowObj");
    sen::kernel::impl::Runner::setQueues(obj.get(), &queue, nullptr);

    obj->testAsyncCall(std::move(callBack));
  }

  while (queue.executeAll())
  {
  }

  EXPECT_TRUE(errorHit);
}

/// @test
/// Reports an error to the callback when the object behind a queued const int-returning async call
/// is destroyed before the queue runs.
/// @requirements(SEN-351)
TEST(NativeObject, AsyncCallObjectDestroyedConst)
{
  sen::impl::WorkQueue queue(50, false);
  queue.enable();

  bool errorHit = false;

  {
    auto callBack = sen::MethodCallback<int>(&queue, [&](const auto&, const auto& res) { errorHit = res.isError(); });
    const auto obj = std::make_shared<ConstReturnObject>("ConstObj");
    sen::kernel::impl::Runner::setQueues(obj.get(), &queue, nullptr);

    obj->testAsyncConst(std::move(callBack));
  }

  while (queue.executeAll())
  {
  }

  EXPECT_TRUE(errorHit);
}

/// @test
/// Reports an error to the callback when the object behind a queued Duration-returning async call
/// is destroyed before the queue runs.
/// @requirements(SEN-351)
TEST(NativeObject, AsyncCallTemplateObjectDestroyed)
{
  sen::impl::WorkQueue queue(50, false);
  queue.enable();

  bool errorHit = false;

  {
    auto callBack =
      sen::MethodCallback<sen::Duration>(&queue, [&](const auto&, const auto& res) { errorHit = res.isError(); });
    const auto obj = std::make_shared<ReturnObject>("TestObj");
    sen::kernel::impl::Runner::setQueues(obj.get(), &queue, nullptr);

    obj->testAsyncReturn(std::move(callBack));
  }

  while (queue.executeAll())
  {
  }

  EXPECT_TRUE(errorHit);
}

/// @test
/// Reports an error to the callback when the object behind a queued deferred async call is
/// destroyed before the queue runs.
/// @requirements(SEN-351)
TEST(NativeObject, DeferredCallObjectDestroyed)
{
  sen::impl::WorkQueue queue(50, false);
  queue.enable();

  bool errorHit = false;

  {
    auto callBack = sen::MethodCallback<int>(&queue, [&](const auto&, const auto& res) { errorHit = res.isError(); });
    const auto obj = std::make_shared<DeferredObject>("TestObj");
    sen::kernel::impl::Runner::setQueues(obj.get(), &queue, nullptr);

    obj->testDeferredCall(std::move(callBack));
  }

  while (queue.executeAll())
  {
  }

  EXPECT_TRUE(errorHit);
}

/// @test
/// Delivers the return value 100 to the callback when a const async call runs with the object
/// still alive.
/// @requirements(SEN-351)
TEST(NativeObject, AsyncCallConstSuccess)
{
  sen::impl::WorkQueue queue(50, false);
  queue.enable();
  const auto obj = std::make_shared<ConstReturnObject>("ConstObj");
  sen::kernel::impl::Runner::setQueues(obj.get(), &queue, nullptr);

  int val = 0;
  auto cb = sen::MethodCallback<int>(&queue,
                                     [&](const auto&, const auto& res)
                                     {
                                       if (res.isOk())
                                       {
                                         val = res.getValue();
                                       }
                                     });

  obj->testAsyncConst(std::move(cb));

  while (queue.executeAll())
  {
  }

  EXPECT_EQ(val, 100);
}

/// @test
/// Delivers the Duration return value of an async call to the method callback once the work queue
/// runs.
/// @requirements(SEN-351)
TEST(NativeObject, ExecuteCallWithArgsNonVoid)
{
  const auto obj = std::make_shared<ReturnObject>("RetObj");
  sen::impl::getWorkQueue(obj.get())->enable();

  sen::Duration val;
  auto cb = sen::MethodCallback<sen::Duration>(sen::impl::getWorkQueue(obj.get()),
                                               [&](const auto&, const auto& res)
                                               {
                                                 if (res.isOk())
                                                 {
                                                   val = res.getValue();
                                                 }
                                               });
  obj->testAsyncReturn(std::move(cb));

  while (sen::impl::getWorkQueue(obj.get())->executeAll())
  {
  }

  EXPECT_EQ(val.getNanoseconds(), 42);
}

/// @test
/// Converts exceptions thrown by const and non-const async methods into error results on their
/// callbacks.
/// @requirements(SEN-351)
TEST(NativeObject, ExecuteCallWithArgsException)
{
  const auto obj = std::make_shared<ExceptionThrowingObject>("ThrowObj");
  sen::impl::getWorkQueue(obj.get())->enable();

  bool nonConstCaught = false;
  auto cb1 = sen::MethodCallback<void>(sen::impl::getWorkQueue(obj.get()),
                                       [&](const auto&, const auto& res) { nonConstCaught = res.isError(); });

  obj->testAsyncCall(std::move(cb1));

  bool constCaught = false;
  auto cb2 = sen::MethodCallback<void>(sen::impl::getWorkQueue(obj.get()),
                                       [&](const auto&, const auto& res) { constCaught = res.isError(); });

  obj->testAsyncCallConst(std::move(cb2));

  while (sen::impl::getWorkQueue(obj.get())->executeAll())
  {
  }

  EXPECT_TRUE(nonConstCaught);
  EXPECT_TRUE(constCaught);
}

/// @test
/// Converts an exception thrown by a value-returning async method into an error result on the
/// callback.
/// @requirements(SEN-351)
TEST(NativeObject, ExecuteCallWithArgsNonVoidException)
{
  sen::impl::WorkQueue queue(50, false);
  queue.enable();
  const auto obj = std::make_shared<ExceptionThrowingObject>("ThrowObj");
  sen::kernel::impl::Runner::setQueues(obj.get(), &queue, nullptr);

  bool errorHit = false;
  auto cb = sen::MethodCallback<int>(&queue, [&](const auto&, const auto& res) { errorHit = res.isError(); });

  obj->testAsyncCallNonVoid(std::move(cb));

  while (queue.executeAll())
  {
  }

  EXPECT_TRUE(errorHit);
}

/// @test
/// Resolves deferred async calls through their promises, a void call completes, a value call
/// delivers 42, and an immediately throwing call reports an error.
/// @requirements(SEN-351)
TEST(NativeObject, DeferredCalls)
{
  const auto obj = std::make_shared<DeferredObject>("DefObj");
  sen::impl::getWorkQueue(obj.get())->enable();

  bool voidSuccess = false;
  auto cbVoid = sen::MethodCallback<void>(sen::impl::getWorkQueue(obj.get()),
                                          [&](const auto&, const auto& res) { voidSuccess = res.isOk(); });
  obj->testDeferredCallVoid(std::move(cbVoid));

  int resultValue = 0;
  auto cbVal = sen::MethodCallback<int>(sen::impl::getWorkQueue(obj.get()),
                                        [&](const auto&, const auto& res)
                                        {
                                          if (res.isOk())
                                          {
                                            resultValue = res.getValue();
                                          }
                                        });
  obj->testDeferredCall(std::move(cbVal));

  bool exceptionCaught = false;
  auto cbEx = sen::MethodCallback<int>(sen::impl::getWorkQueue(obj.get()),
                                       [&](const auto&, const auto& res) { exceptionCaught = res.isError(); });
  obj->testDeferredCallException(std::move(cbEx));

  while (sen::impl::getWorkQueue(obj.get())->executeAll())
  {
  }

  EXPECT_TRUE(voidSuccess);
  EXPECT_EQ(resultValue, 42);
  EXPECT_TRUE(exceptionCaught);
}

/// @test
/// Reports an error from invokeUntyped both for a missing argument and for an argument of the
/// wrong type.
/// @requirements(SEN-351)
TEST(NativeObject, VariantCallCatchesExceptions)
{
  const auto obj = std::make_shared<PublicNativeObject>("ThrowObj");
  sen::impl::getWorkQueue(obj.get())->enable();

  const auto* method = obj->getClass()->searchMethodByName("setNextProp2");

  bool catchAllHit = false;
  auto cb1 = sen::MethodCallback<sen::Var>(sen::impl::getWorkQueue(obj.get()),
                                           [&](const auto&, const auto& res) { catchAllHit = res.isError(); });

  obj->invokeUntyped(method, {}, std::move(cb1));

  bool runtimeErrorHit = false;
  auto cb2 = sen::MethodCallback<sen::Var>(sen::impl::getWorkQueue(obj.get()),
                                           [&](const auto&, const auto& res) { runtimeErrorHit = res.isError(); });

  const sen::KeyedVar keyed(1, std::make_shared<sen::Var>(2));
  obj->invokeUntyped(method, {sen::Var(keyed)}, std::move(cb2));

  while (sen::impl::getWorkQueue(obj.get())->executeAll())
  {
  }

  EXPECT_TRUE(catchAllHit);
  EXPECT_TRUE(runtimeErrorHit);
}

/// @test
/// Catches a runtime error thrown inside the variant-call forwarder and reports it as an error
/// result to the callback.
/// @requirements(SEN-351)
TEST(NativeObject, VariantCallCatchesRuntimeError)
{
  sen::impl::WorkQueue queue(50, false);
  queue.enable();
  const auto obj = std::make_shared<VariantThrowingObject>("ThrowObj");
  sen::kernel::impl::Runner::setQueues(obj.get(), &queue, nullptr);
  const auto* method = obj->getClass()->searchMethodByName("setNextProp1");

  bool caught = false;
  auto cb = sen::MethodCallback<sen::Var>(&queue, [&](const auto&, const auto& res) { caught = res.isError(); });

  obj->invokeUntyped(method, {}, std::move(cb));

  while (queue.executeAll())
  {
  }

  EXPECT_TRUE(caught);
}

/// @test
/// A by-name call whose object is destroyed before the call runs answers a MethodCallError with the reason
/// objectNoLongerExists, so a caller can tell this case by type instead of by the message.
/// @requirements(SEN-351)
TEST(NativeObject, VariantCallOnADeletedObjectAnswersObjectNoLongerExists)
{
  sen::impl::WorkQueue queue(50, false);
  queue.enable();
  auto obj = std::make_shared<PublicNativeObject>("GoneObj");
  sen::kernel::impl::Runner::setQueues(obj.get(), &queue, nullptr);
  const auto* method = obj->getClass()->searchMethodByName("setNextProp1");

  std::optional<sen::MethodCallErrorReason> reason;
  bool answered = false;
  auto cb = sen::MethodCallback<sen::Var>(&queue,
                                          [&](const auto&, const auto& res)
                                          {
                                            answered = true;
                                            ASSERT_TRUE(res.isError());
                                            reason = sen::test::reasonOf(res.getError());
                                          });

  obj->invokeUntyped(method, {}, std::move(cb));
  obj.reset();  // gone before the queued work runs

  while (queue.executeAll())
  {
  }

  EXPECT_TRUE(answered);
  ASSERT_TRUE(reason.has_value());
  EXPECT_EQ(*reason, sen::MethodCallErrorReason::objectNoLongerExists);
}

/// @test
/// A call on an object that a runner has unregistered is answered through the caller's own queue with objectRemoved,
/// whether the call is made by name, typed, typed on a const method, or deferred.
/// @requirements(SEN-351)
TEST(NativeObject, ACallOnARemovedObjectAnswersObjectRemoved)
{
  sen::impl::WorkQueue callerQueue(50, false);
  callerQueue.enable();
  sen::impl::WorkQueue runnerQueue(50, false);
  const auto removeFromRunner = [&](sen::NativeObject& object)
  {
    sen::kernel::impl::Runner::setQueues(&object, &runnerQueue, nullptr);  // registered
    sen::kernel::impl::Runner::setQueues(&object, nullptr, nullptr);       // then unregistered, as a runner does
  };

  const auto byName = std::make_shared<PublicNativeObject>("Unregistered");
  removeFromRunner(*byName);
  const auto* method = byName->getClass()->searchMethodByName("setNextProp1");
  std::optional<sen::MethodCallErrorReason> byNameReason;
  auto byNameCb = sen::MethodCallback<sen::Var>(&callerQueue,
                                                [&](const auto&, const auto& res)
                                                {
                                                  ASSERT_TRUE(res.isError());
                                                  byNameReason = sen::test::reasonOf(res.getError());
                                                });
  byName->invokeUntyped(method, {}, std::move(byNameCb));

  const auto typed = std::make_shared<ExceptionThrowingObject>("UnregisteredTyped");
  removeFromRunner(*typed);
  std::optional<sen::MethodCallErrorReason> typedReason;
  auto typedCb = sen::MethodCallback<void>(&callerQueue,
                                           [&](const auto&, const auto& res)
                                           {
                                             ASSERT_TRUE(res.isError());
                                             typedReason = sen::test::reasonOf(res.getError());
                                           });
  typed->testAsyncCall(std::move(typedCb));

  const auto constTyped = std::make_shared<ConstReturnObject>("UnregisteredConst");
  removeFromRunner(*constTyped);
  std::optional<sen::MethodCallErrorReason> constReason;
  auto constCb = sen::MethodCallback<int>(&callerQueue,
                                          [&](const auto&, const auto& res)
                                          {
                                            ASSERT_TRUE(res.isError());
                                            constReason = sen::test::reasonOf(res.getError());
                                          });
  constTyped->testAsyncConst(std::move(constCb));

  const auto deferred = std::make_shared<DeferredObject>("UnregisteredDeferred");
  removeFromRunner(*deferred);
  std::optional<sen::MethodCallErrorReason> deferredReason;
  auto deferredCb = sen::MethodCallback<int>(&callerQueue,
                                             [&](const auto&, const auto& res)
                                             {
                                               ASSERT_TRUE(res.isError());
                                               deferredReason = sen::test::reasonOf(res.getError());
                                             });
  deferred->testDeferredCall(std::move(deferredCb));

  while (callerQueue.executeAll())
  {
  }

  ASSERT_TRUE(byNameReason.has_value());
  EXPECT_EQ(*byNameReason, sen::MethodCallErrorReason::objectRemoved);
  ASSERT_TRUE(typedReason.has_value());
  EXPECT_EQ(*typedReason, sen::MethodCallErrorReason::objectRemoved);
  ASSERT_TRUE(constReason.has_value());
  EXPECT_EQ(*constReason, sen::MethodCallErrorReason::objectRemoved);
  ASSERT_TRUE(deferredReason.has_value());
  EXPECT_EQ(*deferredReason, sen::MethodCallErrorReason::objectRemoved);
}

/// @test
/// Reads typed values out of a VarMap, tryGetFromMap keeps the fallback on a missing key while
/// getFromMap throws, and validators run only when the key is present.
/// @requirements(SEN-351)
TEST(NativeObjectImpl, MapHelpers)
{
  sen::VarMap map;
  map["test_key"] = sen::Var(42U);

  uint32_t val1 = 0U;
  bool validCalled1 = false;
  sen::impl::tryGetFromMap<uint32_t>("test_key", map, val1, [&](const uint32_t&) { validCalled1 = true; });
  EXPECT_EQ(val1, 42U);
  EXPECT_TRUE(validCalled1);

  uint32_t valNoVal = 0U;
  sen::impl::tryGetFromMap<uint32_t>("test_key", map, valNoVal);
  EXPECT_EQ(valNoVal, 42U);

  uint32_t val2 = 99U;
  bool validCalled2 = false;
  sen::impl::tryGetFromMap<uint32_t>("missing_key", map, val2, [&](const uint32_t&) { validCalled2 = true; });
  EXPECT_EQ(val2, 99U);
  EXPECT_FALSE(validCalled2);

  bool validCalled3 = false;
  const auto val3 = sen::impl::getFromMap<uint32_t>("test_key", map, [&](const uint32_t&) { validCalled3 = true; });
  EXPECT_EQ(val3, 42U);
  EXPECT_TRUE(validCalled3);

  const auto val4 = sen::impl::getFromMap<uint32_t>("test_key", map);
  EXPECT_EQ(val4, 42U);

  EXPECT_ANY_THROW(sen::impl::getFromMap<uint32_t>("missing_key", map));
}

/// @test
/// Initializes properties from a VarMap passed to the constructor and leaves the map readable
/// through getFromMap afterwards.
/// @requirements(SEN-351)
TEST(NativeObject, ConstructorWithVarMap)
{
  sen::VarMap map;
  map["prop1"] = sen::Var(std::string("hello_var"));
  map["prop2"] = sen::Var(42U);
  const example_class::ExampleClassBase obj("test_varMap", map);

  EXPECT_EQ(obj.getProp1(), "hello_var");
  EXPECT_EQ(obj.getProp2(), 42U);

  bool validCalled = false;
  const auto val = sen::impl::getFromMap<uint32_t>("prop2", map, [&](const uint32_t& v) { validCalled = v == 42U; });

  EXPECT_EQ(val, 42U);
  EXPECT_TRUE(validCalled);
}

/// @test
/// Round-trips string, TimeStamp, and Duration variants through variantToStream and
/// variantFromStream.
/// @requirements(SEN-351)
TEST(NativeObjectImpl, VariantStreamHelpers)
{
  std::vector<uint8_t> buffer;
  sen::ResizableBufferWriter writer(buffer);
  sen::OutputStream out(writer);

  const sen::Var vStr(std::string("test_stream"));
  sen::impl::variantToStream<std::string>(out, vStr);

  const sen::Var vTs(sen::TimeStamp {12345});
  sen::impl::variantToStream<sen::TimeStamp>(out, vTs);

  const sen::Var vDur(sen::Duration {67890});
  sen::impl::variantToStream<sen::Duration>(out, vDur);

  sen::InputStream in(sen::makeConstSpan(buffer));
  const sen::Var resultStr = sen::impl::variantFromStream<std::string>(in);
  EXPECT_EQ(resultStr.get<std::string>(), "test_stream");

  const sen::Var resultTs = sen::impl::variantFromStream<sen::TimeStamp>(in);
  EXPECT_EQ(resultTs.get<sen::TimeStamp>().sinceEpoch().getNanoseconds(), 12345);

  const sen::Var resultDur = sen::impl::variantFromStream<sen::Duration>(in);
  EXPECT_EQ(resultDur.get<sen::Duration>().getNanoseconds(), 67890);
}

/// @test
/// Reads a plain uint32 value back from a stream through fromStream without going through a
/// variant.
/// @requirements(SEN-351)
TEST(NativeObjectImpl, RawStreamHelpers)
{
  std::vector<uint8_t> buffer;
  sen::ResizableBufferWriter writer(buffer);
  sen::OutputStream out(writer);

  out.writeUInt32(777U);

  sen::InputStream in(sen::makeConstSpan(buffer));
  const auto result = sen::impl::fromStream<uint32_t>(in);

  EXPECT_EQ(result, 777U);
}

/// @test
/// Skips the stream write for an unchanged property and writes it once its flags mark a change.
/// @requirements(SEN-351)
TEST(NativeObjectImpl, WritePropertyIfChangedStreamHelper)
{
  std::vector<uint8_t> buffer;
  sen::ResizableBufferWriter writer(buffer);
  sen::OutputStream out(writer);

  sen::impl::PropertyFlags flags;
  flags.setTypesInSync(true);

  sen::impl::writePropertyIfChanged<uint32_t>(flags, 0x1234U, out, 42U);
  EXPECT_TRUE(buffer.empty());

  std::ignore = flags.advanceNext();
  flags.advanceCurrent();

  sen::impl::writePropertyIfChanged<uint32_t>(flags, 0x1234U, out, 42U);
  EXPECT_FALSE(buffer.empty());
}

/// @test
/// Invokes the buffer provider only when the property is marked changed, shown by a throwing
/// provider that fires only after the flags advance.
/// @requirements(SEN-351)
TEST(NativeObjectImpl, WriteChangedPropertiesToStreamBufferProvider)
{
  sen::impl::PropertyFlags flags;
  flags.setTypesInSync(true);

  const sen::impl::BufferProvider throwingProvider =
    [](std::size_t) -> sen::ResizableBufferWriter<sen::FixedMemoryBlock>
  { throw std::runtime_error("Provider called"); };

  EXPECT_NO_THROW(sen::impl::writePropertyIfChanged<uint32_t>(flags, 0x1234U, throwingProvider, 42U));

  std::ignore = flags.advanceNext();
  flags.advanceCurrent();

  EXPECT_THROW(sen::impl::writePropertyIfChanged<uint32_t>(flags, 0x1234U, throwingProvider, 42U), std::runtime_error);
}

/// @test
/// Throws when constructing an object with an empty name.
/// @requirements(SEN-351)
TEST(NativeObject, EmptyNameThrowsError)
{
  EXPECT_ANY_THROW({ PublicNativeObject obj(""); });
}

/// @test
/// Throws when constructing an object whose name contains a space.
/// @requirements(SEN-351)
TEST(NativeObject, NameWithSpacesThrowsError)
{
  EXPECT_ANY_THROW({ PublicNativeObject obj("Invalid Name"); });
}

/// @test
/// Writes a committed object's properties to the stream through the writeAllPropertiesToStream
/// helper, leaving the buffer non-empty.
/// @requirements(SEN-351)
TEST(NativeObject, WriteAllPropertiesToStreamDelegation)
{
  PublicNativeObject obj("StreamObj");
  obj.setNextProp1("test_value");
  obj.commit(sen::TimeStamp {100});

  std::vector<uint8_t> buffer;
  sen::ResizableBufferWriter writer(buffer);
  sen::OutputStream out(writer);

  sen::impl::writeAllPropertiesToStream(&obj, out);

  EXPECT_FALSE(buffer.empty());
}
