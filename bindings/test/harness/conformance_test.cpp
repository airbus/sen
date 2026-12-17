// === conformance_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The C++ fleet and the C++ watcher on a real kernel: a fleet publishing M drones and M' NETN aircraft at P, a watcher
// reading N and N' of them at R, both documents checked.

#include "sen/kernel/bootloader.h"
#include "sen/kernel/kernel.h"
#include "src/checker.h"
#include "src/document.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>

namespace
{

namespace fs = std::filesystem;

struct Parameters
{
  uint64_t entitiesInWorld = 60;
  uint64_t entitiesVisible = 20;
  uint64_t netnInWorld = 30;
  uint64_t netnVisible = 10;
  uint64_t publishHz = 30;
  uint64_t readHz = 60;
  uint64_t cycles = 120;
  double maxMissedFraction = 0.10;  // SEN_HARNESS_BOUND sets another
};

uint64_t fromEnv(const char* name, uint64_t fallback)
{
  const char* value = std::getenv(name);
  return value != nullptr ? std::stoull(value) : fallback;
}

double fromEnv(const char* name, double fallback)
{
  const char* value = std::getenv(name);
  return value != nullptr ? std::stod(value) : fallback;
}

// Each parameter can be set from the environment, so a larger or faster run needs no edit of this file.
Parameters fromEnvironment()
{
  Parameters run;
  run.entitiesInWorld = fromEnv("SEN_HARNESS_M", run.entitiesInWorld);
  run.entitiesVisible = fromEnv("SEN_HARNESS_N", run.entitiesVisible);
  run.netnInWorld = fromEnv("SEN_HARNESS_NETN_M", run.netnInWorld);
  run.netnVisible = fromEnv("SEN_HARNESS_NETN_N", run.netnVisible);
  run.publishHz = fromEnv("SEN_HARNESS_P", run.publishHz);
  run.readHz = fromEnv("SEN_HARNESS_R", run.readHz);
  run.cycles = fromEnv("SEN_HARNESS_CYCLES", run.cycles);
  run.maxMissedFraction = fromEnv("SEN_HARNESS_BOUND", run.maxMissedFraction);
  return run;
}

// Under SEN_HARNESS_OUT when it is set, where the documents are kept; otherwise under the test's temporary directory,
// where a passing run's documents are removed.
fs::path outputDirectory(const std::string& label)
{
  const char* keep = std::getenv("SEN_HARNESS_OUT");
  fs::path dir = keep != nullptr ? fs::path(keep) : fs::path(::testing::TempDir()) / "sen-harness";
  dir /= label + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
  fs::create_directories(dir);
  return dir;
}

std::string configuration(const Parameters& run, const fs::path& dir)
{
  std::ostringstream yaml;
  yaml << "build:\n"
       << "  - name: fleet\n"
       << "    group: 3\n"
       << "    freqHz: " << run.publishHz << "\n"
       << "    imports: ['" << SEN_HARNESS_AIRFIELD << "', '" << SEN_HARNESS_LIB << "']\n"
       << "    objects:\n"
       << "      - class: harness.FleetImpl\n"
       << "        name: fleet\n"
       << "        bus: sim.air\n"
       << "        dronesBus: sim.air\n"
       << "        producerId: 1\n"
       << "        count: " << run.entitiesInWorld << "\n"
       << "        visible: " << run.entitiesVisible << "\n"
       << "        netnCount: " << run.netnInWorld << "\n"
       << "        netnVisible: " << run.netnVisible << "\n"
       << "        staticSpatial: false\n"
       << "        output: '" << (dir / "producer.json").string() << "'\n"
       << "  - name: watcher\n"
       << "    group: 3\n"
       << "    freqHz: " << run.readHz << "\n"
       << "    imports: ['" << SEN_HARNESS_AIRFIELD << "', '" << SEN_HARNESS_LIB << "']\n"
       << "    objects:\n"
       << "      - class: harness.WatcherImpl\n"
       << "        name: watcher\n"
       << "        bus: sim.air\n"
       << "        query: 'SELECT airfield.Drone FROM sim.air WHERE model = \"visible\"'\n"
       << "        netnQuery: 'SELECT netn.NETNAircraft FROM sim.air WHERE entityIdentifier.entityNumber = 1'\n"
       << "        cycles: " << run.cycles << "\n"
       << "        maxMissedFraction: " << run.maxMissedFraction << "\n"
       << "        output: '" << (dir / "consumer.json").string() << "'\n"
       << "        entitiesInWorld: " << run.entitiesInWorld << "\n"
       << "        entitiesVisible: " << run.entitiesVisible << "\n"
       << "        netnInWorld: " << run.netnInWorld << "\n"
       << "        netnVisible: " << run.netnVisible << "\n"
       << "        publishHz: " << run.publishHz << "\n"
       << "        readHz: " << run.readHz << "\n"
       << "        processes: 1\n";
  return yaml.str();
}

struct Outcome
{
  harness::Report report;
  fs::path dir;
  int exitCode = -1;
};

Outcome runKernel(const Parameters& run, const std::string& label)
{
  Outcome outcome;
  outcome.dir = outputDirectory(label);
  const auto yaml = configuration(run, outcome.dir);
  {
    sen::kernel::Kernel kernel(sen::kernel::Bootloader::fromYamlString(yaml, false)->getConfig());
    outcome.exitCode = kernel.run(sen::kernel::KernelBlockMode::doBlock);
  }
  const auto consumer = harness::readDocument(outcome.dir / "consumer.json");
  const auto producer = harness::readDocument(outcome.dir / "producer.json");
  outcome.report = harness::check(consumer, producer);
  return outcome;
}

}  // namespace

/// @test
/// Verifies the C++ watcher reads the C++ fleet in one kernel and both documents pass every check.
TEST(Conformance, cppAgainstCpp)
{
  const auto outcome = runKernel(fromEnvironment(), "cpp-against-cpp");
  std::cout << outcome.report.text();
  EXPECT_EQ(outcome.exitCode, 0);
  EXPECT_TRUE(outcome.report.passed()) << outcome.report.text();
  if (::testing::Test::HasFailure() || std::getenv("SEN_HARNESS_OUT") != nullptr)
  {
    std::cout << "documents in " << outcome.dir << '\n';
    return;
  }
  fs::remove_all(outcome.dir);
}
