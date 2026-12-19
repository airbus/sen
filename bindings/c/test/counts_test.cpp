// === counts_test.cpp =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "kernel_fixture.h"
#include "sen/c/sen.h"
#include "test_support.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <tuple>
#include <vector>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

/// The binding's side of a call or a registration here: how often it was reached, and how often freed.
struct User
{
  std::atomic<uint32_t> reached {0U};
  std::atomic<uint32_t> frees {0U};
};

extern "C"
{

static void onDone(void* user,
                   sen_call /* call */,
                   int32_t /* outcome */,
                   const uint8_t* /* result */,
                   size_t /* resultLen */,
                   const char* /* message */)
{
  static_cast<User*>(user)->reached.fetch_add(1U);
}

static void onEvent(void* user,
                    sen_object /* obj */,
                    const uint8_t* /* args */,
                    size_t /* argsLen */,
                    sen_timestamp_ns /* commitTime */)
{
  static_cast<User*>(user)->reached.fetch_add(1U);
}

static void freeUser(void* user) { static_cast<User*>(user)->frees.fetch_add(1U); }

}  // extern "C"

class SenCCounts: public KernelFixture
{
protected:
  /// Stops and joins; TearDown releases the kernel.
  void joinKernel()
  {
    ASSERT_EQ(sen_kernel_request_stop(kernel_, 0), SEN_OK) << sen_last_error();
    ASSERT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();
  }

  /// A call whose body answers once the test lets it, so it is pending until then.
  [[nodiscard]] sen_status heldCallOnRunner(User& user)
  {
    sen_status status = SEN_OK;
    const std::vector<uint8_t> args = littleEndian(1U);
    std::ignore = onConsumer(
      [&](sen_component)
      {
        status = sen_object_call(obj_,
                                 memberId(SEN_MEMBER_METHOD, "hold"),
                                 args.data(),
                                 args.size(),
                                 nullptr,
                                 &onDone,
                                 &user,
                                 &freeUser,
                                 &call_);
      });
    return status;
  }

  [[nodiscard]] sen_status registerOnRunner(User& user)
  {
    sen_status status = SEN_OK;
    std::ignore = onConsumer(
      [&](sen_component)
      { status = sen_object_on_event(obj_, memberId(SEN_MEMBER_EVENT, "pinged"), &onEvent, &user, &freeUser, &reg_); });
    return status;
  }

  [[nodiscard]] sen_status releaseRegistrationOnRunner()
  {
    sen_status status = SEN_OK;
    std::ignore = onConsumer([&](sen_component) { status = sen_registration_release(reg_); });
    return status;
  }

  [[nodiscard]] sen_status releaseSubscriptionOnRunner()
  {
    sen_status status = SEN_OK;
    std::ignore = onConsumer([&](sen_component) { status = sen_subscription_release(sub_); });
    return status;
  }

  /// The store's own byte figure, read on the runner where the view is readable.
  [[nodiscard]] uint64_t storeBytesOnRunner()
  {
    uint64_t bytes = 0U;
    std::ignore = onConsumer(
      [&](sen_component)
      {
        const sen_store_view* view = nullptr;
        if (sen_subscription_store(sub_, &view) == SEN_OK)
        {
          bytes = view->mapped_bytes;
        }
      });
    return bytes;
  }

