// === config_test.cpp =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// A kernel's configuration: read from YAML, the C library's components added to it, and its kernel hooks.

#include "sen/c/sen.h"

// test support
#include "script_fixture.h"
#include "test_support.h"

// sen
#include "sen/kernel/bootloader.h"

// google test
#include <gtest/gtest.h>

// spdlog
#include <spdlog/common.h>

// std
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <string>
#include <tuple>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

class SenCConfig: public ScriptFixture
{
};

//--------------------------------------------------------------------------------------------------------------
// The configuration
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies an empty YAML document is a valid, empty configuration: the one a program that builds its whole
/// kernel in memory hands in.
TEST_F(SenCConfig, AnEmptyYamlStringIsAConfiguration)
{
  sen_config config = nullptr;
  EXPECT_EQ(sen_config_take_from_yaml_string("", &config), SEN_OK);
  ASSERT_NE(config, nullptr);
  EXPECT_EQ(sen_config_release(config), SEN_OK);
}

/// @test
/// Verifies a YAML file that is not there is answered with SEN_E_INTERNAL and Sen's own message, which names the file:
/// the caller's only view of the loader's complaint.
TEST_F(SenCConfig, AMissingYamlFileIsInternalWithSensMessage)
{
  sen_config config = nullptr;
  EXPECT_EQ(sen_config_take_from_yaml_file("/nowhere/at/all/sen.yaml", &config), SEN_E_INTERNAL);
  EXPECT_EQ(config, nullptr);
  const std::string message = sen_last_error();
  EXPECT_NE(message.find("error opening file"), std::string::npos) << message;
  EXPECT_NE(message.find("/nowhere/at/all/sen.yaml"), std::string::npos) << message;
}

/// @test
/// Verifies group 0 is refused, and that the refusal is about the group: the same descriptor at
/// group 2 is accepted. The kernel brings groups up from 1 and never reaches 0.
TEST_F(SenCConfig, GroupZeroIsRefusedAndGroupTwoIsNot)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  const sen_component_hooks hooks = hooksFor(script);

  sen_component_desc desc = descriptorFor("in_group_zero");
  desc.group = 0U;
  sen_component component = nullptr;
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_E_REFUSED);
  EXPECT_EQ(component, nullptr);

  desc.group = 2U;
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_OK) << sen_last_error();
  components_.push_back(component);
}

/// @test
/// Verifies an empty name is refused, and that a named component is accepted, so the refusal is
/// about the name. A component with no name is one the kernel and its peers cannot speak about.
TEST_F(SenCConfig, AnEmptyNameIsRefusedAndANameIsNot)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  const sen_component_hooks hooks = hooksFor(script);

  sen_component_desc desc = descriptorFor("");
  sen_component component = nullptr;
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_E_REFUSED);

  desc.name = nullptr;
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_E_REFUSED);

  desc.name = "named";
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_OK) << sen_last_error();
  components_.push_back(component);
}

/// @test
/// Verifies a component is refused a period below zero, and accepted with a positive one and with none, zero being
/// how a descriptor names none.
TEST_F(SenCConfig, AComponentIsRefusedANegativePeriod)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  const sen_component_hooks hooks = hooksFor(script);

  sen_component_desc desc = descriptorFor("below_zero", -1);
  sen_component component = nullptr;
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(component, nullptr);

  desc.cycle_ns = oneMillisecond;
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_OK) << sen_last_error();
  components_.push_back(component);

  std::ignore = add(descriptorFor("no_period", 0), hooksFor(newScript()));
}

