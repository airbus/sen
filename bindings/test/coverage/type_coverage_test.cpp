// === type_coverage_test.cpp ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The count over the FOM modules Sen ships, and one seeded defect per counter, which checks the counter moves.

#include "type_coverage.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{

namespace fs = std::filesystem;
using sen::bindings::coverage::count;
using sen::bindings::coverage::Count;
using sen::bindings::coverage::Declaration;
using sen::bindings::coverage::declarationKinds;
using sen::bindings::coverage::readDeclarations;
using sen::bindings::coverage::readTypes;
using sen::bindings::coverage::report;
using sen::bindings::coverage::SenTypes;

const fs::path& fomDir()
{
  static const fs::path dir = SEN_COVERAGE_FOM_DIR;
  return dir;
}

// Parsed once; the seeded defects go into copies.
struct Base
{
  std::vector<Declaration> declarations = readDeclarations(fomDir());
  SenTypes types = readTypes(fomDir());
  Count result = count(declarations, types);
};

const Base& base()
{
  static const Base instance;
  return instance;
}

std::string join(const std::vector<std::string>& v)
{
  std::string out;
  for (const auto& s: v)
  {
    out += "\n  " + s;
  }
  return out;
}

std::vector<std::string> names(const std::vector<Declaration>& v)
{
  std::vector<std::string> out;
  std::transform(v.begin(), v.end(), std::back_inserter(out), [](const Declaration& d) { return d.qualified(); });
  return out;
}

const Declaration& first(const std::string& kind)
{
  for (const auto& d: base().declarations)
  {
    if (d.kind == kind && !d.predictedAbsence())
    {
      return d;
    }
  }
  throw std::runtime_error("no " + kind + " declaration to seed a defect in");
}

std::string slurp(const fs::path& file)
{
  std::ifstream in(file);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// One that no other declaration names, so cutting it out of the XML breaks nothing else.
const Declaration& unreferenced(const std::string& kind)
{
  std::string corpus;
  for (const auto& entry: fs::recursive_directory_iterator(fomDir()))
  {
    if (entry.path().extension() == ".xml")
    {
      corpus += slurp(entry.path());
    }
  }
  for (const auto& d: base().declarations)
  {
    if (d.kind != kind || d.predictedAbsence())
    {
      continue;
    }
    auto rest = corpus;
    const auto own = rest.find("<name>" + d.name + "</name>");
    if (own != std::string::npos)
    {
      rest.erase(own, ("<name>" + d.name + "</name>").size());
    }
    if (rest.find(">" + d.name + "<") == std::string::npos)
    {
      return d;
    }
  }
  throw std::runtime_error("every " + kind + " declaration is referenced by another");
}

// A directory of this run's own under the test's temporary directory, so two runs never share it.
fs::path freshDirectory(const std::string& stem)
{
  std::random_device random;
  return fs::path(testing::TempDir()) / (stem + "-" + std::to_string(random()) + "-" + std::to_string(random()));
}

// Cut as text, so the rest of the file is byte-identical.
fs::path copyWithout(const Declaration& victim, const fs::path& into)
{
  fs::copy(fomDir(), into, fs::copy_options::recursive);
  fs::path file;
  for (const auto& entry: fs::recursive_directory_iterator(into))
  {
    std::string lowered = entry.path().filename().string();
    std::transform(lowered.begin(),
                   lowered.end(),
                   lowered.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lowered == victim.document)
    {
      file = entry.path();
    }
  }
  auto text = slurp(file);
  const auto open = "<" + victim.kind + ">";
  const auto close = "</" + victim.kind + ">";
  const auto name = text.find("<name>" + victim.name + "</name>");
  const auto begin = text.rfind(open, name);
  const auto end = text.find(close, name) + close.size();
  if (name == std::string::npos || begin == std::string::npos || end == std::string::npos)
  {
    throw std::runtime_error("the seeded defect did not find " + victim.name + " in " + file.string());
  }
  text.erase(begin, end - begin);
  std::ofstream(file) << text;
  return into;
}

}  // namespace

