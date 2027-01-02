// === received_value_test.cpp =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_traits.h"
#include "sen/core/meta/var.h"

// generated code
#include "stl/test_io.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace
{

using Bytes = std::vector<uint8_t>;

/// A number, as a sequence begins with its size, and then so many bytes.
[[nodiscard]] Bytes makeBytes(uint32_t number, std::size_t more)
{
  Bytes bytes;
  sen::ResizableBufferWriter writer(bytes);
  sen::OutputStream out(writer);
  out.writeUInt32(number);
  bytes.resize(bytes.size() + more);
  return bytes;
}

template <typename T>
void readNative(const Bytes& bytes, T& value)
{
  sen::InputStream in(sen::makeConstSpan(bytes));
  sen::SerializationTraits<T>::read(in, value);
}

/// Reads by the description of the type, as a program does that has no code for it.
template <typename T>
void readDescribed(const Bytes& bytes, sen::Var& value)
{
  sen::InputStream in(sen::makeConstSpan(bytes));
  sen::impl::readFromStream(value, in, *sen::MetaTypeTrait<T>::meta());
}

template <typename T>
void expectRefused(const Bytes& bytes)
{
  T value {};
  EXPECT_THROW(readNative(bytes, value), std::runtime_error);
  sen::Var described;
  EXPECT_THROW(readDescribed<T>(bytes, described), std::runtime_error);
}

template <typename T>
void expectRead(const Bytes& bytes, std::size_t size)
{
  T value {};
  EXPECT_NO_THROW(readNative(bytes, value));
  EXPECT_EQ(value.size(), size);
  sen::Var described;
  EXPECT_NO_THROW(readDescribed<T>(bytes, described));
  EXPECT_EQ(described.get<sen::VarList>().size(), size);
}

}  // namespace

/// @test
/// A sequence that says it has more elements than there are bytes is refused.
/// @requirements(SEN-1052)
TEST(ReceivedValue, ofASequenceHasNoMoreElementsThanItsBytes)
{
  constexpr uint32_t many = 32U * 1024U * 1024U;
  constexpr std::size_t few = 4096U;
  for (const uint32_t count: {5U, many, std::numeric_limits<uint32_t>::max()})
  {
    expectRefused<test_io::AircraftVisitedAirports>(makeBytes(count, 16U));
    expectRefused<test_io::VisitedAirports>(makeBytes(count, 8U));
    expectRefused<test_io::Codes>(makeBytes(count, 16U));
  }

  const auto bytes = makeBytes(many, 1024U);
  const auto expectSmall = [&](auto value)
  {
    using Value = decltype(value);
    EXPECT_THROW(readNative(bytes, value), std::runtime_error);
    EXPECT_LT(value.capacity(), few);
    sen::Var described;
    EXPECT_THROW(readDescribed<Value>(bytes, described), std::runtime_error);
    EXPECT_LT(described.get<sen::VarList>().capacity(), few);
  };
  expectSmall(test_io::AircraftVisitedAirports {});
  expectSmall(test_io::VisitedAirports {});
  expectSmall(test_io::Codes {});
  expectSmall(test_io::Switches {});

  // as many elements as there are bytes, but each of them takes four
  constexpr uint32_t asManyAsBytes = 4096U;
  test_io::AircraftVisitedAirports lists;
  EXPECT_THROW(readNative(makeBytes(asManyAsBytes, asManyAsBytes), lists), std::runtime_error);
  EXPECT_LE(lists.capacity(), asManyAsBytes / 2U);
}

/// @test
/// A sequence that says it has more elements than its type allows is refused, although the bytes are there.
/// @requirements(SEN-1052)
TEST(ReceivedValue, ofASequenceHasNoMoreElementsThanItsTypeAllows)
{
  expectRead<test_io::BoundedCodes>(makeBytes(4U, 16U), 4U);
  for (const uint32_t count: {5U, 64U})
  {
    expectRefused<test_io::BoundedCodes>(makeBytes(count, 1024U));
    expectRefused<test_io::FlightPilots>(makeBytes(count, 1024U));
  }
}

