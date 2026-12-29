// === configuration_numbers_test.cpp ==================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// kernel
#include "sen/kernel/bootloader.h"
#include "sen/kernel/test_kernel.h"

// sen
#include "sen/core/base/numbers.h"

// spdlog
#include <spdlog/common.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/ringbuffer_sink.h>
#include <spdlog/spdlog.h>

// gtest
#include <gtest/gtest.h>

// std
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

/// @test
/// A whole number written with a plus sign or past int64 is read by its value.
TEST(ConfigurationNumbers, aWholeNumberIsReadByItsValue)
{
  const auto config = sen::kernel::getConfigAsVarFromYaml(
    "plus: +5\npastInt64: 18446744073709551615\npastUInt64: 18446744073709551616\n", std::filesystem::path {});

  ASSERT_TRUE(config.at("plus").holds<int64_t>());
  EXPECT_EQ(config.at("plus").get<int64_t>(), 5);
  ASSERT_TRUE(config.at("pastInt64").holds<uint64_t>());
  EXPECT_EQ(config.at("pastInt64").get<uint64_t>(), std::numeric_limits<uint64_t>::max());
  ASSERT_TRUE(config.at("pastUInt64").holds<float64_t>());
  EXPECT_EQ(config.at("pastUInt64").get<float64_t>(), std::ldexp(1.0, 64));
}

/// @test
/// A fraction given to a whole-number property is warned of by the property's name, and the object is still made.
TEST(ConfigurationNumbers, aFractionInAWholeNumberPropertyIsWarnedOf)
{
  const auto ring = std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(16);
  const auto previous = spdlog::default_logger();
  const auto capture = std::make_shared<spdlog::logger>("configuration_numbers_capture", ring);
  capture->set_level(spdlog::level::warn);
  spdlog::set_default_logger(capture);

  EXPECT_NO_THROW(
    std::ignore = sen::kernel::TestKernel::fromYamlString(
      "build:\n  - name: comp\n    group: 1\n    imports: [my_package]\n    objects:\n"
      "      - name: obj\n        class: my_package.MyClassImpl\n        prop1: text\n        prop5: 2.5\n"));

  spdlog::set_default_logger(previous);
  spdlog::drop("configuration_numbers_capture");

  const std::vector<std::string> logged = ring->last_formatted();
  EXPECT_TRUE(std::any_of(logged.begin(),
                          logged.end(),
                          [](const std::string& line) { return line.find("property 'prop5'") != std::string::npos; }));
}