/// @test
/// Verifies a component that names no period turns at the period Sen's loader gives a build entry
/// without freqHz, read here from Sen's own parse, and logs a line that carries the words of the loader's own
/// and its name, while a component that names a period logs nothing.
TEST_F(SenCConfig, AComponentThatNamesNoPeriodRunsAtSensDefaultRateAndSaysSoAsSenDoes)
{
  Script& script = newScript();
  Script& paced = newScript();
  std::ignore = takeConfig();

  std::string sensLine;
  std::string ownLine;
  std::string pacedLine;
  int64_t sensPeriod = 0;
  {
    const CapturedLogger log("", spdlog::level::warn);
    const auto sens =
      sen::kernel::Bootloader::fromYamlString("build:\n  - name: unpaced\n    imports: []\n    objects: []\n", false);
    ASSERT_EQ(sens->getConfig().getPipelinesToLoad().size(), 1U);
    sensPeriod = sens->getConfig().getPipelinesToLoad().front().period.getNanoseconds();
    sensLine = log.text();

    std::ignore = add(descriptorFor("no_period", 0), hooksFor(script));
    ownLine = log.text().substr(sensLine.size());

    std::ignore = add(descriptorFor("with_period", oneMillisecond), hooksFor(paced));
    pacedLine = log.text().substr(sensLine.size() + ownLine.size());
  }

  const auto from = sensLine.find("component frequency");
  ASSERT_NE(from, std::string::npos) << "Sen's loader warns in other words: " << sensLine;
  const std::string sensWords = sensLine.substr(from, sensLine.find_first_of("\r\n", from) - from);
  EXPECT_NE(ownLine.find(sensWords), std::string::npos) << "ours: " << ownLine << "Sen's: " << sensLine;
  EXPECT_NE(ownLine.find("'no_period'"), std::string::npos) << ownLine;
  EXPECT_EQ(pacedLine, "") << "a component that names its period is not warned about";

  std::ignore = takeKernel();
  ASSERT_EQ(sen_kernel_start(kernel_), SEN_OK) << sen_last_error();
  ASSERT_EQ(script.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);
  ASSERT_EQ(paced.firstCycle.get_future().wait_for(std::chrono::seconds(5) * SEN_TEST_SLOWDOWN),
            std::future_status::ready);

  EXPECT_GT(sensPeriod, 0);
  EXPECT_EQ(script.targetCyclePresent.load(), 1);
  EXPECT_EQ(script.targetCycleSeen.load(), sensPeriod)
    << "the library's default differs from the period Sen gives a build entry without freqHz";
  EXPECT_EQ(paced.targetCycleSeen.load(), oneMillisecond);
}

/// @test
/// Verifies a name already in the configuration is refused and does not replace the component that
/// holds it, and that a second, different name is accepted.
TEST_F(SenCConfig, ARepeatedNameIsRefused)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  const sen_component_hooks hooks = hooksFor(script);
  const sen_component_desc desc = descriptorFor("twice");

  std::ignore = add(desc, hooks);

  sen_component component = nullptr;
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(component, nullptr);

  const sen_component_desc other = descriptorFor("once");
  EXPECT_EQ(sen_config_add_component(config_, &other, &hooks, &component), SEN_OK) << sen_last_error();
  components_.push_back(component);
}

/// @test
/// Verifies a descriptor or a hook table whose size is not the library's struct's is refused, shorter or longer, so
/// a binding that passes another struct is told.
TEST_F(SenCConfig, AStructOfAnotherSizeThanTheLibrarysIsRefused)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  sen_component_hooks hooks = hooksFor(script);
  sen_component_desc desc = descriptorFor("sized");

  desc.size = 8U;
  sen_component component = nullptr;
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_E_INVALID_ARGUMENT);
  desc.size = static_cast<uint32_t>(sizeof(sen_component_desc) + 8U);
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_E_INVALID_ARGUMENT);

  desc.size = static_cast<uint32_t>(sizeof(sen_component_desc));
  hooks.size = 8U;
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_E_INVALID_ARGUMENT);
  hooks.size = static_cast<uint32_t>(sizeof(sen_component_hooks) + 8U);
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_E_INVALID_ARGUMENT);

  hooks.size = static_cast<uint32_t>(sizeof(sen_component_hooks));
  EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_OK) << sen_last_error();
  components_.push_back(component);
}

/// @test
/// Verifies the kernel hooks are set once: a second pair is refused, so one pair answers which thread the
/// runtime attached.
TEST_F(SenCConfig, TheKernelHooksAreSetOnce)
{
  std::ignore = takeConfig();
  sen_kernel_hooks hooks {};
  hooks.size = static_cast<uint32_t>(sizeof(sen_kernel_hooks));

  EXPECT_EQ(sen_config_set_kernel_hooks(config_, &hooks), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_config_set_kernel_hooks(config_, &hooks), SEN_E_STATE);
}

