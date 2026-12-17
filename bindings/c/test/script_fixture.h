// === script_fixture.h ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The fixture the configuration, kernel and context suites share: components of the C library whose hooks follow a
// script and record what they saw, plain Sen components beside them, and a fixture that holds whatever a test took.

#ifndef SEN_C_TEST_SCRIPT_FIXTURE_H
#define SEN_C_TEST_SCRIPT_FIXTURE_H

#include "sen/c/sen.h"

// test support
#include "kernel_record_access.h"
#include "test_support.h"

// implementation
#include "counts.h"
#include "handles.h"

// sen
#include "sen/core/base/result.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace sen_c_fixture
{

/// What a component's hooks did and what they are told to answer. One per component; the hooks reach it through the
/// user pointer, the path every binding's own state takes. A status a hook records starts at a value the test does
/// not expect from it, so a hook that never ran fails the test.
struct Script
{
  std::atomic<int> preloads {0};
  std::atomic<int> loads {0};
  std::atomic<int> inits {0};
  std::atomic<int> runStartings {0};
  std::atomic<int> cycles {0};
  std::atomic<int> runEndeds {0};
  std::atomic<int> unloads {0};
  std::atomic<int> frees {0};
  std::atomic<int> threadStartings {0};
  std::atomic<int> threadEndings {0};
  std::atomic<int> hookOrder {0};

  sen_status preloadAnswer = SEN_OK;
  sen_status loadAnswer = SEN_OK;
  sen_status runStartingAnswer = SEN_OK;
  sen_status cycleAnswer = SEN_OK;
  sen_pass initAnswer = SEN_PASS_DONE;
  int initNotDoneTimes = 0;
  const char* failureFromCycle = nullptr;
  const char* failureFromPreload = nullptr;  // reported through the entry, the hook then answering SEN_OK
  bool reportFromAnotherThread = false;      // that report made from a thread the hook does not synchronise with
  std::thread reporter;                      // that thread, joined by the test
  std::atomic<bool> reported {false};        // set relaxed after the report, so it orders nothing
  std::atomic<bool> reporterLate {false};    // the hook stopped waiting before the report was made

  // A failure the init hook reports for another component, through that component's handle, and a stop with exit code
  // 0 it may ask right after, through its own host.
  sen_component otherToFail = nullptr;
  const char* failureForOther = nullptr;
  bool stopAfterReportingOther = false;
  std::atomic<sen_status> stopAfterReportStatus {SEN_E_NOT_FOUND};

  bool takeSourceFromLoad = false;
  std::atomic<sen_status> sourceFromLoadStatus {SEN_OK};
  std::atomic<bool> sourceFromLoadHandedOut {true};

  // Two stops the load hook asks for through the component's host, in this order, before Sen runs.
  bool stopTwiceFromLoad = false;
  std::atomic<sen_status> firstStopFromLoadStatus {SEN_E_NOT_FOUND};
  std::atomic<sen_status> secondStopFromLoadStatus {SEN_E_NOT_FOUND};

  // Written by the start-up hooks on the kernel's thread and read by the free and thread hooks and by the test.
  std::atomic<sen_component> handle {nullptr};

  // What the context answered, read on the runner where the context is readable at all.
  std::atomic<sen_status> timeStatus {SEN_OK};
  std::atomic<int64_t> timeSeen {0};
  std::atomic<int64_t> startTimeSeen {0};
  std::atomic<int64_t> targetCycleSeen {0};
  std::atomic<int> targetCyclePresent {0};
  std::atomic<int> virtualTimeSeen {0};
  std::atomic<int> stopRequestedSeen {0};
  std::atomic<sen_status> sessionsStatus {SEN_OK};
  std::atomic<sen_status> sessionsShortStatus {SEN_OK};
  std::atomic<size_t> sessionsNeeded {0};
  std::atomic<size_t> sessionsNeededWhenShort {0};
  std::atomic<bool> sessionsWellFormed {false};
  std::atomic<int> sessionsCount {-1};
  std::atomic<bool> sawLocalSession {false};

  // Set by the test to read the sessions again in every cycle until they name "local", which the kernel adds between
  // two cycles; the cycle that sees it sets the promise.
  bool awaitLocalSession = false;
  std::promise<void> localSessionListed;

  std::atomic<bool> threadHookSawNoComponent {false};

  // What the kernel's blocking entries answer from the load hook, which is entered on the C library's own thread.
  sen_kernel kernelForLoad = nullptr;
  std::atomic<sen_status> joinFromLoadStatus {SEN_OK};
  std::atomic<sen_status> releaseFromLoadStatus {SEN_OK};

  // What the entries that neither wait nor end the kernel answer from that same thread.
  sen_kernel kernelForLegalEntries = nullptr;
  std::atomic<sen_status> startFromLoadStatus {SEN_E_INTERNAL};
  std::atomic<sen_status> countsFromLoadStatus {SEN_E_INTERNAL};

  // What a release asked for from user_free answered. user_free runs on the joining thread while the
  // join is still walking its components, which is the window a release may not be served in.
  sen_kernel kernelForFree = nullptr;
  std::atomic<sen_status> releaseFromFreeStatus {SEN_OK};
  // What sen_kernel_join answered when called from user_free, inside the first join.
  sen_kernel kernelToJoinFromFree = nullptr;
  std::atomic<sen_status> joinFromFreeStatus {SEN_OK};

  // What the entries for the configured buses, the application name, the configuration path, the imported packages,
  // the loaded components and the transport version answered, read on the runner beside the rest of the context.
  std::atomic<sen_status> busesStatus {SEN_E_INTERNAL};
  std::atomic<size_t> busesNeeded {0};
  std::atomic<int> busesCount {-1};
  std::atomic<bool> busesWellFormed {false};
  std::atomic<bool> sawConfiguredBus {false};
  std::atomic<sen_status> appNameStatus {SEN_E_INTERNAL};
  std::atomic<bool> appNameMatched {false};
  std::atomic<sen_status> configPathStatus {SEN_E_INTERNAL};
  std::atomic<size_t> configPathNeeded {0};
  std::atomic<sen_status> packagesStatus {SEN_E_INTERNAL};
  std::atomic<uint32_t> packagesCount {0xffffffffU};
  std::atomic<sen_status> componentsStatus {SEN_E_INTERNAL};
  std::atomic<uint32_t> componentsCount {0xffffffffU};
  std::atomic<bool> sawOwnNameAmongComponents {false};
  std::atomic<sen_status> transportStatus {SEN_E_INTERNAL};
  std::atomic<int> transportPresent {-1};
  std::atomic<uint32_t> transportVersion {0};
  std::atomic<int> postUnloadCleanups {0};
  std::atomic<sen_status> postUnloadTimeStatus {SEN_OK};
  const char* expectedAppName = nullptr;
  const char* expectedBus = nullptr;
  std::string ownName;
  uint32_t installTransportVersion = 0U;

  // What sen_host_time answered inside each hook, one field per hook so no answer overwrites another;
  // and where user_free ran and what it could reach.
  std::atomic<sen_status> preloadTimeStatus {SEN_OK};
  std::atomic<sen_status> loadTimeStatus {SEN_OK};
  std::atomic<sen_status> initTimeStatus {SEN_OK};
  std::atomic<sen_status> runStartingTimeStatus {SEN_E_INTERNAL};
  // The period as run_starting read it, kept apart from targetCycleSeen and targetCyclePresent, which cycles overwrite.
  std::atomic<int64_t> runStartingCycleSeen {0};
  std::atomic<int> runStartingCyclePresent {0};
  std::atomic<sen_status> cycleTimeStatus {SEN_E_INTERNAL};
  std::atomic<sen_status> runEndedTimeStatus {SEN_OK};
  std::atomic<sen_status> unloadTimeStatus {SEN_OK};
  std::atomic<sen_status> threadStartingTimeStatus {SEN_OK};
  std::atomic<sen_status> threadEndingTimeStatus {SEN_OK};
  std::atomic<sen_status> freeTimeStatus {SEN_OK};
  std::thread::id freeThread;

  sen_kernel kernelToStop = nullptr;
  bool stopFromCycle = false;
  std::atomic<sen_status> stopFromCycleStatus {SEN_OK};
  std::atomic<int> stopSeenInSameCycle {-1};

  // When set, run_starting returns only once it reads the stop as asked for, or once its wait runs out.
  bool runStartingAwaitsStop = false;
  // When set, run_starting returns only once this flag is set, or once its wait runs out, and then reads the stop.
  const std::atomic<bool>* runStartingAwaitsFlag = nullptr;
  std::atomic<bool> runStartingSawTheFlag {false};
  std::atomic<int> stopSeenInRunStarting {-1};  // the stop as either wait read it last

  std::promise<void> firstCycle;
  std::atomic<bool> firstCycleSet {false};
};

inline void readSessions(Script& script, sen_component component)
{
  char names[256] = {};
  size_t needed = 0;
  script.sessionsStatus.store(sen_host_sessions(hostOf(component), names, sizeof(names), &needed));
  script.sessionsNeeded.store(needed);
  if (needed >= 1U && needed <= sizeof(names))
  {
    script.sessionsWellFormed.store(std::string_view(names, needed).back() == '\0');
    int count = 0;
    for (size_t at = 0U; at + 1U < needed; at += std::strlen(names + at) + 1U)
    {
      ++count;
      if (std::strcmp(names + at, "local") == 0)
      {
        script.sawLocalSession.store(true);
      }
    }
    script.sessionsCount.store(count);
  }
}

inline void readContext(Script& script, sen_component component)
{
  sen_timestamp_ns when = 0;
  script.timeStatus.store(sen_host_time(hostOf(component), &when));
  script.timeSeen.store(when);

  sen_timestamp_ns startedAt = 0;
  if (sen_host_start_time(hostOf(component), &startedAt) == SEN_OK)
  {
    script.startTimeSeen.store(startedAt);
  }

  sen_duration_ns period = 0;
  sen_bool present = 0;
  if (sen_host_target_cycle(hostOf(component), &period, &present) == SEN_OK)
  {
    script.targetCycleSeen.store(period);
    script.targetCyclePresent.store(present);
  }

  sen_bool truth = 0;
  if (sen_host_is_virtual_time(hostOf(component), &truth) == SEN_OK)
  {
    script.virtualTimeSeen.store(truth);
  }

  truth = 0;
  if (sen_host_stop_requested(hostOf(component), &truth) == SEN_OK)
  {
    script.stopRequestedSeen.store(truth);
  }

  readSessions(script, component);

  // Poisoned, not zeroed: a zero-filled buffer hides a missing terminator, because the byte the writer
  // failed to write is already the byte the reader wants.
  char buses[512];
  std::memset(buses, 0xab, sizeof(buses));
  size_t needed = 0;
  script.busesStatus.store(sen_host_configured_buses(hostOf(component), buses, sizeof(buses), &needed));
  script.busesNeeded.store(needed);
  if (needed >= 1U && needed <= sizeof(buses))
  {
    script.busesWellFormed.store(std::string_view(buses, needed).back() == '\0');
    int count = 0;
    for (size_t at = 0U; at + 1U < needed; at += std::strlen(buses + at) + 1U)
    {
      ++count;
      if (script.expectedBus != nullptr && std::strcmp(buses + at, script.expectedBus) == 0)
      {
        script.sawConfiguredBus.store(true);
      }
    }
    script.busesCount.store(count);
  }

  char appName[256] = {};
  needed = 0;
  script.appNameStatus.store(sen_host_app_name(hostOf(component), appName, sizeof(appName), &needed));
  if (script.expectedAppName != nullptr)
  {
    script.appNameMatched.store(std::strcmp(appName, script.expectedAppName) == 0);
  }

  char path[512] = {};
  needed = 0;
  script.configPathStatus.store(sen_host_config_file_path(hostOf(component), path, sizeof(path), &needed));
  script.configPathNeeded.store(needed);

  uint8_t records[4096] = {};
  needed = 0;
  script.packagesStatus.store(sen_host_imported_packages(hostOf(component), records, sizeof(records), &needed));
  if (script.packagesStatus.load() == SEN_OK && needed >= sizeof(uint32_t))
  {
    uint32_t count = 0;
    std::memcpy(&count, records, sizeof(count));
    script.packagesCount.store(count);
  }

  std::memset(records, 0, sizeof(records));
  needed = 0;
  script.componentsStatus.store(sen_host_loaded_components(hostOf(component), records, sizeof(records), &needed));
  if (script.componentsStatus.load() == SEN_OK && needed >= sizeof(uint32_t))
  {
    uint32_t count = 0;
    std::memcpy(&count, records, sizeof(count));
    script.componentsCount.store(count);
    // The first record's first field is its name: a uint32 length then the bytes, which is how every
    // string crosses. Reading that much checks the encoding without decoding the whole record.
    if (count > 0U && needed >= 2U * sizeof(uint32_t))
    {
      uint32_t length = 0;
      std::memcpy(&length, records + sizeof(uint32_t), sizeof(length));
      if (length > 0U && sizeof(uint32_t) * 2U + length <= needed)
      {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        const std::string first(reinterpret_cast<const char*>(records) + 2U * sizeof(uint32_t), length);
        script.sawOwnNameAmongComponents.store(first == script.ownName);
      }
    }
  }

  uint32_t version = 0;
  sen_bool versionPresent = 0;
  script.transportStatus.store(sen_host_transport_version(hostOf(component), &version, &versionPresent));
  script.transportPresent.store(versionPresent);
  script.transportVersion.store(version);

  // The same read with no room at all: it must report what it needs and write nothing.
  char noRoom[1] = {'x'};
  size_t neededWhenShort = 0;
  script.sessionsShortStatus.store(sen_host_sessions(hostOf(component), noRoom, 0U, &neededWhenShort));
  script.sessionsNeededWhenShort.store(neededWhenShort);
  if (noRoom[0] != 'x')
  {
    script.sessionsShortStatus.store(SEN_E_INTERNAL);  // it wrote into a buffer it had refused
  }
}

/// Reads the stop on the runner until it reads as asked for, or for five seconds, and answers what it read last.
inline sen_bool readTheStopUntilAsked(sen_component component)
{
  sen_bool truth = 0;
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5) * SEN_TEST_SLOWDOWN;
  while (std::chrono::steady_clock::now() < deadline)
  {
    if (sen_host_stop_requested(hostOf(component), &truth) != SEN_OK || truth != 0U)
    {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return truth;
}

extern "C"
{

inline sen_status onScriptPreload(void* user, sen_component component)
{
  auto* script = static_cast<Script*>(user);
  script->handle = component;
  script->preloads.fetch_add(1);
  script->hookOrder.fetch_add(1);
  sen_timestamp_ns when = 0;
  script->preloadTimeStatus.store(sen_host_time(hostOf(component), &when));
  if (script->failureFromPreload != nullptr && script->reportFromAnotherThread)
  {
    // The hook waits on a relaxed flag, so only the library orders the failure's text before the kernel reads it.
    script->reporter = std::thread(
      [component, script]()
      {
        std::ignore = sen_component_report_failure(component, script->failureFromPreload);
        script->reported.store(true, std::memory_order_relaxed);
      });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5) * SEN_TEST_SLOWDOWN;
    while (!script->reported.load(std::memory_order_relaxed) && std::chrono::steady_clock::now() < deadline)
    {
      std::this_thread::yield();
    }
    script->reporterLate.store(!script->reported.load(std::memory_order_relaxed));
  }
  else if (script->failureFromPreload != nullptr)
  {
    std::ignore = sen_component_report_failure(component, script->failureFromPreload);
  }
  if (script->preloadAnswer != SEN_OK)
  {
    sen_set_last_error("the preload hook was told to fail");
  }
  return script->preloadAnswer;
}

inline sen_status onScriptLoad(void* user, sen_component component)
{
  auto* script = static_cast<Script*>(user);
  script->handle = component;
  script->loads.fetch_add(1);
  sen_timestamp_ns when = 0;
  script->loadTimeStatus.store(sen_host_time(hostOf(component), &when));
  if (script->kernelForLoad != nullptr)
  {
    script->joinFromLoadStatus.store(sen_kernel_join(script->kernelForLoad, nullptr));
    script->releaseFromLoadStatus.store(sen_kernel_release(script->kernelForLoad));
  }
  if (script->kernelForLegalEntries != nullptr)
  {
    sen_counts counts {};
    counts.size = static_cast<uint32_t>(sizeof(sen_counts));
    script->startFromLoadStatus.store(sen_kernel_start(script->kernelForLegalEntries));
    script->countsFromLoadStatus.store(sen_counts_read(&counts));
  }
  if (script->stopTwiceFromLoad)
  {
    script->firstStopFromLoadStatus.store(sen_host_request_stop(hostOf(component), 3));
    script->secondStopFromLoadStatus.store(sen_host_request_stop(hostOf(component), 5));
  }
  if (script->takeSourceFromLoad)
  {
    auto source = reinterpret_cast<sen_source>(&script);  // NOLINT: a sentinel the refusal must overwrite
    script->sourceFromLoadStatus.store(sen_host_source_take(hostOf(component), "local.test", &source));
    script->sourceFromLoadHandedOut.store(source != nullptr);
  }
  if (script->loadAnswer != SEN_OK)
  {
    sen_set_last_error("the load hook was told to fail");
  }
  return script->loadAnswer;
}

inline sen_pass onScriptInit(void* user, sen_component component, int64_t* retryAfterNs)
{
  auto* script = static_cast<Script*>(user);
  script->handle = component;
  const int pass = script->inits.fetch_add(1);
  sen_timestamp_ns when = 0;
  script->initTimeStatus.store(sen_host_time(hostOf(component), &when));
  if (pass < script->initNotDoneTimes)
  {
    *retryAfterNs = oneMillisecond;
    return SEN_PASS_NOT_DONE;
  }
  if (script->otherToFail != nullptr)
  {
    std::ignore = sen_component_report_failure(script->otherToFail, script->failureForOther);
    if (script->stopAfterReportingOther)
    {
      script->stopAfterReportStatus.store(sen_host_request_stop(hostOf(component), 0));
    }
  }
  return script->initAnswer;
}

inline sen_status onScriptRunStarting(void* user, sen_component component)
{
  auto* script = static_cast<Script*>(user);
  script->runStartings.fetch_add(1);
  readContext(*script, component);
  script->runStartingTimeStatus.store(script->timeStatus.load());
  script->runStartingCycleSeen.store(script->targetCycleSeen.load());
  script->runStartingCyclePresent.store(script->targetCyclePresent.load());
  if (script->runStartingAwaitsStop)
  {
    script->stopSeenInRunStarting.store(readTheStopUntilAsked(component));
  }
  if (script->runStartingAwaitsFlag != nullptr)
  {
    script->runStartingSawTheFlag.store(eventually([script] { return script->runStartingAwaitsFlag->load(); }));
    sen_bool truth = 0;
    std::ignore = sen_host_stop_requested(hostOf(component), &truth);
    script->stopSeenInRunStarting.store(truth);
  }
  if (script->runStartingAnswer != SEN_OK)
  {
    sen_set_last_error("the run-starting hook was told to fail");
  }
  return script->runStartingAnswer;
}

inline sen_status onScriptCycle(void* user, sen_component component)
{
  auto* script = static_cast<Script*>(user);
  const int seen = script->cycles.fetch_add(1);
  if (seen == 0)
  {
    readContext(*script, component);
    script->cycleTimeStatus.store(script->timeStatus.load());
  }

  if (script->awaitLocalSession)
  {
    readSessions(*script, component);
    if (script->sawLocalSession.load())
    {
      script->awaitLocalSession = false;
      script->localSessionListed.set_value();
    }
  }

  if (script->failureFromCycle != nullptr)
  {
    sen_component_report_failure(component, script->failureFromCycle);
    script->failureFromCycle = nullptr;
  }

  // A cycle that asks for the stop and then stays inside itself: what it reads back is its own
  // runner being told to stop, which is a later moment than the ask and the one the entry reports.
  if (script->stopFromCycle && script->kernelToStop != nullptr)
  {
    script->stopFromCycle = false;
    script->stopFromCycleStatus.store(sen_kernel_request_stop(script->kernelToStop, 0));
    script->stopSeenInSameCycle.store(readTheStopUntilAsked(component));
  }

  if (!script->firstCycleSet.exchange(true))
  {
    script->firstCycle.set_value();
  }
  return script->cycleAnswer;
}

inline sen_status onScriptRunEnded(void* user, sen_component component)
{
  auto* script = static_cast<Script*>(user);
  script->runEndeds.fetch_add(1);

  // Nothing of the component is reachable here, and the status says why: its run has ended.
  sen_timestamp_ns when = 0;
  script->timeStatus.store(sen_host_time(hostOf(component), &when));
  script->runEndedTimeStatus.store(script->timeStatus.load());
  return SEN_OK;
}

inline sen_status onScriptUnload(void* user, sen_component component)
{
  auto* script = static_cast<Script*>(user);
  script->unloads.fetch_add(1);
  sen_timestamp_ns when = 0;
  script->timeStatus.store(sen_host_time(hostOf(component), &when));
  script->unloadTimeStatus.store(script->timeStatus.load());
  return SEN_OK;
}

inline sen_status onScriptPostUnloadCleanup(void* user, sen_component component)
{
  auto* script = static_cast<Script*>(user);
  script->postUnloadCleanups.fetch_add(1);
  sen_timestamp_ns when = 0;
  script->postUnloadTimeStatus.store(sen_host_time(hostOf(component), &when));
  return SEN_OK;
}

inline void onScriptFree(void* user)
{
  auto* script = static_cast<Script*>(user);
  script->freeThread = std::this_thread::get_id();
  if (script->handle != nullptr)
  {
    sen_timestamp_ns when = 0;
    script->freeTimeStatus.store(sen_host_time(hostOf(script->handle), &when));
  }
  if (script->kernelForFree != nullptr)
  {
    script->releaseFromFreeStatus.store(sen_kernel_release(script->kernelForFree));
  }
  if (script->kernelToJoinFromFree != nullptr)
  {
    script->joinFromFreeStatus.store(sen_kernel_join(script->kernelToJoinFromFree, nullptr));
  }
  script->frees.fetch_add(1);
}

inline sen_status onScriptThreadStarting(void* user, sen_component component)
{
  auto* script = static_cast<Script*>(user);
  // The hook is the kernel's, so no component is in scope; what this records is where it fell in
  // the order against the component's own first hook.
  script->threadStartings.store(script->hookOrder.load() + 1);
  script->threadHookSawNoComponent.store(component == nullptr);
  if (script->handle != nullptr)
  {
    sen_timestamp_ns when = 0;
    script->threadStartingTimeStatus.store(sen_host_time(hostOf(script->handle), &when));
  }
  return SEN_OK;
}

inline sen_status onScriptThreadEnding(void* user, sen_component component)
{
  auto* script = static_cast<Script*>(user);
  script->threadEndings.fetch_add(1);
  script->threadHookSawNoComponent.store(component == nullptr);
  if (script->handle != nullptr)
  {
    sen_timestamp_ns when = 0;
    script->threadEndingTimeStatus.store(sen_host_time(hostOf(script->handle), &when));
  }
  return SEN_OK;
}

}  // extern "C"

/// A C++ component added beside the C library's own, whose only job is to install a transport factory so
/// that the kernel has a transport version to report. Sen records the version at the install and no session
/// calls the factory, so it answers a null transport.
class TransportInstaller final: public sen::kernel::Component
{
public:
  explicit TransportInstaller(uint32_t version) noexcept: version_(version) {}

  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& api) override
  {
    api.installTransportFactory([](const std::string&, std::unique_ptr<sen::kernel::Tracer>)
                                { return std::unique_ptr<sen::kernel::Transport>(); },
                                version_);
    return sen::Ok();
  }

private:
  uint32_t version_ = 0U;
};

