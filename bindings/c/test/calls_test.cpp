// === calls_test.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "kernel_fixture.h"
#include "sen/c/sen.h"
#include "test_support.h"

// implementation
#include "calls.h"
#include "counts.h"
#include "objects.h"

// sen
#include "sen/core/obj/callback.h"
#include "sen/core/obj/object.h"
#include "sen/kernel/component_api.h"

// generated
#include "stl/sen_c_model.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <cstdint>
#include <cstring>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

/// What one completion delivered, copied out for the test thread.
struct Delivered
{
  int32_t outcome = 0;
  std::vector<uint8_t> result;
  std::string message;
  std::thread::id thread;
};

/// The binding's side of a call: every completion it saw, how often its user was freed.
struct CallUser
{
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  std::mutex mutex;
  std::vector<Delivered> completions;
  std::atomic<uint32_t> frees {0U};
  sen_status statusInsideCompletion = SEN_OK;  // what an entry called from inside on_done answered
  std::function<void(sen_call)> insideCompletion;
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  [[nodiscard]] size_t count()
  {
    const std::scoped_lock lock(mutex);
    return completions.size();
  }
  [[nodiscard]] Delivered first()
  {
    const std::scoped_lock lock(mutex);
    return completions.empty() ? Delivered {} : completions.front();
  }
};

extern "C"
{

static void onCallDone(void* user,
                       sen_call call,
                       int32_t outcome,
                       const uint8_t* result,
                       size_t len,
                       const char* message)
{
  auto* record = static_cast<CallUser*>(user);
  Delivered delivered;
  delivered.outcome = outcome;
  delivered.result.assign(result, result + len);  // NOLINT
  delivered.message = message != nullptr ? message : "";
  delivered.thread = std::this_thread::get_id();
  if (record->insideCompletion)
  {
    record->insideCompletion(call);
  }
  const std::scoped_lock lock(record->mutex);
  record->completions.push_back(std::move(delivered));
}

static void freeCallUser(void* user) { static_cast<CallUser*>(user)->frees.fetch_add(1U); }

}  // extern "C"

[[nodiscard]] sen_deadline deadlineOf(int64_t ns)
{
  sen_deadline deadline {};
  deadline.size = static_cast<uint32_t>(sizeof(sen_deadline));
  deadline.timeout_ns = ns;
  return deadline;
}

class SenCCalls: public KernelFixture
{
protected:
  /// Calls a method by name on the runner and keeps the status and the handle.
  [[nodiscard]] sen_status callOnRunner(const char* method,
                                        const std::vector<uint8_t>& args,
                                        const sen_deadline* deadline,
                                        CallUser& user)
  {
    sen_status status = SEN_OK;
    std::string message;
    std::ignore = onConsumer(
      [&](sen_component)
      {
        status = sen_object_call(obj_,
                                 memberId(SEN_MEMBER_METHOD, method),
                                 args.data(),
                                 args.size(),
                                 deadline,
                                 &onCallDone,
                                 &user,
                                 &freeCallUser,
                                 &call_);
        message = sen_last_error();
      });
    lastMessage_ = message;
    return status;
  }

  [[nodiscard]] sen_status requestOnRunner(const char* property, const std::vector<uint8_t>& value, CallUser& user)
  {
    sen_status status = SEN_OK;
    std::string message;
    std::ignore = onConsumer(
      [&](sen_component)
      {
        status = sen_object_request(obj_,
                                    memberId(SEN_MEMBER_PROPERTY, property),
                                    value.data(),
                                    value.size(),
                                    nullptr,
                                    &onCallDone,
                                    &user,
                                    &freeCallUser,
                                    &call_);
        message = sen_last_error();
      });
    lastMessage_ = message;
    return status;
  }

  /// A call's user, owned by the fixture: a completion the stop's release delivers at TearDown writes into it,
  /// after the test body's stack is gone.
  [[nodiscard]] CallUser& newUser()
  {
    users_.emplace_back();
    return users_.back();
  }