/// @test
/// Verifies every datatype the FOM modules declare became the Sen type of its kind, or is predicted to become none,
/// and that the modules declare each kind, so a directory read as empty fails.
TEST(TypeCoverage, everyDeclarationBecameTheTypeOfItsKind)
{
  const auto& result = base().result;
  report(result, std::cout);
  for (const auto& kind: declarationKinds())
  {
    EXPECT_GT(result.declared.at(kind), 0) << "no " << kind << " declared under " << fomDir();
  }
  EXPECT_TRUE(result.findings().empty()) << join(result.findings());
}

/// @test
/// Verifies a datatype cut from a copy of the modules is one type fewer, and leaves nothing unexplained.
TEST(TypeCoverage, aDatatypeRemovedFromTheModulesIsOneTypeFewer)
{
  const auto& victim = unreferenced("enumeratedData");
  const auto copy = copyWithout(victim, freshDirectory("sen-type-coverage"));
  const auto seeded = count(readDeclarations(copy), readTypes(copy));
  fs::remove_all(copy);
  EXPECT_EQ(seeded.becameTotal(), base().result.becameTotal() - 1) << victim.qualified() << " removed";
  EXPECT_TRUE(seeded.absentUnexplained.empty()) << join(names(seeded.absentUnexplained));
}

/// @test
/// Verifies a declaration Sen stops making a type of is named, one type fewer, and fails the count.
TEST(TypeCoverage, aDeclarationSenStopsTypingIsNamedAndFails)
{
  const auto& victim = first("fixedRecordData");
  auto fewer = base().types;
  fewer.erase({victim.document, victim.qualified()});
  const auto seeded = count(base().declarations, fewer);
  EXPECT_EQ(names(seeded.absentUnexplained), std::vector<std::string> {victim.qualified()});
  EXPECT_EQ(seeded.becameTotal(), base().result.becameTotal() - 1);
  EXPECT_FALSE(seeded.findings().empty());
}

/// @test
/// Verifies a declaration Sen makes a type of another kind of is named with both kinds, and fails the count.
TEST(TypeCoverage, aKindSenChangesIsNamedAndFails)
{
  const auto& victim = first("enumeratedData");
  auto wrong = base().types;
  wrong[{victim.document, victim.qualified()}] = "struct";
  const auto seeded = count(base().declarations, wrong);
  ASSERT_EQ(seeded.kindMismatch.size(), 1U);
  EXPECT_EQ(seeded.kindMismatch[0].first.qualified(), victim.qualified());
  EXPECT_EQ(seeded.kindMismatch[0].second, "struct");
  EXPECT_FALSE(seeded.findings().empty());
}

/// @test
/// Verifies a simple datatype with a unit that Sen makes an alias of, in place of a quantity, joins the list of
/// dropped units.
TEST(TypeCoverage, aQuantityMadeAnAliasJoinsTheUnitDroppedList)
{
  const Declaration* victim = nullptr;
  for (const auto& d: base().declarations)
  {
    const auto found = base().types.find({d.document, d.qualified()});
    if (d.kind == "simpleData" && found != base().types.end() && found->second == "quantity")
    {
      victim = &d;
      break;
    }
  }
  ASSERT_NE(victim, nullptr) << "no simpleData became a quantity, so the list cannot be seeded";
  auto aliased = base().types;
  aliased[{victim->document, victim->qualified()}] = "alias";
  const auto seeded = count(base().declarations, aliased);
  auto expected = names(base().result.unitDropped);
  expected.push_back(victim->qualified());
  std::sort(expected.begin(), expected.end());
  auto got = names(seeded.unitDropped);
  std::sort(got.begin(), got.end());
  EXPECT_EQ(got, expected) << victim->qualified() << " units='" << victim->units << "'";
}

/// @test
/// Verifies the report names a declaration that became no type.
TEST(TypeCoverage, theReportNamesADeclarationThatBecameNoType)
{
  const auto& victim = first("arrayData");
  auto fewer = base().types;
  fewer.erase({victim.document, victim.qualified()});
  std::ostringstream out;
  report(count(base().declarations, fewer), out);
  EXPECT_NE(out.str().find(victim.qualified()), std::string::npos) << out.str();
}
