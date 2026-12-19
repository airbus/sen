// === exports.h =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_EXPORTS_H
#define SEN_C_EXPORTS_H

#include "sen/c/sen.h"

// implementation
#include "handles.h"
#include "held_handles.h"
#include "owned.h"

// sen
#include "sen/core/meta/type_registry.h"
#include "sen/kernel/component.h"

// std
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace sen::c::impl
{

/// Where an object a pipeline built is in its life, which the entry check and the makers read.
enum class PipelinePhase : uint8_t
{
  building,       ///< the export's make is running, on the builder's thread
  notRegistered,  ///< built, and not registered with its pipeline, which may never happen
  registered,     ///< from its registered hook until its unregistered hook has returned
  releasing,      ///< the library's release of what it holds, after its unregistered hook
  released,       ///< after the release, or once the object ended without one
};

/// The owner of one object a pipeline built from an export. Its entries run on the thread the export's make runs on
/// while the build is pending, then on the thread its registered hook runs on, which is the pipeline's. It outlives
/// the object, so the detached handle its record leaves still answers the entry check; the next kernel's start frees
/// it.
class PipelineOwner final: public ObjectOwner
{
  SEN_NOCOPY_NOMOVE(PipelineOwner)

public:
  PipelineOwner(): builder_(std::this_thread::get_id()) {}
  ~PipelineOwner() override;

public:  // implements ObjectOwner
  [[nodiscard]] sen_status checkRunnerEntry() const override;
  [[nodiscard]] sen_status checkMaker() const override;
  [[nodiscard]] bool isOnRunnerThread() const noexcept override { return runner_.load() == std::this_thread::get_id(); }
  void forgetKept(ObjectRecord* record) override;
  void retireOffRunner(ObjectRecord* record) override;
  void eraseOwned(OwnedState* state) override;
  [[nodiscard]] OwnerKind kind() const noexcept override { return OwnerKind::pipelineObject; }
  [[nodiscard]] HeldHandles& heldHandles() noexcept override { return heldHandles_; }
  [[nodiscard]] sen::kernel::KernelApi* kernelApi() noexcept override;
  [[nodiscard]] sen::kernel::RunApi* runApi() noexcept override { return run_; }
  [[nodiscard]] KernelRecord* kernelRecord() noexcept override { return record_; }
  [[nodiscard]] std::optional<sen::Duration> cycleTime() const noexcept override
  {
    return run_ != nullptr ? run_->getTargetCycleTime() : std::nullopt;
  }

public:
  /// The build has returned: from here the object is used on its pipeline's thread, once registered.
  void endBuild() noexcept;

  /// The root's registered hook, on the pipeline's thread: answers false for a second one, which is refused.
  [[nodiscard]] bool enterRegistered() noexcept;
  [[nodiscard]] bool isRegistered() const noexcept { return phase_.load() == PipelinePhase::registered; }
  [[nodiscard]] PipelinePhase phase() const noexcept { return phase_.load(); }

  /// The kernel the object is built in, taken at the build so a stop needs no API (sen_host_request_stop).
  void takeRecord(KernelRecord* record) noexcept { record_ = record; }

  /// The APIs Sen passed the root's hooks, kept past them: the RegistrationApi from registered, the RunApi from each
  /// update; both cleared at the release's end and when the kernel's run ends.
  void keepRegistrationApi(sen::kernel::RegistrationApi* api) noexcept { registration_ = api; }
  void keepRunApi(sen::kernel::RunApi* api) noexcept { run_ = api; }
  void dropApis() noexcept
  {
    registration_ = nullptr;
    run_ = nullptr;
  }

  /// Whether a hook or the cycle step has failed, which the cycle step reads after its sweep.
  [[nodiscard]] const std::atomic<bool>& failedFlag() const noexcept { return failed_; }

  /// The root's release, after its unregistered hook: everything the object and its own objects hold, in the order
  /// HeldHandles::release takes, then the APIs it kept.
  void releaseHandles(BindingLink& root, std::exception_ptr& failure) noexcept;

  void hold(std::unique_ptr<OwnedState> state) noexcept;
  [[nodiscard]] OwnedState* state() const noexcept { return state_.get(); }

  /// The object is being destroyed, its link severed: its record becomes a detached handle, freed once the host is
  /// released.
  void objectDestroyed() noexcept;

  /// The kernel's run has returned with the object still alive in Sen: its binding side ends here, as a component's
  /// objects' does at the component's release, and its later destruction reaches no owner. Its record is a detached
  /// handle as above. Returns the object's user_free, which the caller runs once it holds no lock.
  [[nodiscard]] PendingFree release() noexcept;

  [[nodiscard]] bool isGone() const noexcept { return gone_.load(); }

  /// The binding's hold on this host, from its first sen_owned_host to its sen_host_release: the object's record is
  /// freed at the later of that release and the object's end, and the owner once the object has ended and the binding
  /// holds nothing, by the next kernel's sweep.
  void holdForBinding() noexcept { bindingHolds_.store(true); }
  void releaseByBinding() noexcept;
  [[nodiscard]] bool isFreeable() const noexcept { return gone_.load() && !bindingHolds_.load(); }

private:
  /// Under postMutex_: drops the detached record once the binding has released the host as well.
  void dropDetachedOnceReleased() noexcept;

private:
  std::thread::id builder_;
  std::atomic<PipelinePhase> phase_ {PipelinePhase::building};
  std::atomic<std::thread::id> runner_ {std::thread::id()};
  std::atomic<bool> gone_ {false};
  std::atomic<bool> bindingHolds_ {false};
  std::unique_ptr<OwnedState> state_;
  /// The object's own record, set at the build; forgetKept and retireOffRunner treat it apart from the others.
  ObjectRecord* root_ = nullptr;
  ObjectRecord* detachedRecord_ = nullptr;
  bool bindingReleased_ = false;  ///< sen_host_release has run; under postMutex_
  std::mutex postMutex_;          ///< the object's end, the kernel's and the binding's, which may be on other threads
  KernelRecord* record_ = nullptr;
  sen::kernel::RegistrationApi* registration_ = nullptr;
  sen::kernel::RunApi* run_ = nullptr;
  HeldHandles heldHandles_ {"an object a pipeline built", "the calling object left its pipeline"};
  std::atomic<bool> failed_ {false};
};

/// Adds each export's implementation type and the one maker to a kernel's registry, after the linked types; frees the
/// owners of an earlier kernel's objects, all of which have gone. The record is the kernel's, which the owners built
/// from here on take.
void addExportsTo(sen::CustomTypeRegistry& registry, KernelRecord& record);

/// The kernel's record is being freed: no owner reaches it from here, a component's included, so a stop through any
/// host answers STATE.
void forgetKernelRecord(KernelRecord& record) noexcept;

/// Attaches a record's components once its kernel is built, under the export mutex that its release takes to detach
/// them, so a stop a component asks from any thread reaches a whole kernel or none.
void attachComponents(KernelRecord& record);

/// Asks the stop of the component's kernel, if it still has one. Any thread.
void requestStopFor(ComponentRecord& component, int32_t exitCode);

/// Ends the binding's side of every object pipelines built that Sen still holds, once the kernel's run has returned.
void releasePipelineObjects() noexcept;

/// How many classes are exported in this process.
[[nodiscard]] std::size_t exportCount();

/// This library's own component, given to a kernel when classes are exported: its preload gives the registry the linked
/// types and the exports, before any pipeline looks a class up, in a kernel with no hosted component.
[[nodiscard]] std::unique_ptr<sen::kernel::Component> makeExportsComponent(KernelRecord& record);

}  // namespace sen::c::impl

#endif  // SEN_C_EXPORTS_H
