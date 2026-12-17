// === handles.h =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_HANDLES_H
#define SEN_C_HANDLES_H

#include "sen/c/sen.h"

// implementation
#include "held_handles.h"
#include "packages.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/var.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel.h"
#include "sen/kernel/kernel_config.h"

// std
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace sen::c::impl
{

class KernelRecord;
class ObjectRecord;
struct OwnedState;

/// Where a component is in its life, which decides an entry's refusal: before the run API exists nothing has been
/// handed out, and after the release everything has gone.
enum class Phase : uint8_t
{
  configured,  ///< added to a configuration; the start-up hooks run in this phase
  running,     ///< inside run, with the runner thread and the run API recorded
  detached     ///< released: every handle of the component is dead and says so
};

/// Which kind of owner an object handle's record answers to.
enum class OwnerKind : uint8_t
{
  component,      ///< a component a binding added to a configuration
  pipelineObject  ///< one object a pipeline built from an export
};

class ObjectOwner;

/// What a host handle points at: a tag, which every host entry reads as raw bytes before anything else, then its owner.
/// A handle of another kind passed as a host is refused without being read as an object it is not.
struct HostHandle
{
  uint64_t tag;
  ObjectOwner* owner;
};

inline constexpr uint64_t hostTag = 0x53454E484F535431ULL;  // "SENHOST1"

/// What an object handle's record answers to: the check its entries make, where the record goes when its last owner
/// lets go, what the binding made through it, and the APIs its objects reach Sen through.
class ObjectOwner
{
  SEN_NOCOPY_NOMOVE(ObjectOwner)

public:
  ObjectOwner() = default;
  virtual ~ObjectOwner() { host_.tag = 0U; }

public:
  /// The binding's handle for this owner as a host.
  [[nodiscard]] sen_host hostHandle() noexcept
  {
    return reinterpret_cast<sen_host>(&host_);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
  }

public:
  [[nodiscard]] virtual sen_status checkRunnerEntry() const = 0;
  /// After checkRunnerEntry, in every entry that makes something: a call, a registration, a source, a subscription or
  /// an object. A pipeline's object makes nothing in its make, before its registered hook, or from its release on.
  [[nodiscard]] virtual sen_status checkMaker() const = 0;
  [[nodiscard]] virtual bool isOnRunnerThread() const noexcept = 0;
  virtual void forgetKept(ObjectRecord* record) = 0;
  virtual void retireOffRunner(ObjectRecord* record) = 0;
  virtual void eraseOwned(OwnedState* state) = 0;

  [[nodiscard]] virtual OwnerKind kind() const noexcept = 0;
  [[nodiscard]] virtual HeldHandles& heldHandles() noexcept = 0;

  /// The answers' queue and the kernel's reads come through the first, the time through the second; each is null
  /// while the owner keeps none.
  [[nodiscard]] virtual sen::kernel::KernelApi* kernelApi() noexcept = 0;
  [[nodiscard]] virtual sen::kernel::RunApi* runApi() noexcept = 0;

  /// The record of the kernel the owner's objects live in, or nullptr while it has none.
  [[nodiscard]] virtual KernelRecord* kernelRecord() noexcept = 0;

  /// The period the owner's cycles run at, or nothing while it has none.
  [[nodiscard]] virtual std::optional<sen::Duration> cycleTime() const noexcept = 0;

  /// The glue the calls and registrations made through this owner go through, kept per class and member. The runner's.
  [[nodiscard]] LinkedPaths& linkedPaths() noexcept { return linkedPaths_; }

private:
  HostHandle host_ {hostTag, this};
  LinkedPaths linkedPaths_;
};

/// The owner a host handle names, or nullptr for a handle that is not one.
[[nodiscard]] inline ObjectOwner* toOwner(sen_host handle) noexcept
{
  if (handle == nullptr)
  {
    return nullptr;
  }
  uint64_t tag = 0U;
  std::memcpy(&tag, handle, sizeof(tag));  // the bytes, whatever the handle names
  if (tag != hostTag)
  {
    return nullptr;
  }
  return reinterpret_cast<const HostHandle*>(handle)->owner;  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

/// The Sen component behind a component handle. It turns Sen's hooks into the binding's and holds everything the
/// handle names. The binding and whatever configured the component each hold a reference to it; the record dies when
/// both have let go, so the binding may release its handle late.
class ComponentRecord final: public sen::kernel::Component, public ObjectOwner
{
  SEN_NOCOPY_NOMOVE(ComponentRecord)

public:
  ComponentRecord(const sen_component_desc& desc, const sen_component_hooks& hooks, VarMap params);
  ~ComponentRecord() override;

public:  // what this library reads of it
  [[nodiscard]] const std::string& name() const noexcept { return name_; }
  [[nodiscard]] uint32_t group() const noexcept { return group_; }
  [[nodiscard]] VarMap& params() noexcept { return params_; }
  [[nodiscard]] bool heldByOwner() const noexcept { return heldByOwner_; }
  void ownerLetGo() noexcept { heldByOwner_ = false; }
  void attachTo(KernelRecord* record) noexcept { record_ = record; }
  [[nodiscard]] KernelRecord* record() const noexcept { return record_; }

  /// The handle the binding knows this record by.
  [[nodiscard]] sen_component handle() noexcept;

  /// The check every entry that takes this handle makes: detached first, then the phase, then the
  /// thread, so a reader of a dead handle is told that and not that it is on the wrong thread.
  [[nodiscard]] sen_status checkRunnerEntry() const override;
  [[nodiscard]] sen_status checkMaker() const override { return SEN_OK; }  // its releasing check, at each maker

  /// Records the first failure and its text.
  void recordFailure(const char* what);

  /// Marks every handle of the component dead. Runs where the component's work ends: on its own
  /// runner for one that ran, and on the joining thread for one that never did.
  void releaseHandles() noexcept;

  /// Tells the kernel's record that this component is up, once only.
  void reportUp();

  /// Runs the binding's user_free once: at the join, or at the release for a kernel never joined.
  void freeUser() noexcept;

  /// Gives the user back to the binding when the entry that took it fails (sen_free_fn in sen.h).
  void disownUser() noexcept;

  [[nodiscard]] const sen::kernel::RunApi* runApi() const noexcept { return runApi_; }
  [[nodiscard]] sen::kernel::RunApi* runApi() noexcept override { return runApi_; }
  [[nodiscard]] sen::kernel::KernelApi* kernelApi() noexcept override { return runApi_; }
  [[nodiscard]] OwnerKind kind() const noexcept override { return OwnerKind::component; }
  [[nodiscard]] KernelRecord* kernelRecord() noexcept override { return record_; }
  [[nodiscard]] std::optional<sen::Duration> cycleTime() const noexcept override;

  /// What the binding made through this component, released by releaseHandles.
  [[nodiscard]] HeldHandles& heldHandles() noexcept override { return heldHandles_; }

  /// Every byte the component's stores hold, for the counts.
  [[nodiscard]] uint64_t mappedBytes() const noexcept { return heldHandles_.mappedBytes(); }

  /// True on the thread that is this component's runner.
  [[nodiscard]] bool isOnRunnerThread() const noexcept override { return std::this_thread::get_id() == runnerThread_; }
  [[nodiscard]] bool isDetachedPhase() const noexcept { return phase_.load() == Phase::detached; }

  void forgetKept(ObjectRecord* record) override { heldHandles_.forgetKept(record); }
  void retireOffRunner(ObjectRecord* record) override { heldHandles_.retireOffRunner(record); }
  void eraseOwned(OwnedState* state) override { heldHandles_.eraseOwned(state); }

public:  // Sen's hooks
  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& api) override;
  sen::kernel::FuncResult load(sen::kernel::LoadApi&& api) override;
  sen::kernel::PassResult init(sen::kernel::InitApi&& api) override;
  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override;
  sen::kernel::FuncResult unload(sen::kernel::UnloadApi&& api) override;
  void postUnloadCleanup() override;
  [[nodiscard]] bool isRealTimeOnly() const noexcept override { return realTimeOnly_; }

private:
  void runLoop(sen::kernel::RunApi& api);
  void runStartupHook(sen_hook_fn hook, const char* phase);
  void cycleWork();
  [[nodiscard]] std::string startupFailureText(const char* phase) const;

private:
  std::string name_;
  VarMap params_;
  sen_component_hooks hooks_ {};
  uint32_t group_ = 0U;
  bool realTimeOnly_ = false;
  sen_duration_ns cycleNs_ = 0;

  KernelRecord* record_ = nullptr;
  sen::kernel::RunApi* runApi_ = nullptr;
  std::thread::id runnerThread_;
  std::atomic<Phase> phase_ {Phase::configured};
  std::atomic<bool> heldByOwner_ {true};
  std::atomic<bool> reportedUp_ {false};
  std::atomic<bool> failed_ {false};
  mutable std::mutex failureMutex_;  ///< guards failureText_, and the first setting of failed_ with it
  std::string failureText_;
  HeldHandles heldHandles_;
};

using ComponentRecordPtr = std::shared_ptr<ComponentRecord>;

/// A handle is a pointer to the record it names, cast to the handle's opaque type.
[[nodiscard]] inline ComponentRecord* toComponentRecord(sen_component handle) noexcept
{
  return reinterpret_cast<ComponentRecord*>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

/// A kernel configuration on its way to a kernel, with the components added to it so far. The
/// configuration is taken by value and moved in: a kernel configuration holds a plugin entry whose
/// path is const, so it can be constructed from another and never assigned from one.
class ConfigRecord final
{
  SEN_NOCOPY_NOMOVE(ConfigRecord)

public:
  explicit ConfigRecord(sen::kernel::KernelConfig taken): config(std::move(taken)) {}
  ~ConfigRecord();

public:
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  sen::kernel::KernelConfig config;
  std::vector<ComponentRecordPtr> components;
  sen_kernel_hooks kernelHooks {};
  bool kernelHooksSet = false;
  /// For tests only, set through KernelRecordTestAccess: the kernel's record throws once it took what this holds.
  bool failKernelRecord = false;
  // NOLINTEND(misc-non-private-member-variables-in-classes)
};

[[nodiscard]] inline ConfigRecord* toConfigRecord(sen_config handle) noexcept
{
  return reinterpret_cast<ConfigRecord*>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

[[nodiscard]] inline sen_config toHandle(ConfigRecord* record) noexcept
{
  return reinterpret_cast<sen_config>(record);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

class KernelRecordTestAccess;

/// The one kernel and what this library keeps with it: the components it hosts, the thread it runs on, and what the
/// binding is told about how that thread ended.
class KernelRecord final
{
  SEN_NOCOPY_NOMOVE(KernelRecord)

public:
  explicit KernelRecord(ConfigRecord& taken);
  ~KernelRecord();

public:
  [[nodiscard]] sen_kernel handle() noexcept;

  /// Runs the kernel on this library's own thread and waits until every hosted component is up or
  /// the thread has ended. The text of a start-up failure is left where sen_kernel_start reads it.
  /// When a component came up after Sen recorded a failed start-up, it waits for the thread to end, which says why.
  [[nodiscard]] sen_status start();
  [[nodiscard]] sen_status join(int32_t* exitCodeOut);
  void requestStop(int32_t exitCode);

  /// Asks Sen again for a stop already asked for. Sen drops a stop asked before it marks itself running, and this
  /// library's start can return inside that window, so every waiter and every cycle asks again.
  void pushStopIfRequested();

  /// Counts a component that came up, noting whether Sen had already recorded a failed start-up: Sen records it before
  /// it stops the components already running, so the start then waits for the thread and answers the failure.
  void componentIsUp();
  void enteringStartupHookOnThisThread();

  /// Gives this kernel's registry every type the linked packages recorded and every export, on the first
  /// preload of a hosted component or of the exports' component. A later kernel is a fresh registry and asks again.
  void addLinkedTypesOnce(sen::CustomTypeRegistry& registry);

  [[nodiscard]] bool isStarted() const noexcept { return started_; }

  /// Running means the kernel's own thread has not finished, which a join in flight does not end.
  [[nodiscard]] bool isRunning() const noexcept { return started_ && !threadDone_; }

  /// Why a release would be refused, or nullptr when it may go ahead. A join that is waiting or freeing runs each
  /// component's user_free and its pending calls' completions on its thread, so a release from one of those would free
  /// the record under it.
  [[nodiscard]] const char* releaseRefusal() const noexcept;
  [[nodiscard]] bool isVirtualTime() const noexcept { return virtualTime_; }
  [[nodiscard]] std::vector<ComponentRecordPtr>& components() noexcept { return components_; }

private:
  void runOnLibraryThread();

  /// Records how the kernel's run ended and wakes the start and the join. Called once, by the kernel's thread, or by
  /// the start when that thread could not be created.
  void finish(int32_t exitCode, std::string failure);

  /// Waits until the kernel's thread has finished, repeating a stop already asked for. The lock is held on entry and on
  /// return.
  void waitUntilThreadFinished(std::unique_lock<std::mutex>& lock);
  void waitForLibraryThread();
  void callKernelHook(sen_hook_fn hook);
  void freeKernelHooksUser() noexcept;

private:
  std::vector<ComponentRecordPtr> components_;
  sen_kernel_hooks kernelHooks_ {};
  bool kernelHooksSet_ = false;
  bool virtualTime_ = false;

  std::mutex mutex_;  ///< guards what the start and the join wait on; nothing else is taken while it is held
  std::condition_variable condition_;
  std::size_t componentsUp_ = 0U;
  std::size_t componentsExpected_ = 0U;
  bool cameUpAfterAFailedStartUp_ = false;
  bool threadFinished_ = false;

  std::thread thread_;
  std::atomic<bool> started_ {false};
  /// none while no join is under way and none has finished; joining while a join waits and frees; done once it has
  /// freed everything.
  enum class JoinState : uint8_t
  {
    none,
    joining,
    done
  };
  std::atomic<JoinState> joinState_ {JoinState::none};
  std::atomic<bool> stopAsked_ {false};
  std::atomic<bool> threadStartingFired_ {false};
  std::atomic<bool> threadDone_ {false};
  std::atomic<bool> typesAdded_ {false};
  std::atomic<int32_t> stopExitCode_ {0};
  std::atomic<int32_t> exitCode_ {0};
  bool startFailed_ = false;
  std::string startFailure_;
  /// For tests only, set through KernelRecordTestAccess: the start fails as a failed thread creation would.
  bool failThreadCreation_ = false;

  std::unique_ptr<sen::kernel::Component> exportsComponent_;  ///< given a kernel when classes are exported

  // Last, so it is destroyed first: Sen holds a bare pointer to every component above.
  std::unique_ptr<sen::kernel::Kernel> kernel_;

  friend class KernelRecordTestAccess;
};

//--------------------------------------------------------------------------------------------------------------
// The process-wide state: the one-kernel slot and the records the binding has not released
//--------------------------------------------------------------------------------------------------------------

[[nodiscard]] inline KernelRecord* toRecord(sen_kernel handle) noexcept
{
  return reinterpret_cast<KernelRecord*>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

/// Takes the one-kernel-at-a-time slot, or answers false because another kernel holds it.
[[nodiscard]] bool takeKernelSlot(KernelRecord* record);

/// Frees the slot on every path, so a later take in this process succeeds.
void clearKernelSlot(KernelRecord* record);

/// Remembers a record for as long as the binding holds its handle, which may outlast its owner.
void rememberForBinding(const ComponentRecordPtr& record);

/// Drops the binding's hold. Answers false while the record's owner still holds it.
[[nodiscard]] bool forgetForBinding(ComponentRecord* record);

/// True while this thread is inside a component's run, which the "not a runner" checks read.
[[nodiscard]] bool onARunnerThread() noexcept;
void markRunnerThread(bool inside) noexcept;

/// Marks a pipeline's thread as a runner for a scope and puts back what it found, so a scope inside another leaves the
/// mark set: around a pipeline object's hook, body or callback, where a start, a join or a release would wait on the
/// thread they are called on. A component's run is marked whole, and a join's thread is not a runner, so for
/// anything else the mark does nothing.
class RunnerMark final
{
  SEN_NOCOPY_NOMOVE(RunnerMark)

public:
  explicit RunnerMark(bool onAPipeline) noexcept: outer_(onARunnerThread())
  {
    if (onAPipeline)
    {
      markRunnerThread(true);
    }
  }
  ~RunnerMark() { markRunnerThread(outer_); }

private:
  bool outer_;
};

/// True while this thread is the one this library runs the kernel on. The kernel's start-up and unload hooks
/// are entered there, so an entry that waits for that thread would be waiting for itself.
[[nodiscard]] bool onTheKernelsOwnThread() noexcept;
void markKernelThread(bool inside) noexcept;

}  // namespace sen::c::impl

#endif  // SEN_C_HANDLES_H
