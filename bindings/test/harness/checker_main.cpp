// === checker_main.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The checker as a program, for the C# tests: harness_checker <consumer.json> <producer.json>. It prints the report and
// exits 0 when every check passes, 1 when one fails, 2 when a document cannot be read.

#include "src/checker.h"
#include "src/document.h"

// sen
#include "sen/core/meta/var.h"

// std
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace
{

std::string readText(const std::filesystem::path& path)
{
  std::ifstream in(path);
  if (!in)
  {
    throw std::runtime_error("cannot read " + path.string());
  }
  std::stringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

// Sen's reader keeps a default for a key it does not find and skips one it does not know, so a document written by
// another binding is compared with Sen's own writing of what was read: any key missing, extra or of another type
// shows as a difference.
harness::Finding shape(const std::string& label, const std::string& text)
{
  const auto asWritten = sen::toJson(sen::fromJson(text));
  const auto asSenWrites = harness::toJson(harness::fromJson(text));
  harness::Finding finding {"Document", "the " + label + " document is Sen's JSON of a RunDocument", true, "exact"};
  if (asWritten == asSenWrites)
  {
    return finding;
  }
  finding.passed = false;
  std::istringstream written(asWritten);
  std::istringstream expected(asSenWrites);
  std::string left;
  std::string right;
  for (int line = 1;; ++line)
  {
    const bool moreLeft = static_cast<bool>(std::getline(written, left));
    const bool moreRight = static_cast<bool>(std::getline(expected, right));
    if (!moreLeft || !moreRight || left != right)
    {
      finding.detail = "line " + std::to_string(line) + " reads '" + (moreLeft ? left : "(end)") + "', Sen writes '" +
                       (moreRight ? right : "(end)") + "'";
      return finding;
    }
  }
}

}  // namespace

int main(int argc, char* argv[])
{
  if (argc != 3)
  {
    std::cerr << "usage: harness_checker <consumer.json> <producer.json>\n";
    return 2;
  }
  try
  {
    const auto consumerText = readText(argv[1]);  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    const auto producerText = readText(argv[2]);  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    auto report = harness::check(harness::fromJson(consumerText), harness::fromJson(producerText));
    report.findings.push_back(shape("consumer", consumerText));
    report.findings.push_back(shape("producer", producerText));
    std::cout << report.text() << std::flush;
    return report.passed() ? 0 : 1;
  }
  catch (const std::exception& err)
  {
    std::cerr << "harness_checker: " << err.what() << '\n';
    return 2;
  }
}
