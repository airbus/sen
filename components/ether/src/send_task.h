// === send_task.h =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_COMPONENTS_ETHER_SRC_SEND_TASK_H
#define SEN_COMPONENTS_ETHER_SRC_SEND_TASK_H

// asio
#include <asio/io_context.hpp>
#include <asio/post.hpp>

// std
#include <atomic>
#include <utility>

namespace sen::components::ether
{

/// Keeps at most one send task of a queue waiting. Thread safe.
class SendTask
{
public:
  /// Posts `task`, unless one is already waiting. This object must outlive the task.
  template <typename Task>
  void post(asio::io_context& io, Task&& task)
  {
    // release: the waiting task sees what was pushed before this call
    if (!waiting_.exchange(true, std::memory_order_release))
    {
      try
      {
        asio::post(io,
                   [this, task = std::forward<Task>(task)]() mutable
                   {
                     // clear before sending, so the next push posts again; must read the flag, not only write it
                     waiting_.exchange(false, std::memory_order_acquire);
                     task();
                   });
      }
      catch (...)
      {
        // nothing was posted: let the next push try again
        waiting_.exchange(false, std::memory_order_relaxed);
        throw;
      }
    }
  }

private:
  std::atomic<bool> waiting_ {false};
};

}  // namespace sen::components::ether

#endif  // SEN_COMPONENTS_ETHER_SRC_SEND_TASK_H
