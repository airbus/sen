// === log_test.cpp ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The logging entries: Sen's own levels, a logger named by the caller, and nothing of the logging
// library on either side of the boundary. Neither entry takes a handle, so neither needs a kernel.

#include "sen/c/sen.h"

// test support
#include "test_support.h"

// google test
#include <gtest/gtest.h>

// sen
#include "sen/kernel/component_api.h"

// spdlog
#include <spdlog/common.h>
#include <spdlog/spdlog.h>  // IWYU pragma: keep

// std
#include <memory>
#include <string>
#include <thread>

using sen_c_fixture::CapturedLogger;

/// @test
/// Verifies a line written at a level the logger passes reaches it with its text unchanged, and that a
/// line below the logger's level does not.
TEST(SenCLog, ALineReachesItsLoggerAndOneBelowTheLevelDoesNot)
{
  CapturedLogger logger("sen_c_log_test_reaches", spdlog::level::info);

  EXPECT_EQ(sen_log(SEN_LOG_INFO, logger.name(), "the message as given"), SEN_OK) << sen_last_error();
  EXPECT_NE(logger.text().find("the message as given"), std::string::npos);

  const std::string afterInfo = logger.text();
  EXPECT_EQ(sen_log(SEN_LOG_DEBUG, logger.name(), "below the level"), SEN_OK) << sen_last_error();
  EXPECT_EQ(logger.text(), afterInfo) << "a line below the logger's level is dropped, not written";
}

/// @test
/// Verifies the enabled query answers what the logger would do, both ways, so a caller can
/// skip building a message that would be dropped.
TEST(SenCLog, TheEnabledQueryFollowsTheLoggersLevel)
{
  CapturedLogger logger("sen_c_log_test_enabled", spdlog::level::info);

  sen_bool enabled = 9U;
  EXPECT_EQ(sen_log_enabled(SEN_LOG_INFO, logger.name(), &enabled), SEN_OK) << sen_last_error();
  EXPECT_EQ(enabled, 1U) << "info is at the logger's level";

  enabled = 9U;
  EXPECT_EQ(sen_log_enabled(SEN_LOG_DEBUG, logger.name(), &enabled), SEN_OK) << sen_last_error();
  EXPECT_EQ(enabled, 0U) << "debug is below it";

  // Moving the logger's level moves the answer.
  logger.setLevel(spdlog::level::debug);
  enabled = 9U;
  EXPECT_EQ(sen_log_enabled(SEN_LOG_DEBUG, logger.name(), &enabled), SEN_OK) << sen_last_error();
  EXPECT_EQ(enabled, 1U) << "the query reads the logger, not a constant";
}

/// @test
/// Verifies a level outside Sen's enum is refused by both entries, and that a refused call writes
/// nothing.
TEST(SenCLog, ALevelOutsideSensEnumIsRefused)
{
  CapturedLogger logger("sen_c_log_test_refused", spdlog::level::info);

  EXPECT_EQ(sen_log(7, logger.name(), "never written"), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_log(-1, logger.name(), "never written"), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(logger.text().find("never written"), std::string::npos);
  EXPECT_STRNE(sen_last_error(), "");

  sen_bool enabled = 9U;
  EXPECT_EQ(sen_log_enabled(7, logger.name(), &enabled), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(enabled, 9U) << "a refused query writes nothing";
}

/// @test
/// Verifies the off level, which is inside Sen's enum, is taken and writes nothing to a logger that writes info, and
/// that the enabled query answers no for it. The logging library would write the line and answer yes for it.
TEST(SenCLog, TheOffLevelWritesNothingAndIsNeverEnabled)
{
  CapturedLogger logger("sen_c_log_test_off", spdlog::level::info);

  EXPECT_EQ(sen_log(SEN_LOG_OFF, logger.name(), "never written at off"), SEN_OK) << sen_last_error();
  EXPECT_EQ(logger.text().find("never written at off"), std::string::npos);

  sen_bool enabled = 9U;
  EXPECT_EQ(sen_log_enabled(SEN_LOG_OFF, logger.name(), &enabled), SEN_OK) << sen_last_error();
  EXPECT_EQ(enabled, 0U);
}

/// @test
/// Verifies a missing logger name, message or out parameter is refused at the boundary.
TEST(SenCLog, TheArgumentsAreRequired)
{
  sen_bool enabled = 0U;
  EXPECT_EQ(sen_log(SEN_LOG_INFO, nullptr, "message"), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_log(SEN_LOG_INFO, "sen_c_log_test_args", nullptr), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_log_enabled(SEN_LOG_INFO, nullptr, &enabled), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_log_enabled(SEN_LOG_INFO, "sen_c_log_test_args", nullptr), SEN_E_INVALID_ARGUMENT);
}

/// @test
/// Verifies an unused name is accepted and keeps answering the same logger. That it did not exist
/// beforehand cannot be shown from here: the only path to Sen's registry is the call that creates it.
TEST(SenCLog, AnUnusedNameIsAcceptedAndKeepsAnsweringTheSameLogger)
{
  EXPECT_EQ(sen_log(SEN_LOG_WARN, "sen_c_log_test_fresh", "first line"), SEN_OK) << sen_last_error();
  const std::shared_ptr<spdlog::logger> after = sen::kernel::KernelApi::getOrCreateLogger("sen_c_log_test_fresh");
  ASSERT_NE(after, nullptr);
  EXPECT_EQ(sen_log(SEN_LOG_WARN, "sen_c_log_test_fresh", "second line"), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen::kernel::KernelApi::getOrCreateLogger("sen_c_log_test_fresh"), after)
    << "the same name must answer the same logger, not a fresh one per call";
}

/// @test
/// Verifies both entries answer from a thread that is no component's runner: they take no handle, so a
/// component can log while it is still loading, and so can the application.
TEST(SenCLog, BothEntriesAnswerFromAnyThread)
{
  CapturedLogger logger("sen_c_log_test_thread", spdlog::level::info);

  sen_status wrote = SEN_E_INTERNAL;
  sen_status asked = SEN_E_INTERNAL;
  sen_bool enabled = 9U;
  std::thread other(
    [&]
    {
      wrote = sen_log(SEN_LOG_INFO, logger.name(), "from another thread");
      asked = sen_log_enabled(SEN_LOG_INFO, logger.name(), &enabled);
    });
  other.join();

  EXPECT_EQ(wrote, SEN_OK);
  EXPECT_EQ(asked, SEN_OK);
  EXPECT_EQ(enabled, 1U);
  EXPECT_NE(logger.text().find("from another thread"), std::string::npos);
}
