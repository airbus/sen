// === log_lines.h =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_COMPONENTS_ETHER_TEST_LOG_LINES_H
#define SEN_COMPONENTS_ETHER_TEST_LOG_LINES_H

// component
#include "util.h"

// sen
#include "sen/core/base/compiler_macros.h"

// spdlog
#include <spdlog/common.h>
#include <spdlog/details/log_msg.h>
#include <spdlog/sinks/callback_sink.h>
#include <spdlog/sinks/sink.h>

// std
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace sen::components::ether
{

/// Keeps the lines that the component logs, from the level info on. No other thread may log when this begins or ends.
class LogLines
{
public:
  SEN_NOCOPY_NOMOVE(LogLines)

public:
  LogLines()
    : sink_(std::make_shared<spdlog::sinks::callback_sink_mt>(
        [this](const spdlog::details::log_msg& message)
        {
          {
            const std::scoped_lock lock(mutex_);
            lines_.emplace_back(message.payload.data(), message.payload.size());
          }
          hasNewLine_.notify_all();
        }))
  {
    getLogger()->set_level(spdlog::level::info);
    getLogger()->sinks().push_back(sink_);
  }

  ~LogLines()
  {
    auto& sinks = getLogger()->sinks();
    sinks.erase(std::remove(sinks.begin(), sinks.end(), sink_), sinks.end());
    getLogger()->set_level(level_);
  }

  /// How many of them have this in them.
  [[nodiscard]] std::size_t count(const std::string& text) const
  {
    const std::scoped_lock lock(mutex_);
    return countLines(text);
  }

  /// Waits until one of them has this in it.
  [[nodiscard]] bool waitFor(const std::string& text) const
  {
    std::unique_lock lock(mutex_);
    return hasNewLine_.wait_for(lock, std::chrono::seconds(30), [&]() { return countLines(text) != 0U; });
  }

private:
  [[nodiscard]] std::size_t countLines(const std::string& text) const
  {
    return static_cast<std::size_t>(std::count_if(
      lines_.begin(), lines_.end(), [&](const std::string& line) { return line.find(text) != std::string::npos; }));
  }

private:
  mutable std::mutex mutex_;
  mutable std::condition_variable hasNewLine_;
  std::vector<std::string> lines_;
  std::shared_ptr<spdlog::sinks::sink> sink_;
  spdlog::level::level_enum level_ = getLogger()->level();  // a kernel of an earlier test can have changed it
};

}  // namespace sen::components::ether

#endif  // SEN_COMPONENTS_ETHER_TEST_LOG_LINES_H