/// A C++ component whose load fails with the text it was given.
class FailsItsLoad final: public sen::kernel::Component
{
public:
  explicit FailsItsLoad(const char* text) noexcept: text_(text) {}

  sen::kernel::FuncResult load(sen::kernel::LoadApi&& /*api*/) override
  {
    return sen::Err(sen::kernel::ExecError {sen::kernel::ErrorCategory::runtimeError, text_});
  }

private:
  const char* text_ = nullptr;
};

/// A C++ component that runs until its stop arrives, then holds the shutdown until the start has returned or the
/// record shows a component came up after the failed start-up. Sen stops it before the later ones of its group.
class HoldsTheShutdown final: public sen::kernel::Component
{
public:
  /// The record whose start the hold waits on, given once the kernel is taken and before it starts.
  void watch(sen::c::impl::KernelRecord& record) noexcept { record_ = &record; }
  void startReturned() noexcept { startReturned_.store(true); }
  [[nodiscard]] const std::atomic<bool>& stopArrived() const noexcept { return stopArrived_; }

  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override
  {
    while (!api.stopRequested())
    {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    stopArrived_.store(true);
    std::ignore = eventually(
      [this]
      { return startReturned_.load() || sen::c::impl::KernelRecordTestAccess::cameUpAfterAFailedStartUp(*record_); });
    return sen::Ok();
  }

private:
  sen::c::impl::KernelRecord* record_ = nullptr;
  std::atomic<bool> startReturned_ {false};
  std::atomic<bool> stopArrived_ {false};
};

[[nodiscard]] inline sen_component_hooks hooksFor(Script& script)
{
  sen_component_hooks hooks {};
  hooks.size = static_cast<uint32_t>(sizeof(sen_component_hooks));
  hooks.user = &script;
  hooks.user_free = &onScriptFree;
  hooks.preload = &onScriptPreload;
  hooks.load = &onScriptLoad;
  hooks.init = &onScriptInit;
  hooks.run_starting = &onScriptRunStarting;
  hooks.cycle = &onScriptCycle;
  hooks.run_ended = &onScriptRunEnded;
  hooks.unload = &onScriptUnload;
  hooks.post_unload_cleanup = &onScriptPostUnloadCleanup;
  return hooks;
}

/// What a join answered, and the join run somewhere a test can give up on. A future from std::async
/// blocks in its own destructor, so a join that never returns would hang the whole suite instead of
/// failing one test; a detached thread handing its answer to a promise does not.
struct JoinAnswer
{
  sen_status status = SEN_OK;
  int32_t exitCode = -1;
};

[[nodiscard]] inline std::future<JoinAnswer> joinOnAnotherThread(sen_kernel kernel)
{
  auto answered = std::make_shared<std::promise<JoinAnswer>>();
  std::future<JoinAnswer> future = answered->get_future();
  std::thread(
    [kernel, answered]
    {
      JoinAnswer answer;
      answer.status = sen_kernel_join(kernel, &answer.exitCode);
      answered->set_value(answer);
    })
    .detach();
  return future;
}

/// Holds whatever a test took, so a failed expectation still gives the next test a clear process:
/// the kernel slot and the component records are process-wide and outlive one test.
class ScriptFixture: public ::testing::Test
{
protected:
  void TearDown() override
  {
    if (kernel_ != nullptr)
    {
      std::ignore = sen_kernel_request_stop(kernel_, 0);
      // A join a test left on another thread must return before the kernel can be released under it.
      bool joinsReturned = true;
      for (const auto& join: joinsElsewhere_)
      {
        joinsReturned =
          joinsReturned && join.wait_for(std::chrono::seconds(10) * SEN_TEST_SLOWDOWN) == std::future_status::ready;
      }
      if (!joinsReturned)
      {
        ADD_FAILURE() << "a join on another thread did not return, so the kernel is left unreleased";
      }
      else
      {
        std::ignore = sen_kernel_join(kernel_, nullptr);
        if (sen_kernel_release(kernel_) != SEN_OK)
        {
          ADD_FAILURE() << "the kernel could not be released and is leaked: " << sen_last_error();
        }
      }
      kernel_ = nullptr;
    }
    joinsElsewhere_.clear();
    if (config_ != nullptr)
    {
      std::ignore = sen_config_release(config_);
      config_ = nullptr;
    }
    for (sen_component component: components_)
    {
      std::ignore = sen_component_release(component);
    }
    components_.clear();
  }

