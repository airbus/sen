// === type_coverage.h =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_BINDINGS_TEST_COVERAGE_TYPE_COVERAGE_H
#define SEN_BINDINGS_TEST_COVERAGE_TYPE_COVERAGE_H

// The type-coverage count: every datatype the FOM modules declare, against the type Sen's importer made of it. A
// declaration that became no type, with nothing predicting it, or a type of another kind fails the count.

#include <filesystem>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sen::bindings::coverage
{

[[nodiscard]] const std::vector<std::string>& declarationKinds();

// One datatype declaration, as the module states it. A plain record: the two functions only read it.
// NOLINTBEGIN(misc-non-private-member-variables-in-classes)
struct Declaration
{
  std::string kind;
  std::string name;
  std::string document;  // the module file's name, lower-cased, which is how the importer names its type set
  std::string package;
  std::string representation;
  std::string units;
  std::string element;
  std::string cardinality;
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  // The importer's name for it: separators dropped, first letter capitalised, the package in front.
  [[nodiscard]] std::string qualified() const;

  // Why the importer makes no named type of this declaration, or nothing if it should.
  [[nodiscard]] std::optional<std::string> predictedAbsence() const;
};

// (document, qualified name) to the kind of the type Sen made.
using SenTypes = std::map<std::pair<std::string, std::string>, std::string>;

// The FOM directory holds one subdirectory per module set and the mapping files beside them.
std::vector<Declaration> readDeclarations(const std::filesystem::path& fomDir);
SenTypes readTypes(const std::filesystem::path& fomDir);

// The count's result, a plain record: the functions only read it.
// NOLINTBEGIN(misc-non-private-member-variables-in-classes)
struct Count
{
  std::map<std::string, int> declared;
  std::map<std::string, int> became;
  std::vector<std::pair<Declaration, std::string>> absentPredicted;
  std::vector<Declaration> absentUnexplained;
  std::vector<std::pair<Declaration, std::string>> kindMismatch;
  std::vector<Declaration> unitDropped;  // declared with a unit the importer does not map; reported, not a failure
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  // The declarations that became a Sen type.
  [[nodiscard]] int becameTotal() const;

  // Every reason the count fails; empty means it passes.
  [[nodiscard]] std::vector<std::string> findings() const;
};

Count count(const std::vector<Declaration>& declarations, const SenTypes& types);

void report(const Count& result, std::ostream& out);

}  // namespace sen::bindings::coverage

#endif  // SEN_BINDINGS_TEST_COVERAGE_TYPE_COVERAGE_H
