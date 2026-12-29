// === parse_utils_test.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "parse_utils.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <string>
#include <string_view>

namespace sen::components::term
{
namespace
{

/// @test
/// A command with no arguments splits into the command and an empty argument string.
TEST(SplitCommand, SimpleCommand)
{
  auto [cmd, args] = splitCommand("help");
  EXPECT_EQ(cmd, "help");
  EXPECT_EQ(args, "");
}

/// @test
/// A command with one argument splits at the first space.
TEST(SplitCommand, CommandWithArg)
{
  auto [cmd, args] = splitCommand("cd local.main");
  EXPECT_EQ(cmd, "cd");
  EXPECT_EQ(args, "local.main");
}

/// @test
/// Everything after the command name stays in the argument string.
TEST(SplitCommand, CommandWithMultipleArgs)
{
  auto [cmd, args] = splitCommand("query sensors SELECT * FROM local.main");
  EXPECT_EQ(cmd, "query");
  EXPECT_EQ(args, "sensors SELECT * FROM local.main");
}

/// @test
/// Trailing spaces are dropped.
TEST(SplitCommand, TrailingWhitespace)
{
  auto [cmd, args] = splitCommand("cd local.demo   ");
  EXPECT_EQ(cmd, "cd");
  EXPECT_EQ(args, "local.demo");
}

/// @test
/// Spaces between the command and its arguments are dropped.
TEST(SplitCommand, LeadingWhitespaceInArgs)
{
  auto [cmd, args] = splitCommand("cd   local.demo");
  EXPECT_EQ(cmd, "cd");
  EXPECT_EQ(args, "local.demo");
}

/// @test
/// Leading and trailing spaces are both dropped.
TEST(SplitCommand, BothLeadingAndTrailingWhitespace)
{
  auto [cmd, args] = splitCommand("cd   local.demo   ");
  EXPECT_EQ(cmd, "cd");
  EXPECT_EQ(args, "local.demo");
}

/// @test
/// A command followed only by spaces has an empty argument string.
TEST(SplitCommand, OnlySpacesAfterCommand)
{
  auto [cmd, args] = splitCommand("ls   ");
  EXPECT_EQ(cmd, "ls");
  EXPECT_EQ(args, "");
}

/// @test
/// Empty input gives an empty command and empty arguments.
TEST(SplitCommand, EmptyInput)
{
  auto [cmd, args] = splitCommand("");
  EXPECT_EQ(cmd, "");
  EXPECT_EQ(args, "");
}

/// @test
/// A dotted path is one command name, not split at the dots.
TEST(SplitCommand, DotInCommand)
{
  auto [cmd, args] = splitCommand("local.demo.slowLogger.getRate");
  EXPECT_EQ(cmd, "local.demo.slowLogger.getRate");
  EXPECT_EQ(args, "");
}

/// @test
/// A dotted command name is split from its arguments at the first space.
TEST(SplitCommand, DotInCommandWithArgs)
{
  auto [cmd, args] = splitCommand("obj.method arg1 arg2");
  EXPECT_EQ(cmd, "obj.method");
  EXPECT_EQ(args, "arg1 arg2");
}

/// @test
/// A double dot argument survives as an argument.
TEST(SplitCommand, DoubleDot)
{
  auto [cmd, args] = splitCommand("cd ..");
  EXPECT_EQ(cmd, "cd");
  EXPECT_EQ(args, "..");
}

//--------------------------------------------------------------------------------------------------------------
// splitTopLevelArgs, accepts both space and comma separators
//--------------------------------------------------------------------------------------------------------------

/// @test
/// An empty argument string yields no tokens.
TEST(SplitTopLevelArgs, EmptyString) { EXPECT_TRUE(splitTopLevelArgs("").empty()); }

/// @test
/// One argument yields one token.
TEST(SplitTopLevelArgs, SingleToken)
{
  auto t = splitTopLevelArgs("42");
  ASSERT_EQ(t.size(), 1U);
  EXPECT_EQ(t[0], "42");
}

/// @test
/// Arguments separated by spaces split into tokens.
TEST(SplitTopLevelArgs, SpaceSeparated)
{
  auto t = splitTopLevelArgs("1 2 3");
  ASSERT_EQ(t.size(), 3U);
  EXPECT_EQ(t[0], "1");
  EXPECT_EQ(t[1], "2");
  EXPECT_EQ(t[2], "3");
}

/// @test
/// Arguments separated by commas split into tokens.
TEST(SplitTopLevelArgs, CommaSeparated)
{
  auto t = splitTopLevelArgs("1,2,3");
  ASSERT_EQ(t.size(), 3U);
  EXPECT_EQ(t[0], "1");
  EXPECT_EQ(t[1], "2");
  EXPECT_EQ(t[2], "3");
}

/// @test
/// Spaces and commas may be mixed as separators.
TEST(SplitTopLevelArgs, MixedSeparators)
{
  auto t = splitTopLevelArgs("1, 2 ,3 4");
  ASSERT_EQ(t.size(), 4U);
  EXPECT_EQ(t[0], "1");
  EXPECT_EQ(t[3], "4");
}

/// @test
/// A quoted string holding spaces stays one token.
TEST(SplitTopLevelArgs, StringWithSpacesKeepsTogether)
{
  auto t = splitTopLevelArgs(R"(42 "hello world" true)");
  ASSERT_EQ(t.size(), 3U);
  EXPECT_EQ(t[0], "42");
  EXPECT_EQ(t[1], R"("hello world")");
  EXPECT_EQ(t[2], "true");
}

/// @test
/// An escaped quote inside a string does not end the token.
TEST(SplitTopLevelArgs, StringWithEscapedQuote)
{
  // Held in a variable rather than written inside EXPECT_EQ. MSVC's default preprocessor does not
  // understand a raw string in a macro argument: it ends the string at the first quote inside it, meets
  // the backslash as code, and reports an illegal escape sequence. A function argument is unaffected.
  const auto quoted = R"("a\"b")";

