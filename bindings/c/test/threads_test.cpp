// === threads_test.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "kernel_fixture.h"
#include "sen/c/sen.h"
#include "test_support.h"

// implementation
#include "counts.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <cstdint>
#include <cstring>
#include <deque>
#include <thread>
#include <tuple>
#include <vector>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

/// The binding's side of a call or a registration: what it delivered, where its free ran, and what the C library
/// answered from inside that free.
struct FreeRecord
{
  std::atomic<uint32_t> deliveries {0U};
  std::atomic<uint32_t> frees {0U};
  std::thread::id freeThread;
  sen_object object = nullptr;              // read from inside the free
  sen_registration registration = nullptr;  // released from inside the free
  sen_status objectStatus = SEN_OK;
  sen_status releaseStatus = SEN_OK;
};

extern "C"
{

static void onRecordDone(void* user,
                         sen_call /* call */,
                         int32_t /* outcome */,
                         const uint8_t* /* result */,
                         size_t /* resultLen */,
                         const char* /* message */)
{
  static_cast<FreeRecord*>(user)->deliveries.fetch_add(1U);
}

static void onRecordEvent(void* user,
                          sen_object /* obj */,
                          const uint8_t* /* args */,
                          size_t /* argsLen */,
                          sen_timestamp_ns /* commitTime */)
{
  static_cast<FreeRecord*>(user)->deliveries.fetch_add(1U);
}

static void freeRecord(void* user)
{
  auto* record = static_cast<FreeRecord*>(user);
  record->freeThread = std::this_thread::get_id();
  if (record->object != nullptr)
  {
    sen_object_id id = 0U;
    record->objectStatus = sen_object_id_of(record->object, &id);
  }
  if (record->registration != nullptr)
  {
    record->releaseStatus = sen_registration_release(record->registration);
  }
  record->frees.fetch_add(1U);  // last, so a reader that sees it sees the fields above
}

}  // extern "C"

class SenCThreads: public KernelFixture
{
protected:
  [[nodiscard]] sen_registration registerPingedOnRunner(FreeRecord& record)
  {
    sen_registration registration = nullptr;
    std::ignore = onConsumer(
      [&](sen_component)
      {
        std::ignore = sen_object_on_event(
          obj_, memberId(SEN_MEMBER_EVENT, "pinged"), &onRecordEvent, &record, &freeRecord, &registration);
      });
    return registration;
  }

