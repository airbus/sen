// === error_reporter.cpp ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/lang/error_reporter.h"

// sen
#include "sen/core/lang/code_location.h"

// std
#include <algorithm>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <string>
#include <string_view>

namespace sen::lang
{

namespace
{

/// The most that is printed of a line or of a message. What people write is far shorter.
constexpr std::size_t mostShown = 500U;

constexpr std::string_view leftOut = "...";

void report(const CodeLocation& loc, const std::string& message, std::size_t width, bool isWarning)
{
  std::size_t lineNumber = 1U;  // lines are counted from 1
  std::size_t lineStart = 0U;
  std::size_t column = 0U;

  for (std::size_t cursor = 0U; cursor < loc.offset; ++cursor)
  {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    if (loc.src[cursor] == '\n')
    {
      column = 0U;
      lineNumber++;
      lineStart = cursor + 1;
    }
    else
    {
      column++;
    }
  }

  const std::string program(loc.src);

  const auto lineEnd = program.find_first_of('\n', lineStart);
  const auto lineWidth = lineEnd == std::string::npos ? std::string::npos : lineEnd - lineStart;
  std::string line = program.substr(lineStart, lineWidth);

  // a text can go over several lines, and only its end is in this one
  width = std::clamp<std::size_t>(width, 1U, std::max<std::size_t>(column, 1U));
  if (line.size() > mostShown)
  {
    const auto marked = column - std::min(column, width);
    const auto begin = marked - std::min(marked, mostShown / 2U);
    const std::string_view before = begin == 0U ? "" : leftOut;
    const std::string_view behind = line.size() - begin > mostShown ? leftOut : "";
    line = std::string(before).append(line, begin, mostShown).append(behind);
    width = std::min(width, mostShown - (marked - begin));
    column = before.size() + (marked - begin) + width;
  }

  std::cout << (isWarning ? "Warning: " : "Error: ") << message.substr(0U, mostShown)
            << (message.size() > mostShown ? leftOut : "") << '\n';
  constexpr auto lineNumberWidth = 6;
  std::cout << std::setfill(' ') << std::setw(lineNumberWidth) << lineNumber << " | " << line << '\n';

  if (column > 0U)
  {
    std::cout << std::string(lineNumberWidth + column + 3U - width, ' ');
  }

  std::cout << std::string(width, '^') << std::endl;
}

ErrorReporter::ReportFunc getDefaultReportFunc()
{
  static ErrorReporter::ReportFunc func = report;
  return func;
}

}  // namespace

void ErrorReporter::report(const CodeLocation& loc, const std::string& message, std::size_t width, bool isWarning)
{
  getDefaultReportFunc()(loc, message, width, isWarning);
}

}  // namespace sen::lang
