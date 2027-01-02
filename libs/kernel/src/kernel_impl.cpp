// === kernel_impl.cpp =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "kernel_impl.h"

// implementation
#include "crash_reporter.h"
#include "kernel_component.h"
#include "operating_system.h"
#include "pipeline_component.h"
#include "runner.h"
#include "wall_clock.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/move_only_function.h"
#include "sen/core/base/scope_guard.h"
#include "sen/core/base/span.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/var.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/tracer.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"
#include "stl/sen/kernel/network_footprint.stl.h"

// spdlog
#include <spdlog/logger.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>
#include <spdlog_config.h>

// std
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace sen::kernel::impl
{

KernelImpl::KernelImpl(std::shared_ptr<kernel::OperatingSystem> os, Kernel& subject, KernelConfig config)
  : config_(std::move(config))
  , os_(std::move(os))
  , subject_(subject)
  , pluginManager_(os_)
  , executor_(runners_)
  , isRunning_(false)
  , isStopping_(false)
  , requestedExitCode_(0)
  , sessionManager_(
      *this,
      [this](const auto& name) { sessionAvailable(name); },
      [this](const auto& name) { sessionUnavailable(name); })
  , tracerFactory_(getDefaultTracerFactory())
{
}

// Out of line because the members declared in the header are incomplete there. The crash reporter
// is deliberately not disarmed here: it is armed once for the process by whoever owns the process,
// so one kernel going would otherwise leave every other kernel, and the host, unreported.
KernelImpl::~KernelImpl() = default;

bool KernelImpl::supportsSleepFactor() const noexcept { return config_.getParams().runMode == RunMode::realTime; }

void KernelImpl::setSleepFactor(double factor)
{
  if (!supportsSleepFactor())
  {
    throw std::invalid_argument("sleepFactor is available only in real time mode");
  }
  if (!std::isfinite(factor))
  {
    throw std::invalid_argument("sleepFactor must be finite");
  }
  sleepFactor_.store(factor, std::memory_order_relaxed);
}

void KernelImpl::setTimeCompression(double compression)
{
  if (!std::isfinite(compression) || compression <= 0.0)
  {
    throw std::invalid_argument("timeCompression must be a finite number greater than 0");
  }
  timeCompression_.store(compression, std::memory_order_relaxed);
}

int KernelImpl::run(KernelBlockMode blockMode)
{
  if (isRunning_)
  {
    return 0;
  }

  isStopping_ = false;
  requestedExitCode_ = EXIT_SUCCESS;
  blockMode_ = blockMode;
  const auto startEnds = makeScopeGuard([this]() { isStarting_ = false; });
  {
    const std::scoped_lock gate(stepGateMutex_);
    stepsClosed_ = false;
    flushOwed_ = false;
  }
  isStarting_ = true;
  {
    Lock lock(usageMutex_);

    configureCrashReporting();
    setCrashPhase("starting");

    if (!configured_)
    {
      configure();
      configured_ = true;
    }

    executor_.startUp(config_.getParams().lockMemoryPages, config_.getParams().limitCpuIdleLatency);

    // Can only be started after components are preloaded to ensure a trace component can install the tracer factory.
    sessionManager_.startMessageProcessing();

    setCrashComponents();
  }

  getKernelLogger()->debug("running");
  setCrashPhase("running");

  isRunning_ = true;
  isStarting_ = false;

  // requestStop only records a request made while the groups come up, and a component that fails then
  // makes one. Re-reading the states after the flag stops the kernel for it, also in doNotBlock.
  // Anything that fails later reaches requestStop directly.
  const auto& runners = getRunners();
  const bool aComponentFailed = std::any_of(
    runners.begin(), runners.end(), [](const auto& runner) { return runner->getState() == ComponentState::error; });
  if (aComponentFailed)
  {
    // a stop asked for before that does not hide the failure
    requestedExitCode_ = componentFailureExitCode;
    requestStop(componentFailureExitCode);
  }
  else if (blockMode == KernelBlockMode::doNotBlock && stopRequested_)
  {
    SPDLOG_LOGGER_WARN(getKernelLogger(),
                       "the kernel was asked to stop while it started with doNotBlock. The request is "
                       "recorded; shut the kernel down from the thread that started it.");
  }

  return applyRunMode(blockMode);
}

void KernelImpl::requestStop(int exitCode)
{
  bool isUp = false;
  {
    std::unique_lock<std::mutex> lock(stopRequestedConditionMutex_);  // NOSONAR
    // read in this order, since run sets the one before it clears the other
    const bool isComingUp = isStarting_;
    isUp = isRunning_;
    if ((!isComingUp && !isUp) || isStopping_)
    {
      return;
    }

    // A recorded request does not end the call. In doNotBlock the request may have come from a component
    // thread, which cannot run the shutdown, so the embedder calls this again from the thread that started
    // the kernel and that call has to do the work. The first exit code stands: the component asked first.
    if (!stopRequested_)
    {
      requestedExitCode_ = exitCode;
      stopRequested_.store(true);
    }
  }
  stopRequestedCondition_.notify_one();

  if (blockMode_ != KernelBlockMode::doNotBlock)
  {
    // The step this was asked in is the last. In doNotBlock the embedder may go on stepping.
    closeSteps();
    return;
  }

  // The thread that starts the kernel is still at work. Whoever started it shuts it down.
  if (!isUp)
  {
    return;
  }

  // In doNotBlock nobody is waiting to run the shutdown, so the caller runs it, except when the caller
  // is a component's own thread. Shutting down from there reaches that component's own stopThread, which
  // joins the calling thread: EDEADLK, and the join failure ends in std::terminate. So the ordinary
  // `exit` in a terminal component aborted the process instead of stopping it.
  //
  // The request is recorded either way. In doNotBlock the embedder owns the driving thread, so it is the
  // embedder's job to notice and shut the kernel down from there.
  if (executor_.isCurrentThreadAComponent())
  {
    SPDLOG_LOGGER_WARN(getKernelLogger(),
                       "a component asked the kernel to stop from its own thread, and this kernel was "
                       "started with doNotBlock. The request is recorded; shut the kernel down from the "
                       "thread that started it.");
    return;
  }

  doStop();
}

int KernelImpl::applyRunMode(KernelBlockMode blockMode)
{
  // do this check before starting any runner
  WallClock::hardwareSupportsInvariantTSC();

  switch (config_.getParams().runMode)
  {
    case RunMode::startAndStop:
    {
      executor_.waitUntilStarted();
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    break;

    case RunMode::realTime:
    case RunMode::virtualTime:
    {
      if (blockMode == KernelBlockMode::doBlock)
      {
        idleThread();
      }
      else
      {
        executor_.waitUntilStarted();
        return requestedExitCode_;
      }
    }
    break;

    case RunMode::virtualTimeRunning:
    {
      executor_.waitUntilStarted();
      if (!virtualTimeRunners_.empty())
      {
        while (!stopRequested_.load())
        {
          advanceTimeDrainInputsAndUpdate(computeNextExecutionDeltaTime());
          flushVirtualTime();
        }
      }
    }
    break;
  }

  doStop();
  return requestedExitCode_;
}

void KernelImpl::idleThread()
{
  std::unique_lock<std::mutex> lock(stopRequestedConditionMutex_);  // NOSONAR
  stopRequestedCondition_.wait(lock, [this]() { return stopRequested_.load(); });
}

void KernelImpl::configureCrashReporting()
{
  // A self-armed process keeps its reporter whatever this kernel asks for, so the key has to reach
  // the reporter. Set either way, because the last kernel to configure owns the record.
  const bool disabled = config_.getParams().crashReportDisabled;
  CrashReporter::get().setReportSuppressed(disabled);

  if (!disabled)
  {
    CrashReporter::get().registerKernel(config_);
  }
}

// Called once the components have loaded: before that the kernel knows their names from the
// configuration but not the build each was made by.
void KernelImpl::setCrashComponents() const
{
  if (!config_.getParams().crashReportDisabled)
  {
    CrashReporter::get().setComponents(loadedComponents_, importedPackages_);
  }
}

void KernelImpl::setCrashPhase(const char* phase) const
{
  if (!config_.getParams().crashReportDisabled)
  {
    CrashReporter::get().setPhase(phase);
  }
}

void KernelImpl::doStop()
{
  // One shutdown, whoever asks. Two threads can reach here together now that a second request runs the
  // shutdown rather than returning.
  bool notStoppingYet = false;
  if (!isStopping_.compare_exchange_strong(notStoppingYet, true))
  {
    return;
  }

  setCrashPhase("stopping");

  // Before the components stop: a clock call still in flight would be left waiting for one of them.
  finishStepInFlight();

  // Before the components unload, not after: a worker holds a tracer owned by a trace component, and
  // inbound work run during an unload reaches a component that is going away. Kept out of the lock
  // below, because joining threads while holding a lifecycle mutex buys nothing.
  sessionManager_.stopMessageProcessing();

  {
    Lock lock(usageMutex_);
    executor_.shutDown();
  }

  isRunning_.store(false);
  isStopping_.store(false);
  stoppedCondition_.notify_all();
}

void KernelImpl::closeSteps()
{
  const std::scoped_lock gate(stepGateMutex_);
  stepsClosed_ = true;
}

void KernelImpl::finishStepInFlight()
{
  bool flushOwed = false;
  {
    std::unique_lock gate(stepGateMutex_);
    stepsClosed_ = true;
    stepGateCondition_.wait(gate, [this]() { return stepCallUnderWay_ == 0U; });
    flushOwed = std::exchange(flushOwed_, false);
  }

  // Safe from this thread: the gate is closed, no call is under way, and the runners are still up.
  if (flushOwed)
  {
    commitTheStep();
  }
}

bool KernelImpl::stepCallBegins()
{
  const std::scoped_lock gate(stepGateMutex_);
  if (stepsClosed_)
  {
    return false;
  }
  ++stepCallUnderWay_;
  return true;
}

void KernelImpl::stepCallEnded(bool leavesAFlush)
{
  {
    const std::scoped_lock gate(stepGateMutex_);
    --stepCallUnderWay_;
    flushOwed_ = leavesAFlush;
  }
  // One waiter at most: finishStepInFlight, from the single thread that gets through doStop.
  stepGateCondition_.notify_one();
}

void KernelImpl::configure()
{
  // configure the kernel logging
  configureSpdlog(config_.getParams().logConfig);

  // Both after configureSpdlog, which replaces the loggers' sinks, and both before any component thread
  // exists, which is the only moment a logger's sink vector can be appended to safely.
  if (!config_.getParams().crashReportDisabled)
  {
    CrashReporter::get().captureLogs();
  }

  // plug all requested plugins and create runners
  for (const auto& elem: config_.getPluginsToLoad())
  {
    auto pluginInfo = pluginManager_.plug(elem.path);
    pluginInfo.component.config = elem.config;
    loadedComponents_.push_back(pluginInfo.component.info);
    {
      auto runner = std::make_unique<Runner>(*this, *os_, pluginInfo.component, elem.config.group, elem.params);
      const std::unique_lock runnersLock(runnersMutex_);
      runners_.push_back(std::move(runner));
    }
  }

  // create the requested in-memory components
  for (auto elem: config_.getComponentsToLoad())
  {
    elem.component.config = elem.config;
    loadedComponents_.push_back(elem.component.info);
    {
      auto runner = std::make_unique<Runner>(*this, *os_, elem.component, elem.config.group, elem.params);
      const std::unique_lock runnersLock(runnersMutex_);
      runners_.push_back(std::move(runner));
    }
  }

  // create the requested pipelines
  for (const auto& elem: config_.getPipelinesToLoad())
  {
    pipelines_.push_back(std::make_unique<PipelineComponent>(elem, *this));
    ComponentContext context;
    context.instance = pipelines_.back().get();
    context.config = elem.config;
    context.info.name = elem.name;

    {
      auto runner = std::make_unique<Runner>(*this, *os_, context, elem.config.group, elem.params);
      const std::unique_lock runnersLock(runnersMutex_);
      runners_.push_back(std::move(runner));
    }
  }

  // add the kernel component
  kernelComponent_ = std::make_unique<KernelComponent>(this);
  {
    ComponentContext context;
    context.info.name = "kernel";
    context.config.group = 1U;
    context.config.priority = Priority::nominalMin;
    context.config.sleepPolicy = config_.getParams().sleepPolicy;
    context.instance = kernelComponent_.get();

    // it is the last one to start
    {
      auto runner = std::make_unique<Runner>(*this, *os_, context, 1U, VarMap {});
      const std::unique_lock runnersLock(runnersMutex_);
      runners_.push_back(std::move(runner));
    }
  }

  bool needsVirtualTime =
    config_.getParams().runMode == RunMode::virtualTime || config_.getParams().runMode == RunMode::virtualTimeRunning;

  // compute the list of runners using virtual time
  if (needsVirtualTime)
  {
    virtualTimeRunners_.reserve(runners_.size());
    for (const auto& runner: runners_)
    {
      if (!runner->getComponentContext().instance->isRealTimeOnly())
      {
        virtualTimeRunners_.emplace_back(runner.get());
      }
    }
    virtualTimeRunnersFutures_.reserve(virtualTimeRunners_.size());
  }
}

void KernelImpl::sessionAvailable(const std::string& name) const  // NOSONAR
{
  for (const auto& elem: runners_)
  {
    elem->getSessionsDiscoverer().sessionAvailable(name);
  }
}

void KernelImpl::sessionUnavailable(const std::string& name) const  // NOSONAR
{
  for (const auto& elem: runners_)
  {
    elem->getSessionsDiscoverer().sessionUnavailable(name);
  }
}

std::shared_ptr<spdlog::logger> KernelImpl::getKernelLogger()
{
  static std::shared_ptr<spdlog::logger> logger = []
  {
    constexpr auto loggerName = "kernel";
    auto logger = spdlog::get(loggerName);
    return logger ? logger : spdlog::stdout_color_mt(loggerName);
  }();
  return logger;
}

std::unique_ptr<Tracer> KernelImpl::makeTracer(std::string_view contextName) { return tracerFactory_(contextName); }

void KernelImpl::installTracerFactory(TracerFactory&& factory) { tracerFactory_ = std::move(factory); }

void KernelImpl::installFootprintReporter(sen::std_util::move_only_function<NetworkFootprintReporter>&& offlineReporter,
                                          sen::std_util::move_only_function<NetworkFootprint() const>&& runtimeReporter)
{
  // The installer owns both. A second component replacing these silently would leave the first one's
  // reports unreachable, and the failure would surface later as a report that is simply wrong about
  // the process rather than here, where the second installer is.
  if (networkOfflineReport_ || networkRuntimeReport_)
  {
    throwRuntimeError("a network footprint reporter is already installed; only one component may provide it");
  }

  networkOfflineReport_ = std::move(offlineReporter);
  networkRuntimeReport_ = std::move(runtimeReporter);
}

NetworkFootprint KernelImpl::generateOfflineNetworkFootprint(Span<const BusAddress> suppliedBusAddresses)
{
  Lock lock(usageMutex_);

  if (!configured_)
  {
    configure();
    configured_ = true;
  }

  bool shutdownStarted = false;
  try
  {
    executor_.preloadOnly();
    auto footprint = getOfflineNetworkFootprint(suppliedBusAddresses);

    // do not retry final component cleanup if shutDown() itself throws.
    shutdownStarted = true;
    executor_.shutDown();
    return footprint;
  }
  catch (...)
  {
    if (!shutdownStarted)
    {
      executor_.shutDown();
    }
    throw;
  }
}

NetworkFootprint KernelImpl::getOfflineNetworkFootprint(Span<const BusAddress> busAddresses) const
{
  if (!networkOfflineReport_)
  {
    throwRuntimeError("network footprint reporter is not installed; ensure the ether component is configured");
  }
  return networkOfflineReport_(busAddresses);
}

NetworkFootprint KernelImpl::getRuntimeNetworkFootprint() const
{
  if (!networkRuntimeReport_)
  {
    throwRuntimeError("runtime network footprint reporter is not installed; ensure the ether component is configured");
  }
  return networkRuntimeReport_();
}

Span<const ComponentInfo> KernelImpl::getImportedPackages() const noexcept { return importedPackages_; }

Span<const ComponentInfo> KernelImpl::getLoadedComponents() const noexcept { return loadedComponents_; }

std::optional<uint32_t> KernelImpl::getTransportProtocolVersion() const noexcept
{
  return sessionManager_.getTransportVersion();
}

void KernelImpl::registerImportedPackages(Span<const ComponentInfo> packages)
{
  // Deduplicate by name on insertion.
  for (const auto& pkg: packages)
  {
    const auto alreadyRegistered =
      std::any_of(importedPackages_.begin(),
                  importedPackages_.end(),
                  [&pkg](const ComponentInfo& existing) { return existing.name == pkg.name; });
    if (!alreadyRegistered)
    {
      importedPackages_.push_back(pkg);
    }
  }
}

}  // namespace sen::kernel::impl

extern "C" SEN_EXPORT void get0x2cfc8aa4Types(::sen::ExportedTypesList& types);  // basic_types.stl
extern "C" SEN_EXPORT void get0xf7949d6aTypes(::sen::ExportedTypesList& types);  // log.stl
extern "C" SEN_EXPORT void get0xc817451aTypes(::sen::ExportedTypesList& types);  // type_specs.stl
extern "C" SEN_EXPORT void get0x982f88ecTypes(::sen::ExportedTypesList& types);  // network_footprint.stl

extern "C" SEN_EXPORT void get0x5b269ebdTypes(::sen::ExportedTypesList& types)
{
  get0x2cfc8aa4Types(types);
  get0xf7949d6aTypes(types);
  get0xc817451aTypes(types);
  get0x982f88ecTypes(types);
}