  /// Makes one more call and waits for its completion. The publisher answers calls in the order they came and this
  /// runner drains its answers in that order, so every answer due before it has been delivered, or dropped, by then.
  [[nodiscard]] ::testing::AssertionResult afterOneMoreAnswer()
  {
    CallUser& marker = newUser();
    sen_call markerCall = nullptr;
    sen_status status = SEN_E_INTERNAL;
    const std::vector<uint8_t> args = littleEndian(0U);
    std::ignore = onConsumer(
      [&](sen_component)
      {
        status = sen_object_call(obj_,
                                 memberId(SEN_MEMBER_METHOD, "ping"),
                                 args.data(),
                                 args.size(),
                                 nullptr,
                                 &onCallDone,
                                 &marker,
                                 &freeCallUser,
                                 &markerCall);
      });
    if (status != SEN_OK)
    {
      return ::testing::AssertionFailure() << "the marker call was refused with status " << status;
    }
    const bool answered = eventually([&] { return marker.count() == 1U; });
    std::ignore = sen_call_release(markerCall);
    if (!answered)
    {
      return ::testing::AssertionFailure() << "the marker call never completed";
    }
    return ::testing::AssertionSuccess();
  }

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  sen_call call_ = nullptr;
  std::string lastMessage_;
  std::deque<CallUser> users_;
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

//--------------------------------------------------------------------------------------------------------------
// Calls
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a call by name reaches the body with its decoded argument, completes once on the runner with the
/// result's bare encoding, and frees the user once, at the completion.
TEST_F(SenCCalls, ACallByNameReachesTheBodyAndCompletesOnceOnTheRunner)
{
  oneCaller("calls.ping");
  CallUser& user = newUser();
  ASSERT_EQ(callOnRunner("ping", littleEndian(41U), nullptr, user), SEN_OK) << lastMessage_;
  ASSERT_NE(call_, nullptr);

  ASSERT_TRUE(eventually([&] { return user.count() == 1U; }));
  const Delivered done = user.first();
  EXPECT_EQ(done.outcome, static_cast<int32_t>(SEN_CALL_OK));
  ASSERT_EQ(done.result.size(), 4U);
  EXPECT_EQ(readU32(done.result.data()), 42U);
  EXPECT_EQ(done.thread, consumer_.runner);
  EXPECT_TRUE(eventually([&] { return user.frees.load() == 1U; }));
  ASSERT_TRUE(afterOneMoreAnswer());
  EXPECT_EQ(user.count(), 1U);       // one completion per call
  EXPECT_EQ(user.frees.load(), 1U);  // and its user freed exactly once

  EXPECT_EQ(sen_call_release(call_), SEN_OK) << sen_last_error();
}

/// @test
/// Verifies the C library refuses, before Sen sees anything, an id the class lacks, a local method, and argument
/// bytes that are short, long or of the wrong shape; nothing is handed out and nothing is freed.
TEST_F(SenCCalls, AnUnknownIdALocalMethodAndWrongBytesAreRefusedBeforeSen)
{
  oneCaller("calls.refusals");
  CallUser& user = newUser();

  EXPECT_EQ(callOnRunner("nobody", littleEndian(1U), nullptr, user), SEN_E_NO_SUCH_MEMBER) << lastMessage_;
  EXPECT_EQ(call_, nullptr);
  EXPECT_EQ(callOnRunner("hidden", {}, nullptr, user), SEN_E_UNSUPPORTED) << lastMessage_;
  EXPECT_EQ(call_, nullptr);
  EXPECT_EQ(callOnRunner("ping", {1U, 2U, 3U}, nullptr, user), SEN_E_TYPE_MISMATCH) << lastMessage_;
  EXPECT_EQ(callOnRunner("ping", {1U, 2U, 3U, 4U, 5U}, nullptr, user), SEN_E_TYPE_MISMATCH) << lastMessage_;
  EXPECT_EQ(callOnRunner("fail", littleEndian(1U), nullptr, user), SEN_E_TYPE_MISMATCH) << lastMessage_;
  EXPECT_EQ(call_, nullptr);

  ASSERT_TRUE(afterOneMoreAnswer());
  EXPECT_EQ(user.count(), 0U);
  EXPECT_EQ(user.frees.load(), 0U);
}

/// @test
/// Verifies a body's own exception arrives as BODY_THREW carrying its text, and that a call from another thread
/// is refused as WRONG_THREAD.
TEST_F(SenCCalls, ABodyThatThrowsAnswersBodyThrewWithItsText)
{
  oneCaller("calls.throws");
  CallUser& user = newUser();
  ASSERT_EQ(callOnRunner("fail", {}, nullptr, user), SEN_OK) << lastMessage_;
  ASSERT_TRUE(eventually([&] { return user.count() == 1U; }));
  const Delivered done = user.first();
  EXPECT_EQ(done.outcome, static_cast<int32_t>(SEN_CALL_BODY_THREW));
  EXPECT_EQ(done.message, "the body failed on purpose");
  EXPECT_TRUE(done.result.empty());
  EXPECT_EQ(sen_call_release(call_), SEN_OK);

  sen_call call = nullptr;
  EXPECT_EQ(sen_object_call(obj_,
                            memberId(SEN_MEMBER_METHOD, "ping"),
                            littleEndian(1U).data(),
                            4U,
                            nullptr,
                            &onCallDone,
                            &user,
                            &freeCallUser,
                            &call),
            SEN_E_WRONG_THREAD);
  EXPECT_EQ(call, nullptr);
}

//--------------------------------------------------------------------------------------------------------------
// Requests
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a request inside the quantity's range is accepted and the value is visible on the proxy after the
/// owner's commit, and one outside the range is REFUSED with Sen's own range text.
TEST_F(SenCCalls, ARequestInsideTheRangeIsAcceptedAndOneOutsideIsRefusedWithSensText)
{
  oneCaller("calls.request");
  CallUser& accepted = newUser();
  ASSERT_EQ(requestOnRunner("heading", wireF64(1.5), accepted), SEN_OK) << lastMessage_;
  ASSERT_TRUE(eventually([&] { return accepted.count() == 1U; }));
  EXPECT_EQ(accepted.first().outcome, static_cast<int32_t>(SEN_CALL_OK));
  EXPECT_EQ(sen_call_release(call_), SEN_OK);

  // Visible after the owner's next commit and the consumer's next drain: read by name until it is.
  const uint32_t headingId = memberId(SEN_MEMBER_PROPERTY, "heading");
  std::vector<uint8_t> block;
  ASSERT_TRUE(eventually(
    [&]
    {
      std::ignore = onConsumer(
        [&](sen_component)
        {
          block.assign(roomEnough, 0U);
          size_t needed = 0U;
          const sen_status status = sen_object_get(obj_, headingId, block.data(), block.size(), &needed);
          block.resize(status == SEN_OK ? needed : 0U);
        });
      return block.size() == 16U && std::memcmp(block.data() + 8U, wireF64(1.5).data(), 8U) == 0;
    }));

  CallUser& refused = newUser();
  ASSERT_EQ(requestOnRunner("heading", wireF64(9.0), refused), SEN_OK) << lastMessage_;
  ASSERT_TRUE(eventually([&] { return refused.count() == 1U; }));
  const Delivered done = refused.first();
  EXPECT_EQ(done.outcome, static_cast<int32_t>(SEN_CALL_REFUSED));
  EXPECT_NE(done.message.find("out of the range"), std::string::npos) << done.message;
  EXPECT_EQ(sen_call_release(call_), SEN_OK);
}

/// @test
/// Verifies a request on a property that is not writable, or that the class lacks, or whose bytes do not decode
/// as its type, is refused before Sen sees it.
TEST_F(SenCCalls, ARequestOnAReadOnlyOrUnknownPropertyOrWrongBytesIsRefusedBeforeSen)
{
  oneCaller("calls.request.refusals");
  CallUser& user = newUser();
  EXPECT_EQ(requestOnRunner("fixed", littleEndian(3U), user), SEN_E_UNSUPPORTED) << lastMessage_;
  EXPECT_EQ(requestOnRunner("nobody", littleEndian(3U), user), SEN_E_NO_SUCH_MEMBER) << lastMessage_;
  EXPECT_EQ(requestOnRunner("count", {1U, 2U}, user), SEN_E_TYPE_MISMATCH) << lastMessage_;
  EXPECT_EQ(call_, nullptr);
  ASSERT_TRUE(afterOneMoreAnswer());
  EXPECT_EQ(user.count(), 0U);
  EXPECT_EQ(user.frees.load(), 0U);
}

//--------------------------------------------------------------------------------------------------------------
// The deadline, the withheld completion, the release
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a call whose deadline passes before the body answers is completed with DEADLINE at the sweep, its
/// user freed once, and the body's late answer dropped: no second completion ever arrives.
TEST_F(SenCCalls, ADeadlineExpiresAtTheSweepAndTheLateAnswerIsDropped)
{
  oneCaller("calls.deadline");
  CallUser& user = newUser();
  const sen_deadline deadline = deadlineOf(1 * oneMillisecond);
  ASSERT_EQ(callOnRunner("hold", littleEndian(1U), &deadline, user), SEN_OK) << lastMessage_;

  ASSERT_TRUE(eventually([&] { return user.count() == 1U; }));
  EXPECT_EQ(user.first().outcome, static_cast<int32_t>(SEN_CALL_DEADLINE));
  EXPECT_TRUE(eventually([&] { return user.frees.load() == 1U; }));
  letHeldCallsAnswer();
  ASSERT_TRUE(afterOneMoreAnswer());  // the held body's late answer arrived before the marker's
  EXPECT_EQ(user.count(), 1U);
  EXPECT_EQ(user.frees.load(), 1U);
  EXPECT_EQ(sen_call_release(call_), SEN_OK);
}

/// @test
/// Verifies a zero or negative deadline, and a deadline struct whose size is short, are refused.
TEST_F(SenCCalls, AZeroDeadlineAndAShortDeadlineStructAreRefused)
{
  oneCaller("calls.deadline.refusals");
  CallUser& user = newUser();
  sen_deadline zero = deadlineOf(0);
  EXPECT_EQ(callOnRunner("ping", littleEndian(1U), &zero, user), SEN_E_INVALID_ARGUMENT) << lastMessage_;
  sen_deadline negative = deadlineOf(-5);
  EXPECT_EQ(callOnRunner("ping", littleEndian(1U), &negative, user), SEN_E_INVALID_ARGUMENT) << lastMessage_;
  sen_deadline shortOne = deadlineOf(oneMillisecond);
  shortOne.size = 8U;
  EXPECT_EQ(callOnRunner("ping", littleEndian(1U), &shortOne, user), SEN_E_INVALID_ARGUMENT) << lastMessage_;
  EXPECT_EQ(call_, nullptr);
  EXPECT_EQ(user.frees.load(), 0U);
}

/// @test
/// Verifies a withheld completion is never delivered and its user is freed at the sweep, and that a call not
/// withheld completes once and cannot be withheld from inside its own completion.
TEST_F(SenCCalls, AWithheldCompletionIsNeverDeliveredAndItsUserIsFreedAtTheSweep)
{
  oneCaller("calls.withhold");
  CallUser& withheld = newUser();
  ASSERT_EQ(callOnRunner("hold", littleEndian(1U), nullptr, withheld), SEN_OK) << lastMessage_;
  EXPECT_EQ(sen_call_withhold_completion(call_), SEN_OK) << sen_last_error();  // from this thread: any
  EXPECT_TRUE(eventually([&] { return withheld.frees.load() == 1U; }));
  letHeldCallsAnswer();
  ASSERT_TRUE(afterOneMoreAnswer());  // the held body's answer arrived before the marker's
  EXPECT_EQ(withheld.count(), 0U);
  EXPECT_EQ(sen_call_withhold_completion(call_), SEN_OK);  // completed: a no-op
  EXPECT_EQ(sen_call_release(call_), SEN_OK);

  CallUser& delivered = newUser();
  delivered.insideCompletion = [&](sen_call call)
  { delivered.statusInsideCompletion = sen_call_withhold_completion(call); };
  ASSERT_EQ(callOnRunner("ping", littleEndian(1U), nullptr, delivered), SEN_OK) << lastMessage_;
  ASSERT_TRUE(eventually([&] { return delivered.count() == 1U; }));
  EXPECT_EQ(delivered.first().outcome, static_cast<int32_t>(SEN_CALL_OK));
  EXPECT_EQ(delivered.statusInsideCompletion, SEN_E_STATE);
  EXPECT_EQ(sen_call_release(call_), SEN_OK);
}

/// @test
/// Verifies a call withheld after its answer was queued, and before a sweep saw the withhold, runs no completion: the
/// drain that hands the answer over frees its user once and calls nothing else.
TEST_F(SenCCalls, AnAnswerDrainedBeforeTheSweepThatSeesTheWithholdRunsNoCompletion)
{
  oneCaller("calls.withhold.drained");
  CallUser& user = newUser();
  sen_status called = SEN_E_INTERNAL;
  bool answerQueued = false;
  sen_status withheld = SEN_E_INTERNAL;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      const auto args = littleEndian(1U);
      called = sen_object_call(obj_,
                               memberId(SEN_MEMBER_METHOD, "ping"),
                               args.data(),
                               args.size(),
                               nullptr,
                               &onCallDone,
                               &user,
                               &freeCallUser,
                               &call_);
      if (called != SEN_OK)
      {
        return;
      }
      // The publisher runs its calls before its tasks, so the call has run and its answer waits in this runner's
      // queue once a second task has run. Only this runner's next drain takes the answer, after this hook returns.
      answerQueued = onPublisher([](sen::kernel::RunApi&) {}) && onPublisher([](sen::kernel::RunApi&) {});
      withheld = sen_call_withhold_completion(call_);
    }));
  ASSERT_EQ(called, SEN_OK);
  ASSERT_TRUE(answerQueued) << "the publisher did not run its tasks in time";
  EXPECT_EQ(withheld, SEN_OK);

  // user_free runs after on_done, on the same thread, so a completion would be counted by the time it has run.
  ASSERT_TRUE(eventually([&] { return user.frees.load() == 1U; }));
  EXPECT_EQ(user.count(), 0U) << "the drain delivered a withheld call's completion";
  EXPECT_EQ(sen_call_release(call_), SEN_OK);
}