  auto t = splitTopLevelArgs(R"("a\"b" 5)");
  ASSERT_EQ(t.size(), 2U);
  EXPECT_EQ(t[0], quoted);
  EXPECT_EQ(t[1], "5");
}

/// @test
/// Content inside brackets stays one token, separators included.
TEST(SplitTopLevelArgs, BracketedContentStaysOneToken)
{
  auto t = splitTopLevelArgs("[1, 2, 3] next");
  ASSERT_EQ(t.size(), 2U);
  EXPECT_EQ(t[0], "[1, 2, 3]");
  EXPECT_EQ(t[1], "next");
}

/// @test
/// A braced group holding quoted text and separators stays one token.
TEST(SplitTopLevelArgs, NestedBracesStayOneToken)
{
  auto t = splitTopLevelArgs(R"({"x": 1, "y": 2} "end")");
  ASSERT_EQ(t.size(), 2U);
  EXPECT_EQ(t[0], R"({"x": 1, "y": 2})");
  EXPECT_EQ(t[1], R"("end")");
}

/// @test
/// Separators at either end produce no empty tokens.
TEST(SplitTopLevelArgs, LeadingAndTrailingSeparatorsIgnored)
{
  auto t = splitTopLevelArgs("  ,  1  ,  2  ,  ");
  ASSERT_EQ(t.size(), 2U);
  EXPECT_EQ(t[0], "1");
  EXPECT_EQ(t[1], "2");
}

}  // namespace
//--------------------------------------------------------------------------------------------------------------
// Codepoint and word motion
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Stepping left or right moves one whole character at a time, whatever its byte length, and
/// stops at each end.
TEST(ParseUtilsCodepoint, StepsOverMultiByteCharacters)
{
  // "é" is two bytes, "€" three, "𝄞" four.
  std::string_view text = "aé€𝄞b";
  EXPECT_EQ(prevCodepoint(text, text.size()), text.size() - 1U);  // before 'b'
  auto atEuroEnd = prevCodepoint(text, text.size() - 1U);         // start of the 4-byte glyph
  EXPECT_EQ(nextCodepoint(text, atEuroEnd), text.size() - 1U);
  EXPECT_EQ(prevCodepoint(text, 0U), 0U);
  EXPECT_EQ(nextCodepoint(text, text.size()), text.size());
  // Stepping left from the end, one codepoint at a time, must land exactly on 0 after 5 steps.
  std::size_t pos = text.size();
  for (int i = 0; i < 5; ++i)
  {
    pos = prevCodepoint(text, pos);
  }
  EXPECT_EQ(pos, 0U);
}

/// @test
/// Erasing one character removes all of its bytes, leaving no partial sequence.
TEST(ParseUtilsCodepoint, ErasingOneCodepointLeavesValidText)
{
  std::string buf = "abé";
  auto from = prevCodepoint(buf, buf.size());
  buf.erase(from, buf.size() - from);
  EXPECT_EQ(buf, "ab");  // not "ab\xc3"
}

/// @test
/// Word motion stops at each segment of a dotted path.
TEST(ParseUtilsWord, StopsAtEachDottedSegment)
{
  std::string_view text = "local.demo.showcase";
  auto p1 = prevWord(text, text.size());
  EXPECT_EQ(text.substr(p1), "showcase");
  auto p2 = prevWord(text, p1);
  EXPECT_EQ(text.substr(p2, 4), "demo");
  EXPECT_EQ(prevWord(text, 0U), 0U);
}

/// @test
/// Word motion skips separators before reaching a word, and stops at either end.
TEST(ParseUtilsWord, SkipsSeparatorsBeforeTheWord)
{
  std::string_view text = "listen obj   ";
  EXPECT_EQ(prevWord(text, text.size()), 7U);  // skips the trailing spaces, then "obj"
  EXPECT_EQ(nextWord(text, 0U), 6U);           // past "listen"
  EXPECT_EQ(nextWord(text, text.size()), text.size());
}

