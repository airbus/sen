// === registrations_test.cpp ==========================================================================================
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
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

/// One delivery, copied out for the test thread.
struct Delivery
{
  sen_object obj = nullptr;
  std::vector<uint8_t> bytes;
  sen_timestamp_ns time = 0;
  std::thread::id thread;
};

/// The binding's side of a registration: every delivery, how often its user was freed, and what an entry
/// called from inside a delivery answered.
struct RegistrationUser
{
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  std::mutex mutex;
  std::vector<Delivery> deliveries;
  std::atomic<uint32_t> frees {0U};
  std::function<void(sen_object)> insideDelivery;
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  [[nodiscard]] size_t count()
  {
    const std::scoped_lock lock(mutex);
    return deliveries.size();
  }
  [[nodiscard]] Delivery first() { return at(0U); }
  [[nodiscard]] Delivery at(size_t index)
  {
    const std::scoped_lock lock(mutex);
    return index < deliveries.size() ? deliveries[index] : Delivery {};
  }
};

extern "C"
{

static void onEvent(void* user, sen_object obj, const uint8_t* args, size_t len, sen_timestamp_ns time)
{
  auto* record = static_cast<RegistrationUser*>(user);
  Delivery delivery;
  delivery.obj = obj;
  delivery.bytes.assign(args, args + len);  // NOLINT
  delivery.time = time;
  delivery.thread = std::this_thread::get_id();
  if (record->insideDelivery)
  {
    record->insideDelivery(obj);
  }
  const std::scoped_lock lock(record->mutex);
  record->deliveries.push_back(std::move(delivery));
}

static void onChanged(void* user, sen_object obj, const uint8_t* block, size_t len, sen_timestamp_ns time)
{
  onEvent(user, obj, block, len, time);
}

static void freeRegistrationUser(void* user) { static_cast<RegistrationUser*>(user)->frees.fetch_add(1U); }

}  // extern "C"

class SenCRegistrations: public KernelFixture
{
protected:
  [[nodiscard]] sen_status registerEventOnRunner(const char* event, RegistrationUser& user)
  {
    sen_status status = SEN_OK;
    std::string message;
    std::ignore = onConsumer(
      [&](sen_component)
      {
        status =
          sen_object_on_event(obj_, memberId(SEN_MEMBER_EVENT, event), &onEvent, &user, &freeRegistrationUser, &reg_);
        message = sen_last_error();
      });
    lastMessage_ = message;
    return status;
  }

  [[nodiscard]] sen_status registerChangeOnRunner(const char* property, RegistrationUser& user)
  {
    sen_status status = SEN_OK;
    std::string message;
    std::ignore = onConsumer(
      [&](sen_component)
      {
        status = sen_object_on_changed(
          obj_, memberId(SEN_MEMBER_PROPERTY, property), &onChanged, &user, &freeRegistrationUser, &reg_);
        message = sen_last_error();
      });
    lastMessage_ = message;
    return status;
  }

  [[nodiscard]] sen_status releaseOnRunner(sen_registration reg)
  {
    sen_status status = SEN_OK;
    std::ignore = onConsumer([&](sen_component) { status = sen_registration_release(reg); });
    return status;
  }