/// @test
/// Verifies releasing the caller's hold before the answer keeps the completion, which still runs once, and a
/// call made from inside a completion is delivered no earlier than the next sweep and completes on its own.
TEST_F(SenCCalls, ReleasingTheHandleEarlyKeepsTheCompletionAndACallInsideACompletionCompletes)
{
  oneCaller("calls.release");
  CallUser& inner = newUser();
  CallUser& outer = newUser();
  outer.insideCompletion = [&](sen_call)
  {
    sen_call made = nullptr;
    const sen_status status = sen_object_call(obj_,
                                              memberId(SEN_MEMBER_METHOD, "ping"),
                                              littleEndian(9U).data(),
                                              4U,
                                              nullptr,
                                              &onCallDone,
                                              &inner,
                                              &freeCallUser,
                                              &made);
    outer.statusInsideCompletion = status;
    if (status == SEN_OK)
    {
      std::ignore = sen_call_release(made);
    }
  };
  ASSERT_EQ(callOnRunner("ping", littleEndian(1U), nullptr, outer), SEN_OK) << lastMessage_;
  EXPECT_EQ(sen_call_release(call_), SEN_OK);  // before the answer
  EXPECT_EQ(sen_call_release(call_), SEN_E_STATE) << "a second release while the completion is still to run";

  ASSERT_TRUE(eventually([&] { return outer.count() == 1U; }));
  EXPECT_EQ(outer.statusInsideCompletion, SEN_OK);
  ASSERT_TRUE(eventually([&] { return inner.count() == 1U; }));
  EXPECT_EQ(inner.first().outcome, static_cast<int32_t>(SEN_CALL_OK));
  EXPECT_EQ(readU32(inner.first().result.data()), 10U);
  EXPECT_TRUE(eventually([&] { return outer.frees.load() == 1U && inner.frees.load() == 1U; }));
}

