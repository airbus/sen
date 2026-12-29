# === test_unit_suite_properties.py ====================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that a unit suite's test properties reach ctest.

`gtest_discover_tests(... PROPERTIES ...)` reads its arguments as key/value pairs, so a value that
expands to anything but one item shifts everything after it. The address sanitizer's build sets two
`*SAN_OPTIONS`, which left `ENVIRONMENT` holding one of them and consumed the suite's
`EXTRA_PROPERTIES` as a property name. `LABELS` has the same shape once a suite is `FLAKY`.

Builds a small program that lists one test and asks ctest for its properties, so the list passes
through gtest_discover_tests itself, which splits it a second time in CMake 3.31 to 4.3.
"""

import json
import os
import re
import shutil
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
TEST_MODULE = ROOT / "cmake" / "util" / "test.cmake"

# Sen's function reaches for these; stubbing them keeps the function itself real.
STUBBED_COMMANDS = ("sen_configure_target", "sen_skip_linting", "sen_enable_static_analysis")
STUBBED_TARGETS = ("GTest_gmock_main", "sen_coverage_flags")

PROJECT = """
cmake_minimum_required(VERSION 3.21)
project(suite_props CXX)

@stubs@
add_library(GTest::gmock_main ALIAS GTest_gmock_main)

@suppressions@

include(@test_module@)

add_sen_unit_test_suite(probe_test probe.cpp @flaky@ EXTRA_PROPERTIES TIMEOUT 60)
"""

SANITIZED = """
set(LSAN_SUPPRESSION_FILE "/tmp/lsan_ignorelist.txt")
set(ASAN_SUPPRESSION_FILE "/tmp/asan_ignorelist.txt")
set(SEN_SANITIZER_LOG_OPTION ":log_path=/tmp/report")
"""

PROBE = """
#include <cstring>
#include <iostream>

int main(int argc, char** argv)
{
  for (int i = 1; i < argc; ++i)
  {
    if (std::strcmp(argv[i], "--gtest_list_tests") == 0)
    {
      std::cout << "Probe.\\n  runs\\n";
    }
  }
  return 0;
}
"""


def cmake_version() -> tuple[int, ...]:
    """The version of the cmake that is found, or an empty one."""
    if shutil.which("cmake") is None:
        return ()
    printed = subprocess.run(["cmake", "--version"], capture_output=True, text=True, check=True).stdout
    return tuple(int(part) for part in re.findall(r"\d+", printed)[:2])


needs_cmake = pytest.mark.skipif(
    cmake_version() < (3, 31), reason="needs cmake 3.31, an earlier one loses all but the first item of a list"
)


def run(command: list[str], **arguments) -> str:
    """Runs a step of the build and returns what it printed. A failed step shows all of it."""
    finished = subprocess.run(command, capture_output=True, text=True, check=False, **arguments)
    assert finished.returncode == 0, finished.stdout + finished.stderr
    return finished.stdout


def properties(tmp_path: Path, *, sanitized: bool, flaky: bool) -> dict:
    """Builds a probe suite and returns the properties that ctest has for its one test."""
    source, build = tmp_path / "proj", tmp_path / "build"
    source.mkdir(parents=True)
    (source / "probe.cpp").write_text(PROBE, encoding="utf-8")

    stubs = "\n".join(f"function({name})\nendfunction()" for name in STUBBED_COMMANDS)
    stubs += "\n" + "\n".join(f"add_library({name} INTERFACE)" for name in STUBBED_TARGETS)
    body = (
        PROJECT.replace("@stubs@", stubs)
        .replace("@suppressions@", SANITIZED if sanitized else "")
        .replace("@test_module@", TEST_MODULE.as_posix())
        .replace("@flaky@", "FLAKY" if flaky else "")
    )
    (source / "CMakeLists.txt").write_text(body, encoding="utf-8")

    environment = {**os.environ, "CMAKE_BUILD_PARALLEL_LEVEL": "1"}
    run(["cmake", "-S", str(source), "-B", str(build), "-DSEN_BUILD_TESTS=ON"], env=environment)
    run(["cmake", "--build", str(build), "--target", "probe_test"], env=environment)
    tests = json.loads(run(["ctest", "--show-only=json-v1"], cwd=build))["tests"]
    assert [test["name"] for test in tests] == ["Probe.runs"]
    return {entry["name"]: entry["value"] for entry in tests[0]["properties"]}


@needs_cmake
def test_every_sanitizer_option_stays_in_one_environment_value(tmp_path):
    """Two options must arrive as one value, or the second becomes a property name."""
    environment = properties(tmp_path, sanitized=True, flaky=False)["ENVIRONMENT"]
    assert [option.split("=")[0] for option in environment] == ["LSAN_OPTIONS", "ASAN_OPTIONS"]


@needs_cmake
def test_extra_properties_survive_a_sanitized_build(tmp_path):
    """The kernel suite's timeout."""
    assert properties(tmp_path, sanitized=True, flaky=False).get("TIMEOUT") == 60


@needs_cmake
def test_a_flaky_suite_keeps_both_labels(tmp_path):
    """No unit suite is FLAKY today. A lost label would make `-LE flaky` exclude nothing."""
    assert sorted(properties(tmp_path, sanitized=False, flaky=True)["LABELS"]) == ["flaky", "unit"]
