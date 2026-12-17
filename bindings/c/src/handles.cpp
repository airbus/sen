// === handles.cpp =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "handles.h"

#include "sen/c/sen.h"

// implementation
#include "counts.h"
#include "exports.h"
#include "held_handles.h"
#include "last_error.h"
#include "packages.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/result.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/meta/var.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel.h"

// generated
#include "stl/sen/kernel/basic_types.stl.h"

// spdlog
#include <spdlog/spdlog.h>

// std
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::c::impl
{
namespace
{

// The one kernel and the records the binding has not let go of. Both are process-wide: the kernel
// slot is a property of the process, and a record can outlive everything that owned it.
std::mutex& processMutex()
{
  static std::mutex value;
  return value;
}

KernelRecord*& currentKernel()
{
  static KernelRecord* value = nullptr;
  return value;
}

std::vector<ComponentRecordPtr>& bindingHeld()
{
  static std::vector<ComponentRecordPtr> value;
  return value;
}

// Set for as long as a thread is inside a component's run. It answers the entries whose rule is
// "any thread that is not a component's runner"; which runner it is comes from the thread id.
thread_local bool insideARunner = false;

// Set for as long as this library's own thread is running the kernel. The start-up and unload hooks are
// entered there, and an entry that waits for this thread from this thread never returns.
thread_local bool insideTheKernelsThread = false;

[[nodiscard]] std::string textOrPlaceholder(const char* what)
{
  const char* text = what != nullptr ? what : sen_last_error();
  if (text == nullptr || *text == '\0')
  {
    return "no message given";
  }
  return {text};
}

}  // namespace

bool onARunnerThread() noexcept { return insideARunner; }

void markRunnerThread(bool inside) noexcept { insideARunner = inside; }

bool onTheKernelsOwnThread() noexcept { return insideTheKernelsThread; }

void markKernelThread(bool inside) noexcept { insideTheKernelsThread = inside; }

bool takeKernelSlot(KernelRecord* record)
{
  const std::scoped_lock lock(processMutex());
  if (currentKernel() != nullptr)
  {
    return false;
  }
  currentKernel() = record;
  return true;
}

void clearKernelSlot(KernelRecord* record)
{
  const std::scoped_lock lock(processMutex());
  if (currentKernel() == record)
  {
    currentKernel() = nullptr;
  }
}

void rememberForBinding(const ComponentRecordPtr& record)
{
  const std::scoped_lock lock(processMutex());
  bindingHeld().push_back(record);
}

bool forgetForBinding(ComponentRecord* record)
{
  ComponentRecordPtr held;  // released after the lock, so no user_free of the binding's runs under it
  {
    const std::scoped_lock lock(processMutex());
    auto& records = bindingHeld();
    const auto itr =
      std::find_if(records.begin(), records.end(), [record](const auto& elem) { return elem.get() == record; });
    if (itr == records.end() || (*itr)->heldByOwner())
    {
      return false;
    }
    held = std::move(*itr);
    records.erase(itr);
  }
  return true;
}

//--------------------------------------------------------------------------------------------------------------
// ComponentRecord
//--------------------------------------------------------------------------------------------------------------

ComponentRecord::ComponentRecord(const sen_component_desc& desc, const sen_component_hooks& hooks, VarMap params)
  : name_(desc.name != nullptr ? desc.name : "")
  , params_(std::move(params))
  , hooks_(hooks)
  , group_(desc.group)
  , realTimeOnly_(desc.real_time_only != 0U)
  , cycleNs_(desc.cycle_ns)
  , heldHandles_("component '" + name_ + "'", "the calling component stopped before the answer")
{
  holdUser(hooks_.user_free);
}

ComponentRecord::~ComponentRecord() { freeUser(); }

void ComponentRecord::freeUser() noexcept { freeUserOnce(hooks_.user_free, hooks_.user); }

void ComponentRecord::disownUser() noexcept
{
  if (hooks_.user_free != nullptr)
  {
    hooks_.user_free = nullptr;
    counts().heldUsers.fetch_sub(1U);
  }
}

sen_component ComponentRecord::handle() noexcept
{
  return reinterpret_cast<sen_component>(this);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

sen_status ComponentRecord::checkRunnerEntry() const
{
  if (insideUserFree())
  {
    return fail(SEN_E_DETACHED, "nothing of the component is reachable from inside a user_free");
  }
  const Phase phase = phase_.load();
  if (phase == Phase::detached)
  {
    return fail(SEN_E_DETACHED, "the component has been released");
  }
  if (phase != Phase::running)
  {
    return fail(SEN_E_STATE, "the component is not running: its context exists only inside run");
  }
  if (std::this_thread::get_id() != runnerThread_)
  {
    return fail(SEN_E_WRONG_THREAD, "this entry belongs to the component's runner and this is another thread");
  }
  return SEN_OK;
}

void ComponentRecord::recordFailure(const char* what)
{
  std::string text = textOrPlaceholder(what);
  {
    // Any thread may report; whoever reads failed_ as set and then takes the lock finds the text written.
    const std::scoped_lock lock(failureMutex_);
    if (failed_.exchange(true))
    {
      return;  // the first failure is the one that is kept
    }
    failureText_ = text;
  }
  spdlog::error("component '{}' failed: {}", name_, text);

  // The stop is asked as the failure is recorded, before the run too, so its code is the one the kernel keeps. Sen
  // drops a stop asked before it runs, and it is asked again later (see KernelRecord::pushStopIfRequested); a failed
  // start-up ends the start either way.
  requestStopFor(*this, 1);
}

void ComponentRecord::releaseHandles() noexcept
{
  // Everything the component was handed is released before its handles are marked dead.
  heldHandles_.release();
  phase_.store(Phase::detached);
}

void ComponentRecord::reportUp()
{
  bool expected = false;
  if (record_ != nullptr && reportedUp_.compare_exchange_strong(expected, true))
  {
    record_->componentIsUp();
  }
}

sen::kernel::FuncResult ComponentRecord::preload(sen::kernel::PreloadApi&& api)
{
  // Sen preloads every runner before it brings any group up, so a linked package's types are in
  // the registry before any component loads, whatever order the groups are in.
  if (record_ != nullptr)
  {
    record_->addLinkedTypesOnce(api.getTypes());
  }

  runStartupHook(hooks_.preload, "preload");
  return Ok();
}

sen::kernel::FuncResult ComponentRecord::load(sen::kernel::LoadApi&& api)
{
  std::ignore = api;
  runStartupHook(hooks_.load, "load");
  return Ok();
}

std::optional<sen::Duration> ComponentRecord::cycleTime() const noexcept
{
  // The period the component was added with is the one its loop runs at, so it is known before the loop starts.
  return Duration {cycleNs_};
}

sen::kernel::PassResult ComponentRecord::init(sen::kernel::InitApi&& api)
{
  std::ignore = api;
  if (record_ != nullptr)
  {
    record_->enteringStartupHookOnThisThread();
  }

  if (hooks_.init == nullptr)
  {
    return done();  // a component with no init hook is done at once
  }

  clearLastError();
  int64_t retryAfterNs = 0;
  const sen_pass result = hooks_.init(hooks_.user, handle(), &retryAfterNs);

  if (result != SEN_PASS_DONE && result != SEN_PASS_NOT_DONE)
  {
    recordFailure(nullptr);
  }
  if (failed_)
  {
    throw std::runtime_error(startupFailureText("init"));
  }

  if (result == SEN_PASS_NOT_DONE)
  {
    return delay(Duration {std::max<int64_t>(retryAfterNs, 0)});
  }
  return done();
}

sen::kernel::FuncResult ComponentRecord::run(sen::kernel::RunApi& api)
{
  // Nothing may leave this function: a throw out of run ends the process, and so does an error return. Whatever goes
  // wrong here becomes the component's reported failure.
  try
  {
    runLoop(api);
  }
  catch (const std::exception& err)
  {
    recordFailure(err.what());
    releaseHandles();
  }
  catch (...)
  {
    recordFailure("an exception of an unknown type");
    releaseHandles();
  }

  // Reported after a failure too, so a start waiting for this component returns.
  reportUp();
  markRunnerThread(false);
  runApi_ = nullptr;
  return Ok();
}

sen::kernel::FuncResult ComponentRecord::unload(sen::kernel::UnloadApi&& api)
{
  std::ignore = api;
  if (record_ != nullptr)
  {
    record_->enteringStartupHookOnThisThread();
  }

  // Every path into unload has the component's work already finished, so its handles are dead by
  // the time the hook could ask. A component whose loop never ran arrives here still holding them.
  releaseHandles();

  if (failed_ || hooks_.unload == nullptr)
  {
    return Ok();
  }

  clearLastError();
  if (hooks_.unload(hooks_.user, handle()) != SEN_OK)
  {
    spdlog::error("component '{}' failed while unloading: {}", name_, textOrPlaceholder(nullptr));
  }
  return Ok();
}

void ComponentRecord::postUnloadCleanup()
{
  if (record_ != nullptr)
  {
    record_->enteringStartupHookOnThisThread();
  }

  if (failed_ || hooks_.post_unload_cleanup == nullptr)
  {
    return;
  }

  clearLastError();
  if (hooks_.post_unload_cleanup(hooks_.user, handle()) != SEN_OK)
  {
    spdlog::error("component '{}' failed in its post-unload clean-up: {}", name_, textOrPlaceholder(nullptr));
  }
}

void ComponentRecord::runLoop(sen::kernel::RunApi& api)
{
  runApi_ = &api;
  runnerThread_ = std::this_thread::get_id();
  markRunnerThread(true);
  phase_.store(Phase::running);

  // A failure reported before the run asked a stop Sen dropped, so the run asks it again as it begins.
  if (failed_ && record_ != nullptr)
  {
    record_->requestStop(1);
  }

  if (hooks_.run_starting != nullptr)
  {
    clearLastError();
    if (hooks_.run_starting(hooks_.user, handle()) != SEN_OK)
    {
      recordFailure(nullptr);
    }
  }

  reportUp();

  if (!failed_)
  {
    std::ignore = api.execLoop(Duration {cycleNs_}, [this] { cycleWork(); });
  }

  // The run-ended hook is the last thing the component sees, and it sees it after everything it
  // held has gone. A component that failed does not see it at all.
  const bool failed = failed_;
  releaseHandles();
  if (!failed && hooks_.run_ended != nullptr)
  {
    clearLastError();
    if (hooks_.run_ended(hooks_.user, handle()) != SEN_OK)
    {
      spdlog::error("component '{}' failed as its run ended: {}", name_, textOrPlaceholder(nullptr));
    }
  }
}

void ComponentRecord::cycleWork()
{
  if (record_ != nullptr)
  {
    record_->pushStopIfRequested();
  }

  heldHandles_.cycleStep(runApi_->getTime(), failed_);

  if (failed_ || hooks_.cycle == nullptr)
  {
    return;
  }

  clearLastError();
  if (hooks_.cycle(hooks_.user, handle()) != SEN_OK)
  {
    recordFailure(nullptr);
  }
}

void ComponentRecord::runStartupHook(sen_hook_fn hook, const char* phase)
{
  if (record_ != nullptr)
  {
    record_->enteringStartupHookOnThisThread();
  }

  if (hook != nullptr)
  {
    clearLastError();
    if (hook(hooks_.user, handle()) != SEN_OK)
    {
      recordFailure(nullptr);
    }
  }

  if (failed_)
  {
    throw std::runtime_error(startupFailureText(phase));
  }
}

std::string ComponentRecord::startupFailureText(const char* phase) const
{
  std::string text = "component '";
  text.append(name_);
  text.append("' failed in ");
  text.append(phase);
  text.append(": ");
  {
    const std::scoped_lock lock(failureMutex_);
    text.append(failureText_);
  }
  return text;
}

//--------------------------------------------------------------------------------------------------------------
// ConfigRecord
//--------------------------------------------------------------------------------------------------------------

ConfigRecord::~ConfigRecord()
{
  for (const auto& component: components)
  {
    component->ownerLetGo();
  }
  freeUserOnce(kernelHooks.user_free, kernelHooks.user);
}

//--------------------------------------------------------------------------------------------------------------
// KernelRecord
//--------------------------------------------------------------------------------------------------------------

KernelRecord::KernelRecord(ConfigRecord& taken)
  : components_(std::move(taken.components)), kernelHooks_(taken.kernelHooks), kernelHooksSet_(taken.kernelHooksSet)
{
  // The hooks' user belongs to this record from here on, on a failing path too, so the configuration never frees it.
  taken.kernelHooks = sen_kernel_hooks {};
  taken.kernelHooksSet = false;

  try
  {
    auto config = std::move(taken.config);
    const auto runMode = config.getParams().runMode;
    virtualTime_ = runMode == sen::kernel::RunMode::virtualTime || runMode == sen::kernel::RunMode::virtualTimeRunning;

    for (const auto& component: components_)
    {
      // Sen's own defaults for a component, which are the loader's and not a zero-filled struct: a
      // default eviction policy and sleep policy of nothing are two different answers from these.
      sen::kernel::ComponentConfig componentConfig {};
      componentConfig.priority = sen::kernel::Priority::nominalMin;
      componentConfig.group = component->group();
      componentConfig.inQueue = {sen::kernel::QueueEvictionPolicy::dropNewest, 0U};
      componentConfig.outQueue = componentConfig.inQueue;
      componentConfig.sleepPolicy = sen::kernel::SystemSleep {};

      sen::kernel::KernelConfig::ComponentToLoad entry;
      entry.component.instance = component.get();
      entry.component.info.name = component->name();
      entry.component.config = componentConfig;
      entry.config = componentConfig;
      entry.params = component->params();
      config.addToLoad(std::move(entry));
    }

    // This library's own component, for the exports (see makeExportsComponent).
    if (sen::c::impl::exportCount() != 0U)
    {
      exportsComponent_ = sen::c::impl::makeExportsComponent(*this);
      sen::kernel::ComponentConfig componentConfig {};
      componentConfig.priority = sen::kernel::Priority::nominalMin;
      componentConfig.inQueue = {sen::kernel::QueueEvictionPolicy::dropNewest, 0U};
      componentConfig.outQueue = componentConfig.inQueue;
      componentConfig.sleepPolicy = sen::kernel::SystemSleep {};

      sen::kernel::KernelConfig::ComponentToLoad entry;
      entry.component.instance = exportsComponent_.get();
      entry.component.info.name = "sen_c_exports";
      entry.component.config = componentConfig;
      entry.config = componentConfig;
      config.addToLoad(std::move(entry));
    }

    componentsExpected_ = components_.size();
    if (taken.failKernelRecord)
    {
      throw std::runtime_error("the kernel's record failed as a test asked");
    }
    kernel_ = std::make_unique<sen::kernel::Kernel>(std::move(config));
    attachComponents(*this);
  }
  catch (...)
  {
    // No destructor runs for a record whose constructor throws: the components go back to the binding, which can then
    // release their handles, and the hooks' user is freed, as the record's release does.
    for (const auto& component: components_)
    {
      component->ownerLetGo();
    }
    freeKernelHooksUser();
    throw;
  }
}

KernelRecord::~KernelRecord()
{
  if (thread_.joinable())
  {
    kernel_->requestStop(stopExitCode_.load());
    thread_.join();
  }

  for (const auto& component: components_)
  {
    component->ownerLetGo();
  }
  freeKernelHooksUser();
}

void KernelRecord::freeKernelHooksUser() noexcept { freeUserOnce(kernelHooks_.user_free, kernelHooks_.user); }

sen_kernel KernelRecord::handle() noexcept
{
  return reinterpret_cast<sen_kernel>(this);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

void KernelRecord::addLinkedTypesOnce(sen::CustomTypeRegistry& registry)
{
  if (!typesAdded_.exchange(true))
  {
    sen::c::impl::addLinkedTypesTo(registry);
    sen::c::impl::addExportsTo(registry, *this);
  }
}

sen_status KernelRecord::start()
{
  if (started_.exchange(true))
  {
    return fail(SEN_E_STATE, "the kernel has already been started");
  }

  try
  {
    if (failThreadCreation_)
    {
      throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    }
    thread_ = std::thread([this] { runOnLibraryThread(); });
  }
  catch (const std::exception& err)
  {
    // No thread will end the run, so the start ends it: the join then returns at once, as after any failed start.
    finish(1, std::string("the library's thread could not be created: ") + err.what());
  }

  std::unique_lock lock(mutex_);
  condition_.wait(lock, [this] { return componentsUp_ >= componentsExpected_ || threadFinished_; });
  if (cameUpAfterAFailedStartUp_)
  {
    waitUntilThreadFinished(lock);
  }
  if (startFailed_)
  {
    return fail(SEN_E_INTERNAL, startFailure_);
  }
  return SEN_OK;
}

void KernelRecord::runOnLibraryThread()
{
  // Marked for the whole of the kernel's life on this thread: every start-up and unload hook is entered
  // from here, and a join or a release asked for in one of them would be waiting for this thread.
  markKernelThread(true);
  int exitCode = 0;
  std::string failure;
  try
  {
    exitCode = kernel_->run(sen::kernel::KernelBlockMode::doBlock);
  }
  catch (const std::exception& err)
  {
    failure = err.what();
  }
  catch (...)
  {
    failure = "the kernel failed to start and threw an exception of an unknown type";
  }
  if (!failure.empty())
  {
    exitCode = 1;  // a start that failed is a component that failed, and answers as one that fails in its run
  }
  // No component runs from here on, so none can link a package into the kernel's registry. A published object can
  // outlive the run (a subscription that read it holds it), so the binding's side of each object a pipeline built ends
  // here.
  sen::c::impl::forgetRunningRegistry();
  sen::c::impl::releasePipelineObjects();

  // The last component hook that could run on this thread has left it: the kernel's own shutdown
  // unloads on this thread, and a start that threw was shut down before the throw arrived here.
  if (threadStartingFired_)
  {
    callKernelHook(kernelHooks_.thread_ending);
  }

  finish(exitCode, std::move(failure));
  markKernelThread(false);
}

void KernelRecord::finish(int32_t exitCode, std::string failure)
{
  exitCode_.store(exitCode);
  threadDone_.store(true);
  {
    const std::scoped_lock lock(mutex_);
    startFailed_ = !failure.empty();
    startFailure_ = std::move(failure);
    threadFinished_ = true;
  }
  condition_.notify_all();
}

sen_status KernelRecord::join(int32_t* exitCodeOut)
{
  if (!started_)
  {
    return fail(SEN_E_STATE, "the kernel was never started");
  }

  int32_t exitCode = 0;
  auto state = JoinState::none;
  if (joinState_.compare_exchange_strong(state, JoinState::joining))
  {
    try
    {
      waitForLibraryThread();
    }
    catch (...)
    {
      joinState_.store(JoinState::none);  // nothing was freed, so a later join waits again
      throw;
    }

    // A component whose loop never ran released nothing on a runner of its own, so the thread that
    // joins does it instead. That is the only way left for a start-up that never reached it.
    for (const auto& component: components_)
    {
      component->releaseHandles();
    }

    // Nothing of a component's can fire after this: one that came up was unloaded before the thread ended, and
    // one that never ran never will. So each user is freed here, once, on the joining thread.
    for (const auto& component: components_)
    {
      component->freeUser();
    }
    freeKernelHooksUser();

    // Read before the join is marked done, after which a release may free the record.
    exitCode = exitCode_.load();
    joinState_.store(JoinState::done);
  }
  else if (state == JoinState::joining)
  {
    return fail(SEN_E_STATE, "another join of this kernel has not returned");
  }
  else
  {
    exitCode = exitCode_.load();
  }

  if (exitCodeOut != nullptr)
  {
    *exitCodeOut = exitCode;
  }
  return SEN_OK;
}

const char* KernelRecord::releaseRefusal() const noexcept
{
  switch (joinState_.load())
  {
    case JoinState::none:
      return started_ ? "the kernel is still running: join it first" : nullptr;
    case JoinState::joining:
      return "the kernel is being joined: that join has to return before a release";
    case JoinState::done:
      return nullptr;
  }
  return nullptr;
}

void KernelRecord::waitUntilThreadFinished(std::unique_lock<std::mutex>& lock)
{
  while (!threadFinished_)
  {
    if (!stopAsked_.load())
    {
      condition_.wait(lock, [this] { return threadFinished_ || stopAsked_.load(); });
      continue;
    }

    // Sen drops a stop asked before it marks itself running (see pushStopIfRequested), so the stop is asked again
    // until the thread ends.
    lock.unlock();
    pushStopIfRequested();
    lock.lock();
    std::ignore = condition_.wait_for(lock, std::chrono::milliseconds(2), [this] { return threadFinished_; });
  }
}

void KernelRecord::waitForLibraryThread()
{
  {
    std::unique_lock lock(mutex_);
    waitUntilThreadFinished(lock);
  }

  if (thread_.joinable())
  {
    thread_.join();
  }
}

void KernelRecord::requestStop(int32_t exitCode)
{
  {
    // Under the lock, so a waiter that has just read no stop is already waiting when the notify comes. The first
    // request's code stands, as in Sen, and every stop asked again carries it.
    const std::scoped_lock lock(mutex_);
    if (!stopAsked_.load())
    {
      stopExitCode_.store(exitCode);
      stopAsked_.store(true);
    }
  }
  condition_.notify_all();
  kernel_->requestStop(stopExitCode_.load());
}

void KernelRecord::pushStopIfRequested()
{
  if (stopAsked_.load())
  {
    kernel_->requestStop(stopExitCode_.load());
  }
}

void KernelRecord::componentIsUp()
{
  const bool failedStartUp = kernel_->startUpFailed();
  {
    const std::scoped_lock lock(mutex_);
    ++componentsUp_;
    cameUpAfterAFailedStartUp_ = cameUpAfterAFailedStartUp_ || failedStartUp;
  }
  condition_.notify_all();
}

void KernelRecord::enteringStartupHookOnThisThread()
{
  if (!threadStartingFired_.exchange(true))
  {
    callKernelHook(kernelHooks_.thread_starting);
  }
}

void KernelRecord::callKernelHook(sen_hook_fn hook)
{
  if (!kernelHooksSet_ || hook == nullptr)
  {
    return;
  }

  clearLastError();
  if (hook(kernelHooks_.user, nullptr) != SEN_OK)
  {
    spdlog::error("a kernel thread hook failed: {}", textOrPlaceholder(nullptr));
  }
}

}  // namespace sen::c::impl