//--------------------------------------------------------------------------------------------------------------
// The object's base entries and the kept handle
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the base entries answer the object's id, name, class id, class name and last commit, and that a
/// short buffer for a name answers the size it needs.
TEST_F(SenCCalls, TheBaseEntriesAnswerIdNameClassAndLastCommit)
{
  oneCaller("calls.base");
  sen_object_id id = 0U;
  uint32_t classId = 0U;
  sen_timestamp_ns commit = 0;
  std::string name(roomEnough, '\0');
  std::string className(roomEnough, '\0');
  size_t nameNeeded = 0U;
  size_t classNeeded = 0U;
  size_t shortNeeded = 0U;
  sen_status shortStatus = SEN_OK;
  size_t classShortNeeded = 0U;
  sen_status classShortStatus = SEN_OK;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      EXPECT_EQ(sen_object_id_of(obj_, &id), SEN_OK) << sen_last_error();
      EXPECT_EQ(sen_object_name(obj_, name.data(), name.size(), &nameNeeded), SEN_OK) << sen_last_error();
      EXPECT_EQ(sen_object_class_id(obj_, &classId), SEN_OK) << sen_last_error();
      EXPECT_EQ(sen_object_class_name(obj_, className.data(), className.size(), &classNeeded), SEN_OK)
        << sen_last_error();
      EXPECT_EQ(sen_object_last_commit(obj_, &commit), SEN_OK) << sen_last_error();
      char tiny[2] = {};
      shortStatus = sen_object_name(obj_, tiny, sizeof(tiny), &shortNeeded);
      classShortStatus = sen_object_class_name(obj_, tiny, sizeof(tiny), &classShortNeeded);
    }));
  EXPECT_EQ(id, ids_.at("c1"));
  EXPECT_EQ(nameNeeded, 3U);
  EXPECT_STREQ(name.c_str(), "c1");
  EXPECT_EQ(classId, idOf(*sen_c_model::CallerBase::meta()));
  EXPECT_STREQ(className.c_str(), "sen_c_model.Caller");
  EXPECT_EQ(classNeeded, std::strlen("sen_c_model.Caller") + 1U);
  EXPECT_GT(commit, 0);
  EXPECT_EQ(shortStatus, SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(shortNeeded, 3U);
  EXPECT_EQ(classShortStatus, SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(classShortNeeded, std::strlen("sen_c_model.Caller") + 1U);
}

/// @test
/// Verifies a kept handle stays live after its object left: its name reads and a call reaches Sen, which answers
/// that the object was removed, delivered as OBJECT_GONE with that message. A reference is released once from any
/// thread; a plain borrow is not released.
TEST_F(SenCCalls, AKeptHandleStaysLiveAfterTheDepartureAndABorrowedOneDoesNot)
{
  oneCaller("calls.kept");
  publishCaller("c2");
  ASSERT_TRUE(waitForCount(2U));
  sen_object borrowed = borrowOnRunner("c2");
  ASSERT_NE(borrowed, nullptr);
  EXPECT_EQ(sen_object_release(borrowed), SEN_E_STATE);  // a borrow, never taken
  borrowed = nullptr;

  sen_object kept = nullptr;
  ASSERT_TRUE(
    onConsumer([&](sen_component) { EXPECT_EQ(sen_object_take_ref(obj_, &kept), SEN_OK) << sen_last_error(); }));
  ASSERT_EQ(kept, obj_);

  unpublish("c1");
  unpublish("c2");
  ASSERT_TRUE(waitForCount(0U));
  std::ignore = onConsumer([](sen_component) {});  // one more cycle: the borrowed handle's record is freed

  sen_status keptStatus = SEN_OK;
  std::string keptName(roomEnough, '\0');
  size_t needed = 0U;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      // The borrowed handle was freed a cycle after its departure and is not touched; the kept one reads.
      keptStatus = sen_object_name(kept, keptName.data(), keptName.size(), &needed);
    }));
  EXPECT_EQ(keptStatus, SEN_OK) << sen_last_error();
  EXPECT_STREQ(keptName.c_str(), "c1");

  CallUser& user = newUser();
  ASSERT_EQ(callOnRunner("ping", littleEndian(4U), nullptr, user), SEN_OK) << lastMessage_;  // it reaches Sen
  ASSERT_TRUE(eventually([&] { return user.count() == 1U; }));
  EXPECT_EQ(user.first().outcome, static_cast<int32_t>(SEN_CALL_OBJECT_GONE));
  EXPECT_EQ(user.first().message, "object was removed");
  EXPECT_EQ(sen_call_release(call_), SEN_OK);

  EXPECT_EQ(sen_object_release(kept), SEN_OK) << sen_last_error();  // from this thread: any
  std::ignore = onConsumer([](sen_component) {});                   // the runner frees what was retired
}