  /// A record owned by the fixture: a free the release runs at TearDown writes into it.
  [[nodiscard]] FreeRecord& newRecord()
  {
    records_.emplace_back();
    return records_.back();
  }

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  std::deque<FreeRecord> records_;
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

/// @test
/// Verifies every entry whose rule is the runner answers WRONG_THREAD from another thread before it does
/// anything: every value and buffer stays as the test wrote it and no handle is handed out; and that the same
/// handles answer on the runner afterwards.
TEST_F(SenCThreads, EveryRunnerEntryIsRefusedOffTheRunnerBeforeItDoesAnything)
{
  oneCaller("threads.runner");
  const uint64_t registrationsBefore = sen::c::impl::counts().registrations.load();
  FreeRecord& record = newRecord();
  sen_registration registration = registerPingedOnRunner(record);
  ASSERT_NE(registration, nullptr) << sen_last_error();
  sen_component component = consumer_.handle;

  // Sentinels: a refused entry leaves each of these exactly so.
  sen_timestamp_ns when = 7;
  sen_duration_ns period = 7;
  sen_bool flag = 7U;
  char text[8] = "xxxxxxx";
  uint8_t bytes[8] = {9U, 9U, 9U, 9U, 9U, 9U, 9U, 9U};
  size_t needed = 7U;
  sen_object_id id = 7U;
  uint32_t classId = 7U;
  size_t count = 7U;
  const sen_store_view* view = nullptr;
  sen_object owned = nullptr;
  sen_object borrowed = nullptr;
  sen_call call = nullptr;
  sen_registration made = nullptr;
  sen_source source = nullptr;
  sen_subscription sub = nullptr;
  const std::vector<uint8_t> one = littleEndian(1U);

  EXPECT_EQ(sen_source_release(source_), SEN_E_WRONG_THREAD);

  EXPECT_EQ(sen_object_id_of(obj_, &id), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_object_name(obj_, text, sizeof(text), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_object_class_id(obj_, &classId), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_object_class_name(obj_, text, sizeof(text), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_object_last_commit(obj_, &when), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_object_take_ref(obj_, &owned), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_object_get(obj_, memberId(SEN_MEMBER_PROPERTY, "count"), bytes, sizeof(bytes), &needed),
            SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_object_class_describe(obj_, bytes, sizeof(bytes), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_object_call(obj_,
                            memberId(SEN_MEMBER_METHOD, "ping"),
                            one.data(),
                            one.size(),
                            nullptr,
                            &onRecordDone,
                            &record,
                            &freeRecord,
                            &call),
            SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_object_request(obj_,
                               memberId(SEN_MEMBER_PROPERTY, "count"),
                               one.data(),
                               one.size(),
                               nullptr,
                               &onRecordDone,
                               &record,
                               &freeRecord,
                               &call),
            SEN_E_WRONG_THREAD);
  EXPECT_EQ(
    sen_object_on_event(obj_, memberId(SEN_MEMBER_EVENT, "pinged"), &onRecordEvent, &record, &freeRecord, &made),
    SEN_E_WRONG_THREAD);
  EXPECT_EQ(
    sen_object_on_changed(obj_, memberId(SEN_MEMBER_PROPERTY, "count"), &onRecordEvent, &record, &freeRecord, &made),
    SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_registration_release(registration), SEN_E_WRONG_THREAD);

  EXPECT_EQ(sen_subscription_count(sub_, &count), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_subscription_store(sub_, &view), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_subscription_object_borrow(sub_, ids_.at("c1"), &borrowed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_subscription_object_borrow_by_name(sub_, "c1", &borrowed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_subscription_object_at(sub_, 0U, 0U, 0U, &borrowed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_subscription_release(sub_), SEN_E_WRONG_THREAD);

  // The host's entries, the component's own through its host handle, each once.
  sen_host host = nullptr;
  ASSERT_EQ(sen_component_host(component, &host), SEN_OK) << sen_last_error();
  uint32_t version = 7U;
  EXPECT_EQ(sen_host_time(host, &when), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_start_time(host, &when), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_target_cycle(host, &period, &flag), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_stop_requested(host, &flag), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_is_virtual_time(host, &flag), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_sessions(host, text, sizeof(text), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_configured_buses(host, text, sizeof(text), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_app_name(host, text, sizeof(text), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_config_file_path(host, text, sizeof(text), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_imported_packages(host, bytes, sizeof(bytes), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_loaded_components(host, bytes, sizeof(bytes), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_transport_version(host, &version, &flag), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_type_describe(host, "sen_c_model.Caller", bytes, sizeof(bytes), &needed), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_source_take(host, bus, &source), SEN_E_WRONG_THREAD);
  EXPECT_EQ(sen_host_subscription_take_new(host, source_, callerQuery, "sen_c_model.Caller", nullptr, 0U, &sub),
            SEN_E_WRONG_THREAD);
  // A component handle is not a host: the owner's tag refuses it before anything is read.
  EXPECT_EQ(sen_host_app_name(reinterpret_cast<sen_host>(component), text, sizeof(text), &needed),  // NOLINT
            SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(version, 7U);

  EXPECT_EQ(when, 7);
  EXPECT_EQ(period, 7);
  EXPECT_EQ(flag, 7);
  EXPECT_STREQ(text, "xxxxxxx");
  EXPECT_EQ(bytes[0], 9);
  EXPECT_EQ(id, 7U);
  EXPECT_EQ(classId, 7U);
  EXPECT_EQ(count, 7U);
  EXPECT_EQ(view, nullptr);
  EXPECT_EQ(owned, nullptr);
  EXPECT_EQ(borrowed, nullptr);
  EXPECT_EQ(call, nullptr);
  EXPECT_EQ(made, nullptr);
  EXPECT_EQ(source, nullptr);
  EXPECT_EQ(sub, nullptr);
  EXPECT_EQ(record.frees.load(), 0U) << "a refused call or registration frees nothing";
  EXPECT_EQ(sen::c::impl::counts().registrations.load(), registrationsBefore + 1U)
    << "the one taken on the runner, and no other";

  // The same handles answer on the runner, so the refusals above were the thread's and not the handles'.
  sen_status timeStatus = SEN_E_INTERNAL;
  sen_status idStatus = SEN_E_INTERNAL;
  sen_status countStatus = SEN_E_INTERNAL;
  sen_status releaseStatus = SEN_E_INTERNAL;
  ASSERT_TRUE(onConsumer(
    [&](sen_component inside)
    {
      timeStatus = sen_host_time(hostOf(inside), &when);
      idStatus = sen_object_id_of(obj_, &id);
      countStatus = sen_subscription_count(sub_, &count);
      releaseStatus = sen_registration_release(registration);
    }));
  EXPECT_EQ(timeStatus, SEN_OK);
  EXPECT_EQ(idStatus, SEN_OK);
  EXPECT_EQ(id, ids_.at("c1"));
  EXPECT_EQ(countStatus, SEN_OK);
  EXPECT_EQ(count, 1U);
  EXPECT_EQ(releaseStatus, SEN_OK);
}

/// @test
/// Verifies the entries that wait for or end the kernel are refused from a component's runner, which would
/// otherwise wait for itself, and that the runner keeps turning after the refusals.
TEST_F(SenCThreads, TheKernelsBlockingEntriesAreRefusedFromARunner)
{
  start("threads.kernel");
  sen_status startStatus = SEN_OK;
  sen_status joinStatus = SEN_OK;
  sen_status releaseStatus = SEN_OK;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      startStatus = sen_kernel_start(kernel_);
      joinStatus = sen_kernel_join(kernel_, nullptr);
      releaseStatus = sen_kernel_release(kernel_);
    }));
  EXPECT_EQ(startStatus, SEN_E_WRONG_THREAD);
  EXPECT_EQ(joinStatus, SEN_E_WRONG_THREAD);
  EXPECT_EQ(releaseStatus, SEN_E_WRONG_THREAD);

  ASSERT_TRUE(onConsumer([](sen_component) {})) << "the runner stopped turning";
}

/// @test
/// Verifies a registration released on the runner frees its user there, and that from inside that free the C
/// library answers DETACHED for the object and for the handle being freed, while the object still answers afterwards.
TEST_F(SenCThreads, ARegistrationsUserFreeRunsOnTheRunnerAndReachesNothing)
{
  oneCaller("threads.free");

  FreeRecord& registered = newRecord();
  registered.object = obj_;
  sen_registration registration = registerPingedOnRunner(registered);
  ASSERT_NE(registration, nullptr) << sen_last_error();
  registered.registration = registration;
  sen_status released = SEN_E_INTERNAL;
  ASSERT_TRUE(onConsumer([&](sen_component) { released = sen_registration_release(registration); }));
  EXPECT_EQ(released, SEN_OK) << sen_last_error();
  EXPECT_EQ(registered.frees.load(), 1U);
  EXPECT_EQ(registered.freeThread, consumer_.runner);
  EXPECT_EQ(registered.objectStatus, SEN_E_DETACHED);
  EXPECT_EQ(registered.releaseStatus, SEN_E_DETACHED);

  // The object still answers: DETACHED was the free's answer, not the handle's.
  sen_status after = SEN_E_INTERNAL;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      sen_object_id id = 0U;
      after = sen_object_id_of(obj_, &id);
    }));
  EXPECT_EQ(after, SEN_OK);
}

/// @test
/// Verifies a call completed by the body frees its user on the runner at the completion, and that from inside
/// that free the object answers DETACHED, while it still answers on the runner afterwards.
TEST_F(SenCThreads, ACallsUserFreeRunsOnTheRunnerAtTheCompletionAndReachesNothing)
{
  oneCaller("threads.callfree");
  FreeRecord& called = newRecord();
  called.object = obj_;
  const std::vector<uint8_t> one = littleEndian(1U);
  sen_call call = nullptr;
  sen_status callStatus = SEN_E_INTERNAL;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      callStatus = sen_object_call(obj_,
                                   memberId(SEN_MEMBER_METHOD, "ping"),
                                   one.data(),
                                   one.size(),
                                   nullptr,
                                   &onRecordDone,
                                   &called,
                                   &freeRecord,
                                   &call);
    }));
  ASSERT_EQ(callStatus, SEN_OK) << sen_last_error();
  ASSERT_TRUE(eventually([&] { return called.frees.load() == 1U; }));
  EXPECT_EQ(called.deliveries.load(), 1U);
  EXPECT_EQ(called.freeThread, consumer_.runner);
  EXPECT_EQ(called.objectStatus, SEN_E_DETACHED);
  EXPECT_EQ(sen_call_release(call), SEN_OK);

  sen_status after = SEN_E_INTERNAL;
  ASSERT_TRUE(onConsumer(
    [&](sen_component)
    {
      sen_object_id id = 0U;
      after = sen_object_id_of(obj_, &id);
    }));
  EXPECT_EQ(after, SEN_OK);
}

}  // namespace