/// @test
/// Elements without any content take no bytes, so there the number of them alone has a limit.
/// @requirements(SEN-1052)
TEST(ReceivedValue, ofASequenceWithoutBytesHasALimit)
{
  constexpr auto limit = static_cast<uint32_t>(sen::impl::maxElementsWithoutBytes);
  expectRead<test_io::Nothings>(makeBytes(limit, 0U), limit);
  expectRefused<test_io::Nothings>(makeBytes(limit + 1U, 0U));
  expectRefused<test_io::Nothings>(makeBytes(std::numeric_limits<uint32_t>::max(), 0U));
}

/// @test
/// Types without bytes can stand one in the other. The limit counts the elements of the whole value.
/// @requirements(SEN-1052)
TEST(ReceivedValue, ofNestedTypesWithoutBytesHasOneLimit)
{
  const auto nothing = sen::MetaTypeTrait<test_io::Nothing>::meta();
  constexpr std::size_t half = sen::impl::maxElementsWithoutBytes / 2U;

  const auto makeArray = [](const char* name, const sen::ConstTypeHandle<>& element, std::size_t size)
  { return sen::SequenceType::make(sen::SequenceSpec(name, std::string("pkg.") + name, "", element, size, true)); };
  const auto makePair = [](std::size_t level, const sen::ConstTypeHandle<>& member)
  {
    const auto name = "Pair" + std::to_string(level);
    return sen::StructType::make(sen::StructSpec(name, "pkg." + name, "", {{"a", "", member}, {"b", "", member}}));
  };
  const auto read = [](const sen::Type& type)
  {
    const Bytes none;
    sen::InputStream in(sen::makeConstSpan(none));
    sen::Var value;
    sen::impl::readFromStream(value, in, type);
    return value;
  };

  const sen::ConstTypeHandle<> inner = makeArray("Inner", nothing, half);
  EXPECT_EQ(read(*inner).get<sen::VarList>().size(), half);
  EXPECT_THROW(std::ignore = read(*makeArray("Outer", inner, half)), std::runtime_error);

  sen::ConstTypeHandle<> pairs = nothing;
  constexpr std::size_t levels = 40U;
  for (std::size_t i = 0U; i < levels; ++i)
  {
    pairs = makePair(i, pairs);
  }
  EXPECT_THROW(std::ignore = read(*pairs), std::runtime_error);

  // each value holds the name of the member again
  const sen::ConstTypeHandle<> named = sen::StructType::make(
    sen::StructSpec("Named", "pkg.Named", "", {{std::string(sen::impl::maxElementsWithoutBytes, 'n'), "", nothing}}));
  EXPECT_NO_THROW(std::ignore = read(*named));
  EXPECT_THROW(std::ignore = read(*makeArray("ManyNames", named, half)), std::runtime_error);
}

/// @test
/// A long list whose elements have bytes is read, although members without any are in them.
/// @requirements(SEN-1052)
TEST(ReceivedValue, hasAsManyElementsAsItsBytesAllow)
{
  const sen::ConstTypeHandle<> element = sen::StructType::make(sen::StructSpec(
    "Element",
    "pkg.Element",
    "",
    {{"isSet", "", sen::BoolType::get()}, {"nothing", "", sen::MetaTypeTrait<test_io::Nothing>::meta()}}));
  const auto list = sen::SequenceType::make(sen::SequenceSpec("Elements", "pkg.Elements", "", element));

  constexpr uint32_t count = 100000U;
  const auto bytes = makeBytes(count, count);
  sen::InputStream in(sen::makeConstSpan(bytes));
  sen::Var value;
  EXPECT_NO_THROW(sen::impl::readFromStream(value, in, *list));
  EXPECT_EQ(value.get<sen::VarList>().size(), count);
}