/// @test
/// Verifies a borrowed handle answers DETACHED during the one cycle its record outlives the departure.
TEST_F(SenCCalls, ABorrowedHandleAnswersDetachedForOneCycleAfterTheDeparture)
{
  oneCaller("calls.borrowed");
  sen_status seen = SEN_OK;
  std::atomic<bool> sawDetached {false};
  const Watch watch = watchEachCycle(
    [&](sen_component)
    {
      sen_object_id id = 0U;
      const sen_status status = sen_object_id_of(obj_, &id);
      if (status == SEN_E_DETACHED)
      {
        sawDetached.store(true);
        seen = status;
      }
    });
  unpublish("c1");
  EXPECT_TRUE(eventually([&] { return sawDetached.load(); }));
  unwatch();
  EXPECT_EQ(seen, SEN_E_DETACHED);
}

/// @test
/// Verifies the stop's release completes a pending call with CALLER_STOPPED and frees its user, refuses a call or
/// a request started inside that completion, which nothing would end, and leaves a kept handle detached: it answers
/// DETACHED and is released once, from any thread.
TEST_F(SenCCalls, TheReleaseAtTheStopCompletesPendingCallsAndDetachesKeptHandles)
{
  oneCaller("calls.release.stop");
  sen_object kept = nullptr;
  ASSERT_TRUE(onConsumer([&](sen_component) { EXPECT_EQ(sen_object_take_ref(obj_, &kept), SEN_OK); }));
  CallUser& user = newUser();
  CallUser& late = newUser();
  sen_status callInside = SEN_OK;
  sen_status requestInside = SEN_OK;
  user.insideCompletion = [&](sen_call)
  {
    sen_call ignored = nullptr;
    const auto args = littleEndian(1U);
    callInside = sen_object_call(obj_,
                                 memberId(SEN_MEMBER_METHOD, "hold"),
                                 args.data(),
                                 args.size(),
                                 nullptr,
                                 &onCallDone,
                                 &late,
                                 &freeCallUser,
                                 &ignored);
    const auto value = wireF64(1.5);
    requestInside = sen_object_request(obj_,
                                       memberId(SEN_MEMBER_PROPERTY, "heading"),
                                       value.data(),
                                       value.size(),
                                       nullptr,
                                       &onCallDone,
                                       &late,
                                       &freeCallUser,
                                       &ignored);
  };
  ASSERT_EQ(callOnRunner("hold", littleEndian(1U), nullptr, user), SEN_OK) << lastMessage_;
  const uint64_t detachedBefore = sen::c::impl::counts().detachedHandles.load();

  stopKernel();
  EXPECT_EQ(user.count(), 1U);
  EXPECT_EQ(user.first().outcome, static_cast<int32_t>(SEN_CALL_CALLER_STOPPED));
  EXPECT_EQ(user.frees.load(), 1U);
  EXPECT_EQ(callInside, SEN_E_STATE);
  EXPECT_EQ(requestInside, SEN_E_STATE);
  EXPECT_EQ(late.frees.load(), 0U) << "a refusal leaves the user to the binding";
  EXPECT_EQ(sen_call_release(call_), SEN_OK);

  sen_object_id id = 0U;
  EXPECT_EQ(sen_object_id_of(kept, &id), SEN_E_DETACHED);
  EXPECT_EQ(sen::c::impl::counts().detachedHandles.load(), detachedBefore + 1U);
  EXPECT_EQ(sen_object_release(kept), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen::c::impl::counts().detachedHandles.load(), detachedBefore);
}