/// @test
/// Verifies a component handle cannot be released while its configuration still owns it, and can be
/// once that configuration is gone. The record is the binding's to free, and only then.
TEST_F(SenCConfig, AComponentIsReleasedAfterItsOwnerAndNotBefore)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  sen_component component = add(descriptorFor("held"), hooksFor(script));

  EXPECT_EQ(sen_component_release(component), SEN_E_STATE);
  EXPECT_EQ(script.frees.load(), 0);

  EXPECT_EQ(sen_config_release(config_), SEN_OK);
  config_ = nullptr;

  EXPECT_EQ(sen_component_release(component), SEN_OK) << sen_last_error();
  EXPECT_EQ(script.frees.load(), 1);
  components_.clear();

  // A second release finds nothing of the binding's left to free, and answers SEN_E_STATE.
  EXPECT_EQ(sen_component_release(component), SEN_E_STATE);
  EXPECT_EQ(script.frees.load(), 1);
}

/// @test
/// Verifies a configuration is read from a YAML file through Sen's own loader: the file entry's success path, where
/// the missing-file test above takes its failure path.
TEST_F(SenCConfig, AYamlFileIsReadThroughSensLoader)
{
  const TempFolder folder;
  const std::filesystem::path path = folder.path() / "sen.yaml";
  {
    std::ofstream file(path);
    file << "kernel:\n  appName: sen_c_tests_from_file\n";
    ASSERT_TRUE(file.good()) << "could not write " << path;
  }

  sen_config config = nullptr;
  EXPECT_EQ(sen_config_take_from_yaml_file(path.string().c_str(), &config), SEN_OK) << sen_last_error();
  ASSERT_NE(config, nullptr);
  EXPECT_STREQ(sen_last_error(), "");
  EXPECT_EQ(sen_config_release(config), SEN_OK);
}

/// @test
/// Verifies the descriptor's strings are copied at the call: the name and the parameters are built in strings that
/// are overwritten as soon as the add returns, and the component still starts under the name it was given, seen in
/// the message its failing load hook carries.
TEST_F(SenCConfig, TheDescriptorsStringsAreCopiedAtTheCall)
{
  Script& script = newScript();
  script.loadAnswer = SEN_E_REFUSED;
  std::ignore = takeConfig();

  std::string name = "copied_at_the_call";
  std::string params = "answer: 42\n";
  sen_component_desc desc = descriptorFor(name.c_str());
  desc.params_yaml = params.c_str();
  std::ignore = add(desc, hooksFor(script));
  name.assign(name.size(), 'x');
  params.assign(params.size(), 'x');
  std::ignore = takeKernel();

  EXPECT_EQ(sen_kernel_start(kernel_), SEN_E_INTERNAL);
  const std::string message = sen_last_error();
  EXPECT_NE(message.find("copied_at_the_call"), std::string::npos) << message;
  EXPECT_EQ(message.find("xxxx"), std::string::npos) << message;
  EXPECT_EQ(sen_kernel_join(kernel_, nullptr), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen_kernel_release(kernel_), SEN_OK) << sen_last_error();
  kernel_ = nullptr;
}

/// @test
/// Verifies a params_yaml Sen cannot parse ends the process, as sen.h states: Sen's YAML parser has no error handler
/// installed and aborts. The death test pins that behaviour of Sen's.
TEST_F(SenCConfig, AParamsYamlSenCannotParseEndsTheProcess)
{
  Script& script = newScript();
  std::ignore = takeConfig();
  sen_component_desc desc = descriptorFor("bad_params");
  desc.params_yaml = "answer: [unclosed";
  const sen_component_hooks hooks = hooksFor(script);
  sen_component component = nullptr;

  EXPECT_DEATH(std::ignore = sen_config_add_component(config_, &desc, &hooks, &component), "closing");
}

}  // namespace
