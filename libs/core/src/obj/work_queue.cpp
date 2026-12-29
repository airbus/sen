// === work_queue.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/obj/detail/work_queue.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/move_only_function.h"

// Moody Camel's concurrent queue
#include "moodycamel/blockingconcurrentqueue.h"

// std
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace sen::impl
{

//------------------------------------------------------------------------------------------------//
// helpers
//------------------------------------------------------------------------------------------------//

namespace
{

constexpr std::size_t defaultBulkBufferSize = 10U;

}

using BlockingQueue = moodycamel::BlockingConcurrentQueue<Call>;

//------------------------------------------------------------------------------------------------//
// WorkQueueImpl
//------------------------------------------------------------------------------------------------//

class WorkQueueImpl final
{
  SEN_NOCOPY_NOMOVE(WorkQueueImpl)

public:
  WorkQueueImpl(std::size_t maxSize, bool dropOldest, bool preallocate)
    : queue_(preallocate ? 6U * BlockingQueue::BLOCK_SIZE : 0U), maxSize_(maxSize), dropOld_(dropOldest)
  {
  }

  ~WorkQueueImpl() = default;

public:
  SEN_ALWAYS_INLINE void enable() noexcept  // NOSONAR
  {
    enabled_.store(true);
  }

  SEN_ALWAYS_INLINE void disable() noexcept  // NOSONAR
  {
    enabled_.store(false);
  }

  SEN_ALWAYS_INLINE void push(Call&& call, bool force)  // NOSONAR
  {
    if (!enabled_)
    {
      return;
    }

    if (maxSize_ == 0 || force)
    {
      queue_.enqueue(std::move(call));
      return;
    }

    auto currentSize = queue_.size_approx();
    if (currentSize < maxSize_)
    {
      queue_.enqueue(std::move(call));
      return;
    }

    onDropped_(call);

    if (dropOld_)
    {
      Call discardedCall;
      queue_.try_dequeue(discardedCall);
      queue_.enqueue(std::move(call));
      return;
    }
  }

  void setOnDropped(sen::std_util::move_only_function<void(const Call&)>&& callback)
  {
    onDropped_ = std::move(callback);
  }

  SEN_ALWAYS_INLINE bool executeAll()  // NOSONAR
  {
    // A call may drain this queue again, and a nested drain resizing the member would destroy
    // the elements this loop has not reached.
    auto buffer = std::move(callBuffer_);
    buffer.resize(std::max<std::size_t>(queue_.size_approx(), defaultBulkBufferSize));

    auto drained = false;

    if (auto callCount = queue_.try_dequeue_bulk(buffer.begin(), buffer.size()); callCount != 0U)
    {
      std::size_t i = 0;
      for (auto& call: buffer)
      {
        call();
        call = Call();
        ++i;

        if (i >= callCount)
        {
          break;
        }
      }
      drained = true;
    }

    buffer.clear();
    callBuffer_ = std::move(buffer);

    return drained;
  }

  SEN_ALWAYS_INLINE void clear()  // NOSONAR
  {
    // Assigning a fresh queue is a swap, so the temporary frees blocks a push on another thread
    // may still be writing into. Bounded, or a live producer never lets the drain end.
    Call discarded;
    for (auto remaining = queue_.size_approx(); remaining != 0U && queue_.try_dequeue(discarded); --remaining)
    {
    }

    callBuffer_.clear();
  }

  SEN_ALWAYS_INLINE void waitExecuteOne()  // NOSONAR
  {
    Call call;
    queue_.wait_dequeue(call);
    call();
  }

  SEN_ALWAYS_INLINE void waitExecuteAll(const Duration& timeout)  // NOSONAR
  {
    std::array<Call, defaultBulkBufferSize> calls;
    auto callCount = queue_.wait_dequeue_bulk_timed(calls.begin(), calls.size(), timeout.toChrono());

    if (callCount > 0U)
    {
      std::size_t i = 0;
      for (auto& call: calls)
      {
        call();
        call = Call();
        ++i;

        if (i >= callCount)
        {
          break;
        }
      }
    }
  }

  [[nodiscard]] std::size_t getCurrentSize() const noexcept { return queue_.size_approx(); }

private:
  BlockingQueue queue_;
  std::atomic_bool enabled_ {false};
  std::vector<Call> callBuffer_;
  std::size_t maxSize_;
  bool dropOld_ = true;
  sen::std_util::move_only_function<void(const Call&)> onDropped_ = [](const Call& /*call*/) {};
};

//------------------------------------------------------------------------------------------------//
// WorkQueue
//------------------------------------------------------------------------------------------------//

WorkQueue::WorkQueue(std::size_t maxSize, bool dropOldest, bool preallocate)
  : pimpl_(std::make_shared<WorkQueueImpl>(maxSize, dropOldest, preallocate))
{
}

WorkQueue::~WorkQueue() = default;

void WorkQueue::enable() { pimpl_->enable(); }

void WorkQueue::disable() { pimpl_->disable(); }

void WorkQueue::clear() { pimpl_->clear(); }

void WorkQueue::push(Call&& call, bool force) { pimpl_->push(std::move(call), force); }

bool WorkQueue::executeAll()
{
  // The work can delete the object this queue is a member of, so the storage outlives the drain.
  const auto impl = pimpl_;
  return impl->executeAll();
}

void WorkQueue::waitExecuteOne()
{
  const auto impl = pimpl_;
  impl->waitExecuteOne();
}

void WorkQueue::waitExecuteAll(const Duration& timeout)
{
  const auto impl = pimpl_;
  impl->waitExecuteAll(timeout);
}

void WorkQueue::setOnDropped(sen::std_util::move_only_function<void(const Call&)>&& callback)
{
  pimpl_->setOnDropped(std::move(callback));
}

std::size_t WorkQueue::getCurrentSize() const noexcept { return pimpl_->getCurrentSize(); }

}  // namespace sen::impl