  /// A user the release may still reach at TearDown, so the fixture owns it.
  [[nodiscard]] User& newUser()
  {
    users_.emplace_back();
    return users_.back();
  }

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  sen_call call_ = nullptr;
  sen_registration reg_ = nullptr;
  std::deque<User> users_;
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

/// @test
/// Verifies the entry refuses a missing out and a struct of another size, shorter or longer, and answers on any
/// thread at any time: before a kernel starts, on a component's runner and on the test's own thread while it runs, and
/// after its join.
TEST_F(SenCCounts, TheEntryRefusesAStructOfAnotherSizeAndAnswersOnAnyThread)
{
  std::ignore = readCounts();
  start("counts.checks");
  EXPECT_EQ(sen_counts_read(nullptr), SEN_E_INVALID_ARGUMENT);
  sen_counts other {};
  other.size = 8U;
  EXPECT_EQ(sen_counts_read(&other), SEN_E_INVALID_ARGUMENT);
  EXPECT_STRNE(sen_last_error(), "");
  other.size = static_cast<uint32_t>(sizeof(sen_counts) + 8U);
  EXPECT_EQ(sen_counts_read(&other), SEN_E_INVALID_ARGUMENT);

  sen_status onRunner = SEN_E_INTERNAL;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      sen_counts counts {};
      counts.size = static_cast<uint32_t>(sizeof(sen_counts));
      onRunner = sen_counts_read(&counts);
    }));
  EXPECT_EQ(onRunner, SEN_OK) << sen_last_error();

  std::ignore = readCounts();
  joinKernel();
  std::ignore = readCounts();
}

/// @test
/// Verifies a call counts as pending, with its user held, until its completion; that a completed call the caller
/// still holds is a detached handle from then until the caller's release; and that a call by name counts as one.
TEST_F(SenCCounts, ACallCountsWhilePendingAndIsADetachedHandleUntilItsRelease)
{
  oneCaller("counts.call");
  const sen_counts before = readCounts();
  User& user = newUser();
  ASSERT_EQ(heldCallOnRunner(user), SEN_OK) << sen_last_error();
  const sen_counts pending = readCounts();
  EXPECT_EQ(pending.pending_calls, before.pending_calls + 1U);
  EXPECT_EQ(pending.held_users, before.held_users + 1U);
  EXPECT_EQ(pending.detached_handles, before.detached_handles);
  EXPECT_EQ(pending.by_name_uses, before.by_name_uses + 1U) << "the fixture's glue gives no call, so it goes by name";

  letHeldCallsAnswer();
  ASSERT_TRUE(eventually([&] { return user.reached.load() == 1U && user.frees.load() == 1U; }));
  EXPECT_TRUE(eventually([&] { return readCounts().detached_handles == before.detached_handles + 1U; }));
  const sen_counts completed = readCounts();
  EXPECT_EQ(completed.pending_calls, before.pending_calls);
  EXPECT_EQ(completed.held_users, before.held_users);

  EXPECT_EQ(sen_call_release(call_), SEN_OK) << sen_last_error();
  EXPECT_EQ(readCounts().detached_handles, before.detached_handles);
}

/// @test
/// Verifies a registration counts, with its user, until its release on the runner; that one held past the
/// component's release is a detached handle the binding releases from any thread, its user freed by the release; and
/// that a registration by name counts as one, which its release does not take back.
TEST_F(SenCCounts, ARegistrationCountsUntilItsReleaseAndIsADetachedHandleAfterTheStop)
{
  oneCaller("counts.registration");
  const sen_counts before = readCounts();
  User& first = newUser();
  ASSERT_EQ(registerOnRunner(first), SEN_OK) << sen_last_error();
  const sen_counts registered = readCounts();
  EXPECT_EQ(registered.registrations, before.registrations + 1U);
  EXPECT_EQ(registered.held_users, before.held_users + 1U);
  EXPECT_EQ(registered.by_name_uses, before.by_name_uses + 1U)
    << "the fixture's glue gives no registration, so it goes by name";

  EXPECT_EQ(releaseRegistrationOnRunner(), SEN_OK) << sen_last_error();
  EXPECT_EQ(first.frees.load(), 1U);
  const sen_counts released = readCounts();
  EXPECT_EQ(released.registrations, before.registrations);
  EXPECT_EQ(released.held_users, before.held_users);
  EXPECT_EQ(released.detached_handles, before.detached_handles);
  EXPECT_EQ(released.by_name_uses, registered.by_name_uses);

  User& second = newUser();
  ASSERT_EQ(registerOnRunner(second), SEN_OK) << sen_last_error();
  joinKernel();
  EXPECT_EQ(second.frees.load(), 1U);
  const sen_counts afterJoin = readCounts();
  EXPECT_EQ(afterJoin.registrations, 0U);
  EXPECT_EQ(afterJoin.held_users, 0U);
  EXPECT_EQ(afterJoin.detached_handles, before.detached_handles + 1U);
  EXPECT_EQ(sen_registration_release(reg_), SEN_OK) << sen_last_error();  // a detached handle: this thread, once
  EXPECT_EQ(readCounts().detached_handles, before.detached_handles);
}