/// @test
/// A non-ASCII character is part of a word, so an accented word is not split at the accent.
TEST(ParseUtilsWord, TreatsNonAsciiAsWordCharacters)
{
  std::string_view text = "café bar";
  EXPECT_EQ(prevWord(text, 5U), 0U);  // "café" is one word, accent included
}

/// @test
/// A closing bracket with no opener stays in its token and leaves the later separators working.
TEST(SplitTopLevelArgs, AStrayCloserStaysInItsTokenAndKeepsTheSeparators)
{
  // An unguarded --depth went negative, which made every later separator invisible and collapsed the
  // rest of the line into one token, reported as a parse failure naming the whole line.
  auto t = splitTopLevelArgs("1} 2 3");
  ASSERT_EQ(t.size(), 3U);
  EXPECT_EQ(t[0], "1}");
  EXPECT_EQ(t[1], "2");
  EXPECT_EQ(t[2], "3");
}

/// @test
/// A token opening with a closing bracket keeps it.
TEST(SplitTopLevelArgs, ALeadingCloserIsNotDropped)
{
  auto t = splitTopLevelArgs("]abc def");
  ASSERT_EQ(t.size(), 2U);
  EXPECT_EQ(t[0], "]abc");
  EXPECT_EQ(t[1], "def");

  auto u = splitTopLevelArgs("} 1 2");
  ASSERT_EQ(u.size(), 3U);
  EXPECT_EQ(u[0], "}");
  EXPECT_EQ(u[1], "1");
  EXPECT_EQ(u[2], "2");
}

/// @test
/// An unbalanced closer does not change how the rest of the line splits.
TEST(SplitTopLevelArgs, AnUnbalancedCloserDoesNotUnbalanceTheRest)
{
  auto t = splitTopLevelArgs("} {1 2} 3");
  ASSERT_EQ(t.size(), 3U);
  EXPECT_EQ(t[0], "}");
  EXPECT_EQ(t[1], "{1 2}");
  EXPECT_EQ(t[2], "3");
}

//--------------------------------------------------------------------------------------------------------------
// truncateUtf8
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Text at or under the bound is returned unchanged.
TEST(TruncateUtf8, ShorterThanTheBoundIsUnchanged)
{
  EXPECT_EQ(truncateUtf8("hello", 10U), "hello");
  EXPECT_EQ(truncateUtf8("hello", 5U), "hello");
  EXPECT_EQ(truncateUtf8("", 4U), "");
}

/// @test
/// Text longer than the bound is cut at the bound when that falls between characters.
TEST(TruncateUtf8, CutsOnAByteBoundaryWhenItCan)
{
  EXPECT_EQ(truncateUtf8("abcdef", 3U), "abc");
  EXPECT_EQ(truncateUtf8("abcdef", 0U), "");
}

/// @test
/// A cut never falls inside a character, so the result is always valid text.
TEST(TruncateUtf8, NeverSplitsAMultiByteSequence)
{
  // "aé" is 'a' then two bytes. A cut at 2 falls inside the é, so the é goes rather than half of it.
  const std::string text = "a\xc3\xa9";
  EXPECT_EQ(truncateUtf8(text, 3U), text);
  EXPECT_EQ(truncateUtf8(text, 2U), "a");
  EXPECT_EQ(truncateUtf8(text, 1U), "a");

  // A four-byte emoji, cut at every offset inside it: the result is always valid UTF-8.
  const std::string emoji = "\xf0\x9f\x8e\x89";
  for (std::size_t bound = 0; bound < emoji.size(); ++bound)
  {
    EXPECT_EQ(truncateUtf8(emoji, bound), "") << "bound " << bound << " kept part of the sequence";
  }
  EXPECT_EQ(truncateUtf8(emoji, 4U), emoji);
}

/// @test
/// Text that fits is returned whole when it is a part of a longer text, whatever byte comes after it.
TEST(TruncateUtf8, TextThatFitsIsUnchangedInsideALongerText)
{
  const std::string longer = "a\xa9";
  const auto text = std::string_view(longer).substr(0U, 1U);
  EXPECT_EQ(truncateUtf8(text, 1U), "a");
  EXPECT_EQ(truncateUtf8(text, 4U), "a");
}

/// @test
/// Codepoints are counted, not bytes. The input pane measures what it is about to draw with this,
/// so counting bytes would make a line of accented text or an emoji wrap early and the cursor sit
/// in the wrong column.
TEST(ParseUtils, CodepointCountSkipsContinuationBytes)
{
  EXPECT_EQ(codepointCount(""), 0U);
  EXPECT_EQ(codepointCount("ls -l"), 5U);
  // Two bytes each, one codepoint each.
  EXPECT_EQ(codepointCount("héllo"), 5U);
  // Four bytes, one codepoint.
  EXPECT_EQ(codepointCount("\xF0\x9F\x9A\x80"), 1U);
  // Split literal: a hex escape runs on into the next character, and "\x80b" is out of range.
  EXPECT_EQ(codepointCount("a\xF0\x9F\x9A\x80"
                           "b"),
            3U);
}

}  // namespace sen::components::term