/// @test
/// Verifies a handle let go off the runner is freed on the runner at its next cycle, where the proxy it held loses
/// that hold.
TEST_F(SenCCalls, AHandleLetGoOffTheRunnerIsFreedAtTheNextCycle)
{
  oneCaller("calls.retired");
  sen_object kept = nullptr;
  std::weak_ptr<const sen::Object> proxy;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      ASSERT_EQ(sen_object_take_ref(obj_, &kept), SEN_OK) << sen_last_error();
      proxy = sen::c::impl::toObjectRecord(kept)->objectPtr();
    }));
  unpublish("c1");
  ASSERT_TRUE(waitForCount(0U));
  ASSERT_TRUE(onConsumer([](sen_component) {}));  // the subscription's record goes a cycle after the departure
  ASSERT_TRUE(onConsumer([](sen_component) {}));
  const auto heldBefore = proxy.use_count();
  ASSERT_GT(heldBefore, 0) << "the kept handle holds the proxy";

  EXPECT_EQ(sen_object_release(kept), SEN_OK) << sen_last_error();  // off the runner: retired, not freed here
  // Two hooks, so a whole cycle runs after the release wherever in the cycle it came.
  ASSERT_TRUE(onConsumer([](sen_component) {}));
  ASSERT_TRUE(onConsumer([](sen_component) {}));
  EXPECT_EQ(proxy.use_count(), heldBefore - 1) << "the record let go off the runner was not freed at the next cycle";
}

