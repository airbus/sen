// === abi_test.cpp ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "layout_assertions.h"  // IWYU pragma: keep (its static_asserts are what it is for)
#include "sen/c/sen.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace
{

/// @test
/// Verifies the library reports the version it was built with.
TEST(SenCAbi, VersionIsTheOneBuiltWith) { EXPECT_EQ(sen_abi_version(), SEN_ABI_VERSION); }

/// @test
/// Verifies declaring the matching version is accepted and clears the error message, so a message left by an
/// earlier failure is never read as this call's.
TEST(SenCAbi, DeclaringTheMatchingVersionSucceedsAndClearsTheMessage)
{
  sen_set_last_error("left over from somewhere else");

  EXPECT_EQ(sen_abi_declare(SEN_ABI_VERSION), SEN_OK);
  EXPECT_STREQ(sen_last_error(), "");
}

/// @test
/// Verifies a different version is refused with a message.
TEST(SenCAbi, DeclaringAnotherVersionIsRefusedWithAMessage)
{
  EXPECT_EQ(sen_abi_declare(SEN_ABI_VERSION + 1U), SEN_E_UNSUPPORTED);
  EXPECT_STRNE(sen_last_error(), "");
}

/// @test
/// Verifies the refusal is about the version: the matching version is still accepted after a refusal.
TEST(SenCAbi, TheRefusalIsAboutTheVersionAndNotTheEntry)
{
  EXPECT_EQ(sen_abi_declare(SEN_ABI_VERSION + 1U), SEN_E_UNSUPPORTED);
  EXPECT_EQ(sen_abi_declare(SEN_ABI_VERSION), SEN_OK);
}

/// @test
/// Verifies the message a failing callback sets is the message read back on the same thread, and that a null
/// message reads back as an empty one.
TEST(SenCAbi, TheLastErrorIsWhatWasSetOnThisThread)
{
  sen_set_last_error("a component said no");
  EXPECT_STREQ(sen_last_error(), "a component said no");

  sen_set_last_error(nullptr);
  EXPECT_STREQ(sen_last_error(), "");
}

/// @test
/// Verifies the message is per thread: two threads failing at once do not read each other's reason.
TEST(SenCAbi, TheLastErrorDoesNotCrossThreads)
{
  sen_set_last_error("belongs to the test thread");

  std::string seenOnTheOtherThread = "not run";
  std::thread other(
    [&seenOnTheOtherThread]
    {
      seenOnTheOtherThread = sen_last_error();
      sen_set_last_error("belongs to the other thread");
    });
  other.join();

  EXPECT_EQ(seenOnTheOtherThread, "");
  EXPECT_STREQ(sen_last_error(), "belongs to the test thread");
}

/// @test
/// Verifies a layout query for a struct the library does not know is refused. An answer of zeroes would read as
/// a struct of no size, which a binding's comparison would accept.
TEST(SenCAbi, ALayoutQueryForAnUnknownStructIsRefused)
{
  uint32_t out[8] = {};
  size_t needed = 99U;

  EXPECT_EQ(sen_abi_layout(SEN_ABI_STRUCT_UNKNOWN, out, 8U, &needed), SEN_E_NOT_FOUND);
  EXPECT_STRNE(sen_last_error(), "");
}

/// @test
/// Verifies the layout entry refuses a missing out or needed pointer instead of writing through it.
TEST(SenCAbi, ALayoutQueryWithoutSomewhereToWriteIsRefused)
{
  uint32_t out[8] = {};
  size_t needed = 0U;

  EXPECT_EQ(sen_abi_layout(SEN_ABI_STRUCT_UNKNOWN, nullptr, 8U, &needed), SEN_E_INVALID_ARGUMENT);
  EXPECT_EQ(sen_abi_layout(SEN_ABI_STRUCT_UNKNOWN, out, 8U, nullptr), SEN_E_INVALID_ARGUMENT);
}

/// One struct as this compiler lays it out: its kind, its size, then every field's offset in declaration order, which
/// is what sen_abi_layout answers for it.
struct CompiledLayout
{
  sen_abi_struct kind;
  std::vector<uint32_t> values;
};

[[nodiscard]] std::vector<CompiledLayout> compiledLayouts()
{
  std::vector<CompiledLayout> layouts;
  // NOLINTBEGIN(cppcoreguidelines-macro-usage)
#define SEN_C_COMPILED_SIZE(kind, type, bytes) layouts.push_back({kind, {static_cast<uint32_t>(sizeof(type))}});
#define SEN_C_COMPILED_OFFSET(type, field, at)                                                                         \
  layouts.back().values.push_back(static_cast<uint32_t>(offsetof(type, field)));
  SEN_C_ABI_LAYOUTS(SEN_C_COMPILED_SIZE, SEN_C_COMPILED_OFFSET)
#undef SEN_C_COMPILED_SIZE
#undef SEN_C_COMPILED_OFFSET
  // NOLINTEND(cppcoreguidelines-macro-usage)
  return layouts;
}

/// @test
/// Verifies every struct kind is published through the layout query as this compiler lays the struct out: the size,
/// then every field offset in declaration order, so an entry omitted, repeated or out of order in the library's table
/// is seen; and that the library knows no kind past the last one checked here.
TEST(SenCAbi, EveryStructIsPublishedThroughTheLayoutQueryAsTheCompilerLaysItOut)
{
  const std::vector<CompiledLayout> layouts = compiledLayouts();
  for (size_t at = 0U; at < layouts.size(); ++at)
  {
    const sen_abi_struct kind = layouts[at].kind;
    EXPECT_EQ(static_cast<size_t>(kind), at + 1U) << "the kinds are checked in their order, with none skipped";
    std::vector<uint32_t> answered(64U, 0U);
    size_t needed = 0U;
    ASSERT_EQ(sen_abi_layout(kind, answered.data(), answered.size(), &needed), SEN_OK)
      << "kind " << kind << ": " << sen_last_error();
    ASSERT_LE(needed, answered.size()) << "kind " << kind;
    answered.resize(needed);
    EXPECT_EQ(answered, layouts[at].values) << "kind " << kind;
  }

  uint32_t out[64] = {};
  size_t needed = 0U;
  const auto past = static_cast<sen_abi_struct>(layouts.size() + 1U);
  EXPECT_EQ(sen_abi_layout(past, out, 64U, &needed), SEN_E_NOT_FOUND) << "the library knows a kind not checked here";
}

/// @test
/// Verifies a layout query under a buffer one value short is refused with the whole count reported and the
/// buffer untouched, so a binding whose buffer is too small learns the count and not a prefix.
TEST(SenCAbi, ALayoutQueryUnderAShortBufferReportsTheWholeCount)
{
  uint32_t out[16] = {};
  size_t needed = 0U;
  ASSERT_EQ(sen_abi_layout(SEN_ABI_STRUCT_KERNEL_HOOKS, out, 16U, &needed), SEN_OK) << sen_last_error();
  const size_t whole = needed;
  ASSERT_GT(whole, 1U);

  uint32_t untouched[16] = {};
  for (uint32_t& value: untouched)
  {
    value = 0xEEEEEEEEU;
  }
  needed = 0U;
  EXPECT_EQ(sen_abi_layout(SEN_ABI_STRUCT_KERNEL_HOOKS, untouched, whole - 1U, &needed), SEN_E_BUFFER_TOO_SMALL);
  EXPECT_EQ(needed, whole);
  EXPECT_STRNE(sen_last_error(), "");
  for (const uint32_t value: untouched)
  {
    EXPECT_EQ(value, 0xEEEEEEEEU);
  }
}

/// @test
/// Verifies each status keeps its number. The numbers are written out, so a renumbered enumerator fails the test.
TEST(SenCAbi, TheStatusNumbersAreFixed)
{
  EXPECT_EQ(static_cast<int32_t>(SEN_OK), 0);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_INVALID_ARGUMENT), 1);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_WRONG_THREAD), 2);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_NOT_FOUND), 3);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_TYPE_MISMATCH), 4);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_BUFFER_TOO_SMALL), 5);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_STATE), 6);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_NOT_OWNED), 7);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_UNSUPPORTED), 8);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_INTERNAL), 10);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_REFUSED), 11);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_DETACHED), 12);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_CONTRACT_MISMATCH), 13);
  EXPECT_EQ(static_cast<int32_t>(SEN_E_NO_SUCH_MEMBER), 14);
}

}  // namespace
