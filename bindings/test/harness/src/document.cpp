// === document.cpp ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "document.h"

// generated code
#include "stl/harness.stl.h"

// std
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace harness
{

std::string toJson(const RunDocument& document)
{
  return sen::SerializationTraits<RunDocument>::toJsonString(document);
}

RunDocument fromJson(const std::string& json)
{
  RunDocument document;
  sen::SerializationTraits<RunDocument>::fromJsonString(json, document);
  return document;
}

void writeDocument(const RunDocument& document, const std::filesystem::path& path)
{
  std::ofstream out(path);
  if (!out)
  {
    throw std::runtime_error("cannot write the run document to " + path.string());
  }
  out << toJson(document) << '\n';
}

RunDocument readDocument(const std::filesystem::path& path)
{
  std::ifstream in(path);
  if (!in)
  {
    throw std::runtime_error("cannot read the run document from " + path.string());
  }
  std::stringstream buffer;
  buffer << in.rdbuf();
  return fromJson(buffer.str());
}

std::string readLoadAverage()
{
  std::ifstream in("/proc/loadavg");
  std::string line;
  std::getline(in, line);
  return line;
}

// Exact in float32, so equality is the check.
float expectedPsi(uint64_t sequence) noexcept { return static_cast<float>(sequence % 4096U) / 4096.0F; }
float expectedTheta(uint64_t sequence) noexcept { return static_cast<float>((sequence * 3U) % 4096U) / 4096.0F; }
float expectedPhi(uint64_t sequence) noexcept { return static_cast<float>((sequence * 7U) % 4096U) / 4096.0F; }
float expectedXVelocity(uint64_t sequence) noexcept { return static_cast<float>(sequence % 256U); }

}  // namespace harness