/// @test
/// Verifies a call withheld when the stop's release reaches it is retired, with no completion and its user freed
/// once. The first pending call's completion withholds the second, so no sweep can retire it before the release does.
TEST_F(SenCCalls, ACallWithheldWhenTheReleaseReachesItIsRetiredWithNoCompletion)
{
  oneCaller("calls.release.withheld");
  CallUser& first = newUser();
  CallUser& second = newUser();
  sen_call secondCall = nullptr;
  sen_status withheld = SEN_E_INTERNAL;
  first.insideCompletion = [&](sen_call) { withheld = sen_call_withhold_completion(secondCall); };
  ASSERT_EQ(callOnRunner("hold", littleEndian(1U), nullptr, first), SEN_OK) << lastMessage_;
  sen_call firstCall = call_;
  ASSERT_EQ(callOnRunner("hold", littleEndian(2U), nullptr, second), SEN_OK) << lastMessage_;
  secondCall = call_;

  stopKernel();
  EXPECT_EQ(first.count(), 1U);
  EXPECT_EQ(first.first().outcome, static_cast<int32_t>(SEN_CALL_CALLER_STOPPED));
  EXPECT_EQ(withheld, SEN_OK);
  EXPECT_EQ(second.count(), 0U) << "a call withheld when the release reaches it is retired with no completion";
  EXPECT_EQ(second.frees.load(), 1U);
  EXPECT_EQ(sen_call_release(firstCall), SEN_OK);
  EXPECT_EQ(sen_call_release(secondCall), SEN_OK);
}

