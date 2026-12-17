// === log.cpp =========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// implementation
#include "last_error.h"

// sen
#include "sen/kernel/component_api.h"

// spdlog
#include <spdlog/common.h>
#include <spdlog/logger.h>  // IWYU pragma: keep

// std
#include <cstdint>
#include <string>

namespace
{

using sen::c::impl::fail;
using sen::c::impl::guard;

/// Sen's levels onto the logging library's, the mapping the logmaster component makes. An argument outside the enum
/// is refused, so no line is logged at a level the caller did not name. The logging library writes a line logged at off
/// and answers yes to should_log for it, so both entries handle off themselves.
[[nodiscard]] bool mapLevel(int32_t level, spdlog::level::level_enum* out)
{
  switch (level)
  {
    case SEN_LOG_WARN:
      *out = spdlog::level::warn;
      return true;
    case SEN_LOG_ERROR:
      *out = spdlog::level::err;
      return true;
    case SEN_LOG_CRITICAL:
      *out = spdlog::level::critical;
      return true;
    case SEN_LOG_TRACE:
      *out = spdlog::level::trace;
      return true;
    case SEN_LOG_DEBUG:
      *out = spdlog::level::debug;
      return true;
    case SEN_LOG_INFO:
      *out = spdlog::level::info;
      return true;
    case SEN_LOG_OFF:
      *out = spdlog::level::off;
      return true;
    default:
      return false;
  }
}

}  // namespace

extern "C"
{

sen_status sen_log(int32_t level, const char* logger, const char* message)
{
  return guard(
    [&]() -> sen_status
    {
      if (logger == nullptr || message == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "logger and message are required");
      }

      spdlog::level::level_enum mapped = spdlog::level::off;
      if (!mapLevel(level, &mapped))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "level is not one of Sen's log levels");
      }

      if (mapped != spdlog::level::off)
      {
        sen::kernel::KernelApi::getOrCreateLogger(std::string(logger))->log(mapped, message);
      }
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_log_enabled(int32_t level, const char* logger, sen_bool* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (logger == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "logger and the out parameter are required");
      }

      spdlog::level::level_enum mapped = spdlog::level::off;
      if (!mapLevel(level, &mapped))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "level is not one of Sen's log levels");
      }

      const bool writes = mapped != spdlog::level::off &&
                          sen::kernel::KernelApi::getOrCreateLogger(std::string(logger))->should_log(mapped);
      *out = writes ? 1U : 0U;
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