  [[nodiscard]] sen_config takeConfig(const char* yaml = "kernel:\n  appName: sen_c_tests\n")
  {
    EXPECT_EQ(sen_config_take_from_yaml_string(yaml, &config_), SEN_OK) << sen_last_error();
    return config_;
  }

  [[nodiscard]] sen_component add(const sen_component_desc& desc, const sen_component_hooks& hooks)
  {
    sen_component component = nullptr;
    EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_OK) << sen_last_error();
    components_.push_back(component);
    return component;
  }

  [[nodiscard]] sen_kernel takeKernel()
  {
    EXPECT_EQ(sen_kernel_take_new(config_, &kernel_), SEN_OK) << sen_last_error();
    config_ = nullptr;  // consumed whether the take succeeds or fails
    return kernel_;
  }

  /// A join run on another thread, kept so the teardown waits for it before releasing the kernel.
  [[nodiscard]] std::shared_future<JoinAnswer> joinElsewhere(sen_kernel kernel)
  {
    return joinsElsewhere_.emplace_back(joinOnAnotherThread(kernel).share());
  }

  /// A component's hooks keep a pointer to its script and the library frees it at the release, which
  /// happens in the teardown, after a test body's own locals are gone. So the fixture owns them.
  [[nodiscard]] Script& newScript() { return scripts_.emplace_back(); }

  /// Adds a C++ component to the configuration at a group, with the defaults Sen's loader gives one. The kernel calls
  /// it until the release, which may be in the teardown, so the fixture owns it.
  template <typename T>
  T& addCpp(std::unique_ptr<T> component, const char* name, uint32_t group)
  {
    addCppComponent(config_, *component, name, group);
    T& added = *component;
    cppComponents_.push_back(std::move(component));
    return added;
  }

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  std::deque<Script> scripts_;
  std::vector<std::unique_ptr<sen::kernel::Component>> cppComponents_;
  sen_config config_ = nullptr;
  sen_kernel kernel_ = nullptr;
  std::vector<sen_component> components_;
  std::vector<std::shared_future<JoinAnswer>> joinsElsewhere_;
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

}  // namespace sen_c_fixture

#endif  // SEN_C_TEST_SCRIPT_FIXTURE_H
