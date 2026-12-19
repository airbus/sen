// === held_handles.h ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_HELD_HANDLES_H
#define SEN_C_HELD_HANDLES_H

// implementation
#include "intrusive_list.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/timestamp.h"

// std
#include <atomic>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sen
{
class ObjectSource;
}  // namespace sen

namespace sen::c::impl
{

class CallRecord;
class ObjectRecord;
struct OwnedState;
class RegistrationRecord;
class SourceRecord;
class SubscriptionRecord;

/// Everything the binding made through one owner: its calls, registrations, kept records, owned objects, stores and
/// sources. Only the kept and retired records are reached from other threads.
class HeldHandles final
{
  SEN_NOCOPY_NOMOVE(HeldHandles)

public:
  /// The label names the owner in the release's logs; callerStopped is the message a call pending at the release
  /// completes with.
  HeldHandles(std::string label, std::string callerStopped);
  ~HeldHandles();

public:
  /// The cycle step: the owner's work in each cycle, between the drain and the commit, before the cycle hook. The
  /// failure is read where the refusals are given, after the sweep, whose completions can report one.
  void cycleStep(sen::TimeStamp now, const std::atomic<bool>& ownerFailed);

  /// Releases everything held. Safe to call again, and on another thread when nothing was made.
  void release() noexcept
  {
    releaseLive(nullptr);
    releaseRest();
  }

  /// The release in two halves, for an owner with a step between them. The first ends the calls and registrations and
  /// removes the owned objects: given firstFailure, one at a time, the first failure kept there and the rest still
  /// removed; given none, each source's in one call, a failure logged, as at a component's stop. The second releases
  /// the stores, the sources and the kept records.
  void releaseLive(std::exception_ptr* firstFailure) noexcept;
  void releaseRest() noexcept;

  /// True from the start of the release: an object made or published after that would never be released.
  [[nodiscard]] bool isReleasing() const noexcept { return releasing_; }

  /// The pending table, in the order the calls were made: the runner inserts, completes and sweeps; the entries'
  /// flags are any-thread's. A completion takes its entry out in constant time.
  void addPendingCall(CallRecord* entry);
  void removePendingCall(CallRecord* entry);

  /// The registrations held, which the list owns; the runner adds and removes, the release ends the rest.
  RegistrationRecord& addRegistration(std::unique_ptr<RegistrationRecord> record);
  void removeRegistration(RegistrationRecord* record);

  /// Object records the binding keeps a reference on, so the release can detach them, and records whose last owner
  /// let go off the runner, freed on the runner at the next cycle step. A record never kept is forgotten with no lock.
  void rememberKept(ObjectRecord* record);
  void forgetKept(ObjectRecord* record);
  void retireOffRunner(ObjectRecord* record);

  /// The owned objects made through the owner, which the list owns. The release removes the published ones from their
  /// sources, ends every binding side and leaves the handles the binding still holds detached.
  OwnedState& addOwned(std::unique_ptr<OwnedState> state);
  void eraseOwned(OwnedState* state);

  /// Sen's refusal of an owned object's add, given to the binding after the add returned and before the next cycle
  /// hook; dropped with its object and at the stop. Nothing is published or removed while one is being given.
  void queueRefusal(OwnedState* state, int32_t reason, std::string detail);
  [[nodiscard]] bool isGivingRefusals() const noexcept { return givingRefusals_; }

  /// Where an owned object is published, or null: every change of OwnedState::source goes through here, so the names
  /// published on each of Sen's sources are known without a walk of the owned objects.
  void setSource(OwnedState& state, SourceRecord* source);
  [[nodiscard]] bool publishesOn(const SourceRecord* source) const noexcept;
  [[nodiscard]] bool publishesName(const SourceRecord* source, const std::string& name) const;

  /// The sources and subscriptions held; both die with the release and their records with the owner,
  /// so a handle used late answers DETACHED and never reaches freed memory. A released subscription leaves the list
  /// the cycle step walks.
  SourceRecord& addSource(std::unique_ptr<SourceRecord> record);
  SubscriptionRecord& addSubscription(std::unique_ptr<SubscriptionRecord> record);
  void releaseSubscription(SubscriptionRecord& record);

  /// Every byte the stores hold, for the counts.
  [[nodiscard]] uint64_t mappedBytes() const noexcept;

private:
  void sweepCalls(sen::TimeStamp now);
  void freeRetired();
  void advanceStores();
  void giveRefusals();
  void releaseCalls() noexcept;
  void releaseRegistrations() noexcept;
  void releaseOwned(std::exception_ptr* firstFailure) noexcept;
  void releaseStores() noexcept;
  void detachKept() noexcept;

private:
  std::string label_;
  std::string callerStopped_;
  bool releasing_ = false;
  bool givingRefusals_ = false;
  std::vector<std::unique_ptr<SourceRecord>> sources_;
  std::vector<std::unique_ptr<SubscriptionRecord>> subscriptions_;
  IntrusiveList<SubscriptionRecord> liveSubscriptions_;
  IntrusiveList<CallRecord> pending_;
  IntrusiveList<RegistrationRecord> registrations_;
  std::mutex keptMutex_;
  std::unordered_set<ObjectRecord*> kept_;
  std::vector<ObjectRecord*> retired_;
  IntrusiveList<OwnedState> owned_;
  std::unordered_map<const sen::ObjectSource*, std::unordered_set<std::string>> publishedNames_;
  struct Refusal
  {
    OwnedState* state;  ///< null once its object has gone
    int32_t reason;
    std::string detail;
  };
  std::vector<Refusal> refusals_;
};

}  // namespace sen::c::impl

#endif  // SEN_C_HELD_HANDLES_H