/// @test
/// Verifies a subscription counts until its release, and that its store's bytes are the count's: the view's own
/// figure while an object is present, and gone once the subscription is released.
TEST_F(SenCCounts, ASubscriptionCountsAndItsBytesAreTheStores)
{
  start("counts.subscription");
  const sen_counts before = readCounts();
  subscribeToCallers();
  publishCaller("c1");
  ASSERT_TRUE(waitForCount(1U));
  EXPECT_GT(storeBytesOnRunner(), 0U);
  EXPECT_EQ(readCounts().subscriptions, before.subscriptions + 1U);
  EXPECT_TRUE(eventually([&] { return readCounts().mapped_bytes - before.mapped_bytes == storeBytesOnRunner(); }));

  EXPECT_EQ(releaseSubscriptionOnRunner(), SEN_OK) << sen_last_error();
  const sen_counts released = readCounts();
  EXPECT_EQ(released.subscriptions, before.subscriptions);
  EXPECT_EQ(released.mapped_bytes, before.mapped_bytes);
}

/// @test
/// Verifies nothing is held after the join: with a subscription, a registration, a pending call and a kept handle
/// alive at the stop, the live counts read zero after it and the detached handles are the binding's, each
/// released from this thread; and that a user with no user_free is a borrow the counts leave out.
TEST_F(SenCCounts, NothingIsHeldAfterTheJoinAndTheDetachedHandlesAreTheBindings)
{
  oneCaller("counts.whole");
  const uint64_t detachedBefore = readCounts().detached_handles;
  sen_object kept = nullptr;
  ASSERT_TRUE(onConsumer([&](sen_component) { EXPECT_EQ(sen_object_take_ref(obj_, &kept), SEN_OK); }));
  User& caller = newUser();
  ASSERT_EQ(heldCallOnRunner(caller), SEN_OK) << sen_last_error();
  User& listener = newUser();
  ASSERT_EQ(registerOnRunner(listener), SEN_OK) << sen_last_error();

  const sen_counts live = readCounts();
  EXPECT_EQ(live.subscriptions, 1U);
  EXPECT_EQ(live.registrations, 1U);
  EXPECT_EQ(live.pending_calls, 1U);
  EXPECT_EQ(live.held_users, 2U) << "the consumer's user has no user_free and is a borrow";
  EXPECT_GT(live.mapped_bytes, 0U);
  EXPECT_EQ(live.owned_objects, 0U);

  joinKernel();
  const sen_counts after = readCounts();
  EXPECT_EQ(after.held_users, 0U);
  EXPECT_EQ(after.owned_objects, 0U);
  EXPECT_EQ(after.subscriptions, 0U);
  EXPECT_EQ(after.registrations, 0U);
  EXPECT_EQ(after.pending_calls, 0U);
  EXPECT_EQ(after.mapped_bytes, 0U);
  EXPECT_EQ(after.detached_handles, detachedBefore + 3U) << "the kept handle, the completed call, the registration";
  EXPECT_EQ(caller.reached.load(), 1U);
  EXPECT_EQ(caller.frees.load(), 1U);
  EXPECT_EQ(listener.frees.load(), 1U);

  EXPECT_EQ(sen_call_release(call_), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_object_release(kept), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_registration_release(reg_), SEN_OK) << sen_last_error();
  EXPECT_EQ(readCounts().detached_handles, detachedBefore);
}

}  // namespace
