// === calls.h =========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_CALLS_H
#define SEN_C_CALLS_H

#include "sen/c/sen.h"

// implementation
#include "handles.h"
#include "intrusive_list.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/obj/callback.h"

// std
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sen::c::impl
{

/// A completion as the binding will see it: kept on the entry when it cannot be delivered where it arrived.
struct Completion
{
  sen_call_outcome outcome = SEN_CALL_UNKNOWN;
  std::vector<uint8_t> result;
  std::string message;
};

/// When a call's deadline passes: an instant on the owner's clock, or, for a deadline given before the owner had a
/// clock (an object a pipeline built, before its first update), a timeout the first sweep starts.
struct CallExpiry
{
  std::optional<sen::TimeStamp> at;
  std::optional<sen::Duration> fromFirstSweep;
};

/// What a call handle names: one entry of its owner's pending table. Two owners, the caller and the
/// completion, each dropped once; the record goes with the last. The table is the runner's; the delivery state and
/// the count are atomic so the two any-thread entries can touch them.
class CallRecord final: public IntrusiveListNode<CallRecord>
{
  SEN_NOCOPY_NOMOVE(CallRecord)

public:
  CallRecord(ObjectOwner& owner, sen_call_done_fn onDone, void* user, sen_free_fn userFree) noexcept
    : owner_(&owner), onDone_(onDone), user_(user), userFree_(userFree)
  {
  }
  ~CallRecord() = default;

public:
  [[nodiscard]] sen_call handle() noexcept
  {
    return reinterpret_cast<sen_call>(this);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
  }

  [[nodiscard]] ObjectOwner& owner() const noexcept { return *owner_; }
  [[nodiscard]] bool isPending() const noexcept { return pending_; }
  [[nodiscard]] bool isWithheld() const noexcept { return delivery_.load() == Delivery::withheld; }

  /// Withholds the completion; one already withheld or delivered stays as it is. Answers false only while on_done
  /// runs.
  [[nodiscard]] bool withhold() noexcept
  {
    Delivery expected = Delivery::open;
    return delivery_.compare_exchange_strong(expected, Delivery::withheld) || expected != Delivery::delivering;
  }

  /// Whether the entry has expired at this instant of the component's clock.
  [[nodiscard]] bool expiredAt(const sen::TimeStamp& now) const noexcept
  {
    return expiry_.has_value() && now >= *expiry_;
  }
  void setExpiry(const CallExpiry& expiry) noexcept
  {
    expiry_ = expiry.at;
    timeout_ = expiry.fromFirstSweep;
  }

  /// A timeout given before the owner had a clock starts at the first sweep that sees it.
  void startTimeoutAt(const sen::TimeStamp& now) noexcept
  {
    if (timeout_.has_value())
    {
      expiry_ = now + *timeout_;
      timeout_.reset();
    }
  }

  /// This library's handle on the callback it moved into Sen: the sliced base, sharing Sen's callback data.
  void keepHandle(const sen::impl::CallbackBase& handle) { handle_.emplace(handle); }
  void invalidateHandle()
  {
    if (handle_.has_value())
    {
      handle_->lock().invalidate();
    }
  }

  /// While sen_object_call is on the stack for this entry, a completion is recorded for the sweep.
  void enterCall() noexcept { insideCall_ = true; }
  void leaveCall() noexcept { insideCall_ = false; }
  [[nodiscard]] bool isInsideCall() const noexcept { return insideCall_; }

  /// A completion that arrived where it could not be delivered, for the sweep.
  void record(Completion completion) { recorded_ = std::move(completion); }
  [[nodiscard]] bool hasRecorded() const noexcept { return recorded_.has_value(); }

  /// Delivers on_done once, on the runner, unless the completion was withheld, and retires the entry: runs user_free
  /// and drops the completion's owner. The record may be gone when this returns.
  void complete(const Completion& completion);

  /// Retires the entry without delivering: user_free runs, the completion's owner is dropped.
  void retire();

  /// Gives the user back to the binding, for a failing entry (see sen_free_fn in sen.h).
  void disownUser() noexcept;

  /// Delivers what was recorded, if anything; answers whether it did.
  bool deliverRecorded();

  /// The caller's owner. Answers false when it was already dropped.
  [[nodiscard]] bool releaseByCaller();

private:
  /// Drops one owner and answers whether it was still held; the record goes with the last. A completed call the
  /// caller still holds is a detached handle from that drop until the caller's.
  bool dropOwner(uint8_t owner);

private:
  static constexpr uint8_t callerOwns = 1U;
  static constexpr uint8_t completionOwns = 2U;

  /// Open until on_done starts or a withhold comes first; delivering while on_done runs, delivered after it.
  enum class Delivery : uint8_t
  {
    open,
    withheld,
    delivering,
    delivered
  };

  ObjectOwner* owner_;
  sen_call_done_fn onDone_;
  void* user_;
  sen_free_fn userFree_;
  std::optional<sen::TimeStamp> expiry_;
  std::optional<sen::Duration> timeout_;
  std::optional<sen::impl::CallbackBase> handle_;
  std::optional<Completion> recorded_;
  std::atomic<uint8_t> owners_ {callerOwns | completionOwns};
  std::atomic<Delivery> delivery_ {Delivery::open};
  bool pending_ = true;
  bool insideCall_ = false;
};

[[nodiscard]] inline CallRecord* toCallRecord(sen_call handle) noexcept
{
  return reinterpret_cast<CallRecord*>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

/// The outcome and message a Sen error carries: a typed call error by its reason, anything else as otherwise,
/// which is the body's failure on a call and the owner's refusal on a request.
[[nodiscard]] Completion completionOf(const std::exception_ptr& error, sen_call_outcome otherwise);

}  // namespace sen::c::impl

#endif  // SEN_C_CALLS_H