//--------------------------------------------------------------------------------------------------------------
// The outcome mapping, without a kernel
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies the C library reads Sen's typed call error by its reason, never by its text, and maps any other
/// exception by the kind of call: the body's failure on a call, the owner's refusal on a request.
TEST(SenCCallsUnit, ATypedReasonMapsByReasonAndAnythingElseByCallKind)
{
  using sen::MethodCallError;
  using sen::MethodCallErrorReason;
  using sen::c::impl::completionOf;
  const auto typed = [](MethodCallErrorReason reason) { return std::make_exception_ptr(MethodCallError(reason)); };

  EXPECT_EQ(completionOf(typed(MethodCallErrorReason::objectNoLongerExists), SEN_CALL_BODY_THREW).outcome,
            SEN_CALL_OBJECT_GONE);
  EXPECT_EQ(completionOf(typed(MethodCallErrorReason::connectionLost), SEN_CALL_BODY_THREW).outcome,
            SEN_CALL_CONNECTION_LOST);
  EXPECT_EQ(completionOf(typed(MethodCallErrorReason::objectRemoved), SEN_CALL_BODY_THREW).outcome,
            SEN_CALL_OBJECT_GONE);
  EXPECT_EQ(completionOf(typed(MethodCallErrorReason::objectRemoved), SEN_CALL_REFUSED).message, "object was removed");
  EXPECT_EQ(completionOf(typed(MethodCallErrorReason::objectNoLongerExists), SEN_CALL_REFUSED).outcome,
            SEN_CALL_OBJECT_GONE);  // a request on a gone object is gone, not refused
  EXPECT_EQ(completionOf(typed(MethodCallErrorReason::objectNoLongerExists), SEN_CALL_BODY_THREW).message,
            "object no longer exists");

  const auto plain = std::make_exception_ptr(std::runtime_error("object no longer exists"));
  EXPECT_EQ(completionOf(plain, SEN_CALL_BODY_THREW).outcome, SEN_CALL_BODY_THREW);  // the text alone decides nothing
  EXPECT_EQ(completionOf(plain, SEN_CALL_REFUSED).outcome, SEN_CALL_REFUSED);
  EXPECT_EQ(completionOf(plain, SEN_CALL_REFUSED).message, "object no longer exists");
}

}  // namespace