  /// A registration's user, owned by the fixture: user_free runs at the stop's release, inside TearDown's join.
  [[nodiscard]] RegistrationUser& newUser()
  {
    users_.emplace_back();
    return users_.back();
  }

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  sen_registration reg_ = nullptr;
  std::string lastMessage_;
  std::deque<RegistrationUser> users_;
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

/// @test
/// Verifies an event registered by id delivers the argument's bare encoding, the raise's creation time, and
/// the object's handle, on the runner, once per raise.
TEST_F(SenCRegistrations, AnEventDeliversItsArgumentsBytesAndTimeOnTheRunner)
{
  oneCaller("registrations.event");
  RegistrationUser& user = newUser();
  ASSERT_EQ(registerEventOnRunner("pinged", user), SEN_OK) << lastMessage_;
  ASSERT_NE(reg_, nullptr);

  raisePinged("c1", 7U);
  ASSERT_TRUE(eventually([&] { return user.count() == 1U; }));
  const Delivery delivered = user.first();
  EXPECT_EQ(delivered.bytes, littleEndian(7U));
  EXPECT_GT(delivered.time, 0);
  EXPECT_EQ(delivered.obj, obj_);
  EXPECT_EQ(delivered.thread, consumer_.runner);

  raisePinged("c1", 8U);
  ASSERT_TRUE(eventually([&] { return user.count() == 2U; }));
  EXPECT_EQ(user.frees.load(), 0U);
  EXPECT_EQ(releaseOnRunner(reg_), SEN_OK) << sen_last_error();
  EXPECT_EQ(user.frees.load(), 1U);
}

/// @test
/// Verifies a change registration delivers the property's value as one block when the owner changes it, and
/// stays silent when the owner commits the same value again: the next delivery is the next value's.
TEST_F(SenCRegistrations, AChangeDeliversTheValueAsABlockOnlyWhenItChanged)
{
  oneCaller("registrations.change");
  RegistrationUser& user = newUser();
  ASSERT_EQ(registerChangeOnRunner("count", user), SEN_OK) << lastMessage_;

  setCount("c1", 5U);
  ASSERT_TRUE(eventually([&] { return user.count() == 1U; }));
  const Delivery delivered = user.first();
  ASSERT_EQ(delivered.bytes.size(), 12U);
  EXPECT_EQ(readU32(delivered.bytes.data()), memberId(SEN_MEMBER_PROPERTY, "count"));
  EXPECT_EQ(readU32(delivered.bytes.data() + 4U), 4U);
  EXPECT_EQ(readU32(delivered.bytes.data() + 8U), 5U);
  EXPECT_GT(delivered.time, 0);
  EXPECT_EQ(delivered.thread, consumer_.runner);

  // A delivery for the same value would arrive before the next value's, which the runner delivers in order.
  setCount("c1", 5U);
  setCount("c1", 6U);
  ASSERT_TRUE(eventually([&] { return user.count() == 2U; }));
  const Delivery next = user.at(1U);
  ASSERT_EQ(next.bytes.size(), 12U);
  EXPECT_EQ(readU32(next.bytes.data() + 8U), 6U) << "the same value committed again was delivered";
  EXPECT_EQ(releaseOnRunner(reg_), SEN_OK) << sen_last_error();
}

/// @test
/// Verifies an event or property id the class lacks is refused before Sen sees it, with nothing handed out.
TEST_F(SenCRegistrations, AnUnknownEventOrPropertyIdIsRefusedBeforeSen)
{
  oneCaller("registrations.refusals");
  RegistrationUser& user = newUser();
  EXPECT_EQ(registerEventOnRunner("nobody", user), SEN_E_NO_SUCH_MEMBER) << lastMessage_;
  EXPECT_EQ(reg_, nullptr);
  EXPECT_EQ(registerChangeOnRunner("nobody", user), SEN_E_NO_SUCH_MEMBER) << lastMessage_;
  EXPECT_EQ(reg_, nullptr);
  EXPECT_EQ(user.frees.load(), 0U);
}

/// @test
/// Verifies a released registration delivers nothing more and frees its user once; that releasing it off the
/// runner is refused; and that releasing it from inside its own delivery is refused. A second registration made after
/// the release sees two raises: by its second delivery the first raise's deliveries have all run.
TEST_F(SenCRegistrations, ReleasingStopsDeliveryAndIsRefusedOffTheRunnerOrFromInsideADelivery)
{
  oneCaller("registrations.release");
  RegistrationUser& user = newUser();
  sen_status insideStatus = SEN_OK;
  user.insideDelivery = [&](sen_object) { insideStatus = sen_registration_release(reg_); };
  ASSERT_EQ(registerEventOnRunner("pinged", user), SEN_OK) << lastMessage_;

  raisePinged("c1", 1U);
  ASSERT_TRUE(eventually([&] { return user.count() == 1U; }));
  EXPECT_EQ(insideStatus, SEN_E_STATE);

  EXPECT_EQ(sen_registration_release(reg_), SEN_E_WRONG_THREAD);  // this thread
  EXPECT_EQ(releaseOnRunner(reg_), SEN_OK) << sen_last_error();
  EXPECT_EQ(user.frees.load(), 1U);

  RegistrationUser& witness = newUser();
  ASSERT_EQ(registerEventOnRunner("pinged", witness), SEN_OK) << lastMessage_;
  raisePinged("c1", 2U);
  raisePinged("c1", 3U);
  ASSERT_TRUE(eventually([&] { return witness.count() == 2U; })) << "the witness saw " << witness.count();
  EXPECT_EQ(user.count(), 1U);
}

/// @test
/// Verifies a release of a borrowed handle that a registration keeps live is refused each time, so it never
/// drops the registration's reference.
TEST_F(SenCRegistrations, ReleasingABorrowNeverDropsARegistrationsReference)
{
  oneCaller("registrations.borrow");
  ASSERT_EQ(registerEventOnRunner("pinged", newUser()), SEN_OK) << lastMessage_;
  ASSERT_NE(reg_, nullptr);

  // The registration keeps the object live with a reference of its own, which a release of the borrow must not drop.
  EXPECT_EQ(sen_object_release(obj_), SEN_E_STATE);
  EXPECT_EQ(sen_object_release(obj_), SEN_E_STATE);
  EXPECT_EQ(releaseOnRunner(reg_), SEN_OK) << sen_last_error();
}

/// @test
/// Verifies a registration keeps its object's handle readable after the object left, and that the kernel's stop
/// ends the registration and frees its user once, leaving a detached handle the binding releases off the runner.
TEST_F(SenCRegistrations, ARegistrationKeepsItsObjectLiveUntilTheStopEndsIt)
{
  oneCaller("registrations.kept");
  RegistrationUser& user = newUser();
  ASSERT_EQ(registerEventOnRunner("pinged", user), SEN_OK) << lastMessage_;

  unpublish("c1");
  ASSERT_TRUE(waitForCount(0U));
  std::ignore = onConsumer([](sen_component) {});  // the cycle after the departure

  sen_status nameStatus = SEN_OK;
  std::string name(roomEnough, '\0');
  size_t needed = 0U;
  ASSERT_TRUE(
    onConsumer([&](sen_component) { nameStatus = sen_object_name(obj_, name.data(), name.size(), &needed); }));
  EXPECT_EQ(nameStatus, SEN_OK) << sen_last_error();  // the registration's reference keeps it live
  EXPECT_STREQ(name.c_str(), "c1");

  stopKernel();
  EXPECT_EQ(user.frees.load(), 1U);
  EXPECT_EQ(sen_registration_release(reg_), SEN_OK) << sen_last_error();  // the detached handle, off the runner
}

}  // namespace
