// === checker.h =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_BINDINGS_TEST_HARNESS_CHECKER_H
#define SEN_BINDINGS_TEST_HARNESS_CHECKER_H

// generated code
#include "stl/harness.stl.h"

// sen
#include "sen/core/base/compiler_macros.h"

// std
#include <string>
#include <vector>

namespace harness
{

struct Finding
{
  std::string row;        // the behaviour checked: Reading, Requesting, Calling, Events or Document
  std::string assertion;  // one check of it
  bool passed = false;
  std::string detail;  // the numbers read, or why the check could not be made
};

// The checker's report, a plain record.
// NOLINTBEGIN(misc-non-private-member-variables-in-classes)
struct SEN_EXPORT Report
{
  std::vector<Finding> findings;
  std::vector<std::string> recordedNotChecked;  // a fact the document carries and no check reads, with the reason
  // NOLINTEND(misc-non-private-member-variables-in-classes)

  [[nodiscard]] bool passed() const noexcept;
  [[nodiscard]] const Finding* find(const std::string& assertion) const noexcept;
  [[nodiscard]] std::string text() const;
};

// The Reading, Requesting, Calling and Events checks, for a consumer's document against its producer's.
[[nodiscard]] SEN_EXPORT Report check(const RunDocument& consumer, const RunDocument& producer);

}  // namespace harness

#endif  // SEN_BINDINGS_TEST_HARNESS_CHECKER_H
