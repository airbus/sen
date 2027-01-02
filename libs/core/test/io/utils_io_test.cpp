// === utils_io_test.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "../support/reader_writer.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/quantity.h"
#include "sen/core/base/span.h"
#include "sen/core/base/static_vector.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/optional_type.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/sequence_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/time_types.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_visitor.h"
#include "sen/core/meta/unit_registry.h"
#include "sen/core/meta/var.h"
#include "sen/core/meta/variant_type.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

SEN_RANGED_QUANTITY(MyQuantity, float32_t, -15.0f, 15.0f)

struct TrivialType
{
  int32_t x;
  int32_t y;
};

inline bool operator==(const TrivialType& lhs, const TrivialType& rhs) { return lhs.x == rhs.x && lhs.y == rhs.y; }

enum Level : uint8_t
{
  low = 0,
  mid = 1,
  high = 2
};

enum PhonePrefixes : int64_t
{
  usa = 1,
  france = 33,
  spain = 34,
  germany = 49
};

namespace
{

/// Types of every kind, for values that fit and values that do not.
struct KindsOfTypes
{
  sen::ConstTypeHandle<sen::StructType> tank =
    sen::StructType::make({"Tank", "pkg.Tank", "", {{"litres", "", sen::UInt32Type::get()}}});
  sen::ConstTypeHandle<sen::SequenceType> tanks = sen::SequenceType::make({"Tanks", "pkg.Tanks", "", tank});
  sen::ConstTypeHandle<sen::EnumType> grade =
    sen::EnumType::make({"Grade", "pkg.Grade", "", {{"plain", 3U, ""}, {"super", 4U, ""}}, sen::UInt8Type::get()});
  sen::ConstTypeHandle<sen::QuantityType> litres =
    sen::QuantityType::make({"Litres", "pkg.Litres", "", sen::Float64Type::get(), std::nullopt, 10.0, 50.0});
  sen::ConstTypeHandle<sen::OptionalType> maybeTank = sen::OptionalType::make({"MaybeTank", "pkg.MaybeTank", "", tank});
  sen::ConstTypeHandle<sen::VariantType> load =
    sen::VariantType::make({"Load", "pkg.Load", "", {{0U, "", sen::UInt32Type::get()}, {1U, "", tank}}});
  sen::ConstTypeHandle<sen::StructType> truck =
    sen::StructType::make({"Truck", "pkg.Truck", "", {{"wheels", "", sen::UInt32Type::get()}, {"tank", "", tank}}});
};

/// What a reader gets of a value that is written as this type.
[[nodiscard]] sen::Var writeAndRead(const sen::Var& value,
                                    const sen::Type& type,
                                    sen::MaybeConstTypeHandle<> originType = std::nullopt)
{
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  sen::impl::writeToStream(value, out, type, originType);

  sen::test::TestReader reader(writer.getBuffer());
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  sen::Var read;
  sen::impl::readFromStream(read, in, type);
  return read;
}

class MockNativeType: public sen::NativeType
{
public:
  MockNativeType(): NativeType(sen::MemberHash(9001)) {}
  [[nodiscard]] std::string_view getName() const noexcept override { return "MockNative"; }
  [[nodiscard]] std::string_view getDescription() const noexcept override { return ""; }
  [[nodiscard]] bool equals(const Type& /*other*/) const noexcept override { return false; }
  void accept(sen::FullTypeVisitor& tv) const override { tv.apply(*this); }
  [[nodiscard]] bool isBounded() const noexcept override { return true; }
};

class MockNumericType: public sen::NumericType
{
public:
  MockNumericType(): NumericType(sen::MemberHash(9002)) {}
  [[nodiscard]] std::string_view getName() const noexcept override { return "MockNumeric"; }
  [[nodiscard]] std::string_view getDescription() const noexcept override { return ""; }
  [[nodiscard]] bool equals(const Type& /*other*/) const noexcept override { return false; }
  void accept(sen::FullTypeVisitor& tv) const override { tv.apply(*this); }
  [[nodiscard]] bool isSigned() const noexcept override { return false; }
  [[nodiscard]] bool hasInfinity() const noexcept override { return false; }
  [[nodiscard]] bool isIEC559() const noexcept override { return false; }
  [[nodiscard]] std::size_t getByteSize() const noexcept override { return 4; }
};

class MockIntegralType: public sen::IntegralType
{
public:
  MockIntegralType(): IntegralType(sen::MemberHash(9003)) {}
  [[nodiscard]] std::string_view getName() const noexcept override { return "MockIntegral"; }
  [[nodiscard]] std::string_view getDescription() const noexcept override { return ""; }
  [[nodiscard]] bool equals(const Type& /*other*/) const noexcept override { return false; }
  void accept(sen::FullTypeVisitor& tv) const override { tv.apply(*this); }
  [[nodiscard]] bool isSigned() const noexcept override { return false; }
  [[nodiscard]] bool hasInfinity() const noexcept override { return false; }
  [[nodiscard]] bool isIEC559() const noexcept override { return false; }
  [[nodiscard]] std::size_t getByteSize() const noexcept override { return 4; }
};

class MockRealType: public sen::RealType
{
public:
  MockRealType(): RealType(sen::MemberHash(9004)) {}
  [[nodiscard]] std::string_view getName() const noexcept override { return "MockReal"; }
  [[nodiscard]] std::string_view getDescription() const noexcept override { return ""; }
  [[nodiscard]] bool equals(const Type& /*other*/) const noexcept override { return false; }
  void accept(sen::FullTypeVisitor& tv) const override { tv.apply(*this); }
  [[nodiscard]] bool isSigned() const noexcept override { return true; }
  [[nodiscard]] bool hasInfinity() const noexcept override { return true; }
  [[nodiscard]] bool isIEC559() const noexcept override { return true; }
  [[nodiscard]] std::size_t getByteSize() const noexcept override { return 4; }
  [[nodiscard]] double getMaxValue() const noexcept override { return 1.0; }
  [[nodiscard]] double getMinValue() const noexcept override { return 0.0; }
  [[nodiscard]] double getEpsilon() const noexcept override { return 0.1; }
};

class MockType: public sen::Type
{
public:
  MockType(): Type(sen::MemberHash(9006)) {}
  [[nodiscard]] std::string_view getName() const noexcept override { return "MockType"; }
  [[nodiscard]] std::string_view getDescription() const noexcept override { return ""; }
  [[nodiscard]] bool equals(const Type& /*other*/) const noexcept override { return false; }
  void accept(sen::FullTypeVisitor& tv) const override { tv.apply(*this); }
  [[nodiscard]] bool isBounded() const noexcept override { return true; }
};

}  // namespace

/// @test
/// Inserts struct fields into a VarMap under their key names with structFieldToVarMap and
/// extracts them back with extractStructFieldFromMap, recovering each field value.
/// @requirements(SEN-1053)
TEST(IOUtils, Structs)
{
  constexpr TrivialType st {132, 332};
  TrivialType st2 {};
  sen::VarMap map;

  EXPECT_TRUE(map.empty());
  sen::impl::structFieldToVarMap("xAxis", st.x, map);
  EXPECT_FALSE(map.empty());

  // check map values;
  for (const auto& [key, var]: map)
  {
    EXPECT_EQ(key, "xAxis");
    EXPECT_EQ(var, st.x);
  }

  sen::impl::extractStructFieldFromMap("xAxis", st2.x, &map);
  EXPECT_EQ(st.x, st2.x);
  EXPECT_NE(st.y, st2.y);

  sen::impl::structFieldToVarMap("yAxis", st.y, map);
  sen::impl::extractStructFieldFromMap("yAxis", st2.y, &map);
  EXPECT_EQ(st.y, st2.y);
}

/// @test
/// Splits a string on a character delimiter: a spaced sentence yields its five words, an absent
/// or NUL delimiter yields the whole string as one piece, and matching is case-sensitive with
/// empty pieces kept at the edges.
/// @requirements(SEN-576)
TEST(IOUtils, splitString)
{
  {
    const std::string string = "hello world this is me";
    std::vector<std::string> expectedVec = {"hello", "world", "this", "is", "me"};

    const auto vec = sen::impl::split(string, ' ');
    EXPECT_EQ(vec.size(), 5);
    EXPECT_EQ(vec, expectedVec);
  }

  // case no delimiter found
  {
    const std::string string = "this is an example string test";
    std::vector<std::string> expectedVec = {"this is an example string test"};

    const auto vec = sen::impl::split(string, 'Y');
    EXPECT_EQ(vec.size(), 1);
    EXPECT_EQ(vec, expectedVec);
  }

  // case-sensitive
  {
    const std::string string = "ZzeezzZzezZ";
    std::vector<std::string> expectedVec = {"", "zeezz", "zez", ""};

    const auto vec = sen::impl::split(string, 'Z');
    EXPECT_EQ(vec.size(), 4);
    EXPECT_EQ(vec, expectedVec);
  }

  // case null char
  {
    const std::string string = "hello world";
    std::vector<std::string> expectedVec = {"hello world\0\0"};  // NOLINT(bugprone-string-literal-with-embedded-nul)

    const auto vec = sen::impl::split(string, '\0');
    EXPECT_EQ(vec.size(), 1);
    EXPECT_EQ(vec, expectedVec);
  }
}

/// @test
/// Converts a two-element float vector to a Var with sequenceToVariant and back with
/// variantToSequence, recovering both elements.
/// @requirements(SEN-1053)
TEST(IOUtils, SequenceToFromVariant)
{
  const std::vector vec {10.2f, 11.1f};
  sen::Var myVar;

  sen::impl::sequenceToVariant(vec, myVar);
  std::vector<float32_t> vec2;
  sen::impl::variantToSequence(myVar, vec2);

  EXPECT_EQ(vec[0], vec2[0]);
  EXPECT_EQ(vec[1], vec2[1]);
}

/// @test
/// Writes a four-element float vector with writeArray and reads it back with readArray into a
/// pre-sized vector, recovering equal contents.
/// @requirements(SEN-1053)
TEST(IOUtils, Array)
{
  const std::vector<float32_t> vec1 {1.2f, 3.4f, 5.6f, 7.8f};
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);

  // write data to out buffer
  sen::impl::writeArray(out, vec1);
  EXPECT_FALSE(writer.getBuffer().empty());

  const auto buff = writer.getBuffer();
  sen::test::TestReader reader(buff);
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));

  // read vector from in buffer
  std::vector<float32_t> vec2;
  vec2.resize(4);

  sen::impl::readArray(in, vec2);
  EXPECT_EQ(vec1, vec2);
}

/// @test
/// Writes a uint32 vector with writeSequence and reads an equal vector back with readSequence.
/// @requirements(SEN-579)
TEST(IOUtils, Sequence)
{
  const std::vector<uint32_t> vec1 {1, 2, 3};
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);

  // write data to out buffer
  sen::impl::writeSequence(out, vec1);
  EXPECT_FALSE(writer.getBuffer().empty());

  const auto buff = writer.getBuffer();
  sen::test::TestReader reader(buff);
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));

  // read vector from in buffer
  std::vector<uint32_t> vec2;
  sen::impl::readSequence(in, vec2);
  EXPECT_EQ(vec1, vec2);
}

/// @test
/// Writes four float sequences back-to-back into one buffer and reads each back in order with
/// readSequence, recovering every sequence intact.
/// @requirements(SEN-579)
TEST(IOUtils, MultipleSequences)
{
  const std::vector<float32_t> vec1 {5.5f, 6.6f, 7.7f, 8.8f, 9.9f};
  const std::vector<float32_t> vec2 {10.5f, 11.4f, 12.3f, 13.2f, 14.1f};
  const std::vector<float32_t> vec3 {-0.324f, -0.842f, 0.99f};
  const std::vector<float32_t> vec4 {3.3f, -3.14f};
  const std::vector vecs {vec1, vec2, vec3, vec4};
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);

  // write data to out buffer
  for (const auto& vec: vecs)
  {
    sen::impl::writeSequence(out, vec);
  }

  const auto buff = writer.getBuffer();
  sen::test::TestReader reader(buff);
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));

  // read vector from in buffer
  for (const auto& vec: vecs)
  {
    std::vector<float32_t> expectedVec;
    sen::impl::readSequence(in, expectedVec);
    EXPECT_EQ(vec, expectedVec);
  }
}

/// @test
/// A bounded sequence refuses more elements than it can hold.
TEST(IOUtils, BoundedSequenceRefusesMoreThanItsLimit)
{
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  sen::impl::writeSequence(out, std::vector<uint32_t> {1, 2, 3, 4});
  sen::impl::writeSequence(out, std::vector<std::string> {"one", "two"});

  sen::test::TestReader reader(writer.getBuffer());
  sen::InputStream numbers(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  sen::StaticVector<uint32_t, 3> threeNumbers;
  EXPECT_THROW(sen::impl::readSequence(numbers, threeNumbers), std::runtime_error);

  sen::InputStream strings(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  std::vector<uint32_t> skipped;
  sen::impl::readSequence(strings, skipped);
  sen::StaticVector<std::string, 1> oneString;
  EXPECT_THROW(sen::impl::readSequence(strings, oneString), std::runtime_error);
}

/// @test
/// A sequence whose data is missing is refused.
TEST(IOUtils, SequenceWithMissingDataIsRefused)
{
  constexpr uint32_t announced = 1000000;
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  out.writeUInt32(announced);

  sen::test::TestReader reader(writer.getBuffer());
  sen::InputStream numbers(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  std::vector<uint32_t> readNumbers;
  EXPECT_THROW(sen::impl::readSequence(numbers, readNumbers), std::runtime_error);
  EXPECT_EQ(readNumbers.capacity(), 0U);

  sen::InputStream strings(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  std::vector<std::string> readStrings;
  EXPECT_THROW(sen::impl::readSequence(strings, readStrings), std::runtime_error);
  EXPECT_LE(readStrings.capacity(), 1U);
}

/// @test
/// A sequence read by its type alone refuses more elements than its limit, and one whose data is missing.
TEST(IOUtils, SequenceReadByItsTypeIsChecked)
{
  constexpr std::size_t limit = 3U;
  constexpr uint32_t announced = 1000000U;
  constexpr std::size_t muchLess = 10000U;
  const auto boundedType =
    sen::SequenceType::make(sen::SequenceSpec("Bounded", "Bounded", "", sen::UInt32Type::get(), limit));
  const auto freeType = sen::SequenceType::make(sen::SequenceSpec("Free", "Free", "", sen::UInt32Type::get()));
  const auto fixedType =
    sen::SequenceType::make(sen::SequenceSpec("Fixed", "Fixed", "", sen::UInt32Type::get(), announced, true));

  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  sen::impl::writeSequence(out, std::vector<uint32_t> {1, 2, 3});
  sen::impl::writeSequence(out, std::vector<uint32_t> {1, 2, 3, 4});

  sen::test::TestReader reader(writer.getBuffer());
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  sen::Var var;
  sen::impl::readFromStream(var, in, *boundedType);
  EXPECT_EQ(var.get<sen::VarList>().size(), limit);
  EXPECT_THROW(sen::impl::readFromStream(var, in, *boundedType), std::runtime_error);

  sen::test::TestWriter sizeWriter;
  sen::OutputStream sizeOut(sizeWriter);
  sizeOut.writeUInt32(announced);
  sen::test::TestReader sizeReader(sizeWriter.getBuffer());
  sen::InputStream sizeOnly(sen::makeConstSpan<uint8_t>(sizeReader.getBuffer()));
  EXPECT_THROW(sen::impl::readFromStream(var, sizeOnly, *freeType), std::runtime_error);
  EXPECT_LT(var.get<sen::VarList>().capacity(), muchLess);

  sen::InputStream nothing(sen::makeConstSpan<uint8_t>(sizeReader.getBuffer()));
  EXPECT_THROW(sen::impl::readFromStream(var, nothing, *fixedType), std::runtime_error);
  EXPECT_LT(var.get<sen::VarList>().capacity(), muchLess);
}

/// @test
/// Round-trips a ranged float quantity through writeQuantity and readQuantity, recovering an
/// equal value.
/// @requirements(SEN-1054)
TEST(IOUtils, Quantities)
{
  const MyQuantity quantity = 4.0f;
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);

  // write data to out buffer
  sen::impl::writeQuantity(out, quantity);
  EXPECT_FALSE(writer.getBuffer().empty());

  const auto buff = writer.getBuffer();
  sen::test::TestReader reader(buff);
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));

  // read vector from in buffer
  MyQuantity expectedQuantity;
  sen::impl::readQuantity(in, expectedQuantity);
  EXPECT_EQ(quantity, expectedQuantity);
}

/// @test
/// Round-trips a uint8-backed and an int64-backed unscoped enum value through writeEnum and
/// readEnum, recovering each enumerator.
/// @requirements(SEN-902)
TEST(IOUtils, Enums)
{
  {
    constexpr Level difficulty = mid;
    sen::test::TestWriter writer;
    sen::OutputStream out(writer);

    // write data to out buffer
    sen::impl::writeEnum(out, difficulty);
    EXPECT_FALSE(writer.getBuffer().empty());

    const auto buff = writer.getBuffer();
    sen::test::TestReader reader(buff);
    sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));

    // read vector from in buffer
    Level expectedDifficulty;
    sen::impl::readEnum(in, expectedDifficulty);
    EXPECT_EQ(difficulty, expectedDifficulty);
  }

  {
    constexpr PhonePrefixes prefix = spain;
    sen::test::TestWriter writer;
    sen::OutputStream out(writer);

    // write data to out buffer
    sen::impl::writeEnum(out, prefix);
    EXPECT_FALSE(writer.getBuffer().empty());

    const auto buff = writer.getBuffer();
    sen::test::TestReader reader(buff);
    sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));

    // read vector from in buffer
    PhonePrefixes expectedPhonePrefix;
    sen::impl::readEnum(in, expectedPhonePrefix);
    EXPECT_EQ(prefix, expectedPhonePrefix);
  }
}

/// @test
/// Reads back a uint32 written with SerializationTraits write through readVariantField,
/// recovering the same value.
/// @requirements(SEN-1053)
TEST(IOUtils, Variants)
{
  uint32_t variantValue = 60U;
  std::variant<std::string, uint32_t, float64_t> variant = variantValue;
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);

  sen::SerializationTraits<uint32_t>::write(out, variantValue);
  EXPECT_FALSE(writer.getBuffer().empty());

  const auto buff = writer.getBuffer();
  sen::test::TestReader reader(buff);
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));

  // read vector from in buffer
  uint32_t expectedVariantValue;
  sen::impl::readVariantField<uint32_t>(in, expectedVariantValue);
  EXPECT_EQ(variantValue, expectedVariantValue);
}

/// @test
/// Adapts enum Vars against an EnumType: a known enumerator string or key succeeds, an unknown
/// string or key reports an error, and with useStrings set a valid key is rewritten to its
/// enumerator name.
/// @requirements(SEN-1053)
TEST(IOUtils, AdaptVariantEnumErrors)
{
  std::optional<sen::ConstTypeHandle<sen::IntegralType>> intTypeHandleOpt;
  for (const auto& nt: sen::getNativeTypes())
  {
    if (auto casted = sen::dynamicTypeHandleCast<const sen::IntegralType>(nt))
    {
      intTypeHandleOpt = casted;
      break;
    }
  }
  ASSERT_TRUE(intTypeHandleOpt.has_value());

  sen::EnumSpec spec("TestEnum", "TestEnum", "", {{"A", 0, ""}, {"B", 1, ""}}, intTypeHandleOpt.value());
  auto enumType = sen::EnumType::make(spec);

  sen::Var varStringA = std::string("A");
  auto res0 = sen::impl::adaptVariant(*enumType, varStringA, std::nullopt, true);
  EXPECT_TRUE(res0.isOk());

  sen::Var varStringC = std::string("C");
  auto res1 = sen::impl::adaptVariant(*enumType, varStringC);
  EXPECT_TRUE(res1.isError());

  sen::Var varKey99 = 99U;
  auto res2 = sen::impl::adaptVariant(*enumType, varKey99);
  EXPECT_TRUE(res2.isError());

  sen::Var varValidKey = 0U;
  auto res3 = sen::impl::adaptVariant(*enumType, varValidKey, std::nullopt, true);
  EXPECT_TRUE(res3.isOk());
  EXPECT_TRUE(varValidKey.holds<std::string>());
  EXPECT_EQ(varValidKey.get<std::string>(), "A");
}

/// @test
/// Reports an error from adaptVariant when a struct-typed Var is not a map and when the map
/// lacks the declared field.
/// @requirements(SEN-1053)
TEST(IOUtils, AdaptVariantStructErrors)
{
  sen::StructSpec spec("TestStruct", "TestStruct", "", {{"field1", "", sen::getNativeTypes()[0]}});
  auto structType = sen::StructType::make(spec);

  sen::Var varNotMap = 42U;
  auto res1 = sen::impl::adaptVariant(*structType, varNotMap);
  EXPECT_TRUE(res1.isError());

  sen::VarMap badMap;
  badMap.try_emplace("wrong_field", 42U);
  sen::Var varBadMap = badMap;
  auto res2 = sen::impl::adaptVariant(*structType, varBadMap);
  EXPECT_TRUE(res2.isError());
}

/// @test
/// Reports an error from adaptVariant for a variant-typed Var with an unknown KeyedVar key, a
/// non-map value, a map missing its type or value entry, or an unknown type name or key, and
/// succeeds for a map naming a valid alternative type.
/// @requirements(SEN-1053)
TEST(IOUtils, AdaptVariantVariantTypeErrors)
{
  sen::VariantSpec spec;
  spec.name = "TestVariant";
  spec.qualifiedName = "TestVariant";
  spec.fields.emplace_back(1, "", sen::getNativeTypes()[0]);
  auto variantType = sen::VariantType::make(spec);

  sen::Var varKeyedInvalid = sen::KeyedVar(99U, std::make_shared<sen::Var>(42U));
  auto resInvalid = sen::impl::adaptVariant(*variantType, varKeyedInvalid);
  EXPECT_TRUE(resInvalid.isError());

  sen::Var varNotMap = 42U;
  auto res1 = sen::impl::adaptVariant(*variantType, varNotMap);
  EXPECT_TRUE(res1.isError());

  sen::VarMap missingTypeMap;
  missingTypeMap.try_emplace("value", 42U);
  sen::Var varMissingType = missingTypeMap;
  auto res2 = sen::impl::adaptVariant(*variantType, varMissingType);
  EXPECT_TRUE(res2.isError());

  sen::VarMap missingValueMap;
  missingValueMap.try_emplace("type", 1U);
  sen::Var varMissingValue = missingValueMap;
  auto res3 = sen::impl::adaptVariant(*variantType, varMissingValue);
  EXPECT_TRUE(res3.isError());

  sen::VarMap invalidTypeStringMap;
  invalidTypeStringMap.try_emplace("type", std::string("InvalidType"));
  invalidTypeStringMap.try_emplace("value", 42U);
  sen::Var varInvalidTypeString = invalidTypeStringMap;
  auto res4 = sen::impl::adaptVariant(*variantType, varInvalidTypeString);
  EXPECT_TRUE(res4.isError());

  sen::VarMap invalidTypeKeyMap;
  invalidTypeKeyMap.try_emplace("type", 99U);
  invalidTypeKeyMap.try_emplace("value", 42U);
  sen::Var varInvalidTypeKey = invalidTypeKeyMap;
  auto res5 = sen::impl::adaptVariant(*variantType, varInvalidTypeKey);
  EXPECT_TRUE(res5.isError());

  sen::VarMap validTypeStringMap;
  validTypeStringMap.try_emplace("type", std::string(sen::getNativeTypes()[0]->getName()));
  validTypeStringMap.try_emplace("value", 42U);
  sen::Var varValidTypeString = validTypeStringMap;
  auto res6 = sen::impl::adaptVariant(*variantType, varValidTypeString);
  EXPECT_TRUE(res6.isOk());
}

/// @test
/// Reports an error from adaptVariant when a sequence-typed Var is not a list, and succeeds for
/// a VarList.
/// @requirements(SEN-1053)
TEST(IOUtils, AdaptVariantSequenceErrors)
{
  sen::SequenceSpec spec("TestSeq", "TestSeq", "", sen::getNativeTypes()[0]);
  auto seqType = sen::SequenceType::make(spec);

  sen::Var varNotList = 42U;
  auto res1 = sen::impl::adaptVariant(*seqType, varNotList);
  EXPECT_TRUE(res1.isError());

  sen::VarList list;
  list.emplace_back(10U);
  sen::Var vList = list;
  auto res2 = sen::impl::adaptVariant(*seqType, vList);
  EXPECT_TRUE(res2.isOk());
}

/// @test
/// Clamps out-of-range quantity Vars to the nearer bound while reporting an error from
/// adaptVariant, and accepts an empty Var.
/// @requirements(SEN-1053)
TEST(IOUtils, AdaptVariantQuantitySaturation)
{
  std::optional<sen::ConstTypeHandle<sen::RealType>> f64TypeHandleOpt;
  for (const auto& nt: sen::getNativeTypes())
  {
    if (nt->isFloat64Type())
    {
      f64TypeHandleOpt = sen::dynamicTypeHandleCast<const sen::RealType>(nt);
      break;
    }
  }
  ASSERT_TRUE(f64TypeHandleOpt.has_value());

  sen::QuantitySpec spec("TestQ", "TestQ", "", f64TypeHandleOpt.value(), std::nullopt, -10.0, 10.0);
  auto quantityType = sen::QuantityType::make(spec);

  sen::Var varLarge = 20.0;
  auto res1 = sen::impl::adaptVariant(*quantityType, varLarge);
  EXPECT_TRUE(res1.isError());
  EXPECT_DOUBLE_EQ(varLarge.getCopyAs<double>(), 10.0);

  sen::Var varSmall = -20.0;
  auto res2 = sen::impl::adaptVariant(*quantityType, varSmall);
  EXPECT_TRUE(res2.isError());
  EXPECT_DOUBLE_EQ(varSmall.getCopyAs<double>(), -10.0);

  sen::Var varEmpty;
  auto res3 = sen::impl::adaptVariant(*quantityType, varEmpty);
  EXPECT_TRUE(res3.isOk());
}

/// @test
/// Computes getSerializedSize for an adapted Var of every native type, completing without
/// throwing.
/// @requirements(SEN-1053)
TEST(IOUtils, SerializedSizeNativeAndEdgeCases)
{
  for (const auto& nt: sen::getNativeTypes())
  {
    sen::Var varVal;
    if (nt->isStringType())
    {
      varVal = std::string("test");
    }
    else if (nt->isBoolType())
    {
      varVal = false;
    }
    else
    {
      varVal = 0U;
      sen::impl::adaptVariant(*nt, varVal);
    }

    uint32_t size = sen::impl::getSerializedSize(varVal, &*nt);
    EXPECT_GE(size, 0U);
  }
}

/// @test
/// Writes nothing to the stream for a VoidType Var, reads back an empty Var, and reports a
/// serialized size of zero.
/// @requirements(SEN-1053)
TEST(IOUtils, VoidTypeStreamsAndSizes)
{
  auto voidType = sen::VoidType::get();
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  sen::Var voidVar;

  sen::impl::writeToStream(voidVar, out, *voidType);
  EXPECT_TRUE(writer.getBuffer().empty());

  sen::test::TestReader reader(writer.getBuffer());
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  sen::Var readVar;
  sen::impl::readFromStream(readVar, in, *voidType);
  EXPECT_TRUE(readVar.isEmpty());

  uint32_t voidSize = sen::impl::getSerializedSize(voidVar, &*voidType);
  EXPECT_EQ(voidSize, 0U);
}

/// @test
/// Matches a variant alternative by its qualified type name in adaptVariant, and reports an
/// error for a KeyedVar whose key is not a declared alternative.
/// @requirements(SEN-1053)
TEST(IOUtils, VariantAdvancedLogic)
{
  sen::StructSpec fieldStructSpec("MyCustomStruct", "org.sen.MyCustomStruct", "", {});
  auto customFieldType = sen::StructType::make(fieldStructSpec);

  sen::VariantSpec spec;
  spec.name = "MyVar";
  spec.qualifiedName = "org.sen.MyVar";
  spec.fields.emplace_back(42, "desc", customFieldType);
  auto vType = sen::VariantType::make(spec);

  sen::VarMap map;
  map["type"] = std::string("org.sen.MyCustomStruct");
  map["value"] = sen::VarMap {};
  sen::Var v = map;
  EXPECT_TRUE(sen::impl::adaptVariant(*vType, v).isOk());

  sen::Var kv = sen::KeyedVar(999, std::make_shared<sen::Var>(sen::VarMap {}));
  auto res = sen::impl::adaptVariant(*vType, kv);
  EXPECT_TRUE(res.isError());
}

/// @test
/// Computes serialized sizes recursively: a one-uint32 struct is 4 bytes, a sequence of two such
/// structs is 12 bytes with its length prefix, and a Duration sizes above zero.
/// @requirements(SEN-1053)
TEST(IOUtils, RecursiveSizeCalculation)
{
  sen::StructSpec sSpec("S", "S", "", {{"x", "", sen::UInt32Type::get()}});
  auto sType = sen::StructType::make(sSpec);

  sen::VarMap m;
  m["x"] = 100U;
  sen::Var vStruct = m;

  EXPECT_EQ(sen::impl::getSerializedSize(vStruct, &*sType), 4U);

  sen::SequenceSpec seqSpec("Seq", "Seq", "", sType);
  auto seqType = sen::SequenceType::make(seqSpec);
  sen::VarList l = {vStruct, vStruct};
  sen::Var vList = l;
  EXPECT_EQ(sen::impl::getSerializedSize(vList, &*seqType), 12U);

  sen::Var vDur = sen::Duration(150);
  EXPECT_GT(sen::impl::getSerializedSize(vDur, &*sen::DurationType::get()), 0U);
}

/// @test
/// Accepts an empty Var against VoidType in adaptVariant and adapts a numeric Var through an
/// AliasType to the aliased float32 representation.
/// @requirements(SEN-1053)
TEST(IOUtils, MetadataTypeEdgeCases)
{
  auto voidType = sen::VoidType::get();
  sen::Var vVoid;
  EXPECT_TRUE(sen::impl::adaptVariant(*voidType, vVoid).isOk());

  auto aliasType = sen::AliasType::make({"Alias", "Alias", "", sen::Float32Type::get()});
  sen::Var vAlias = 5.5;
  EXPECT_TRUE(sen::impl::adaptVariant(*aliasType, vAlias).isOk());
  EXPECT_TRUE(vAlias.holds<float32_t>());
}

/// @test
/// Writes a default zero value when an empty Var is streamed as an Int32Type, leaving four bytes
/// in the buffer with the first byte zero.
/// @requirements(SEN-1053)
TEST(IOUtils, StreamWriterDefaults)
{
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  const sen::Var empty;

  sen::impl::writeToStream(empty, out, *sen::Int32Type::get());

  const auto buffer = writer.getBuffer();
  EXPECT_EQ(buffer.size(), 4U);
  EXPECT_EQ(buffer[0], 0);
}

/// @test
/// Reports a serialized size of two bytes for an engaged optional of a uint8 and four bytes for
/// a float32 quantity.
/// @requirements(SEN-1053)
TEST(IOUtils, SizeOptionalAndQuantity)
{
  auto optType = sen::OptionalType::make({"O", "O", "", sen::UInt8Type::get()});
  sen::Var vPresent = 5U;
  EXPECT_EQ(sen::impl::getSerializedSize(vPresent, &*optType), 2U);

  sen::QuantitySpec qSpec("Q", "Q", "", sen::Float32Type::get());
  auto qType = sen::QuantityType::make(qSpec);
  sen::Var vQ = 1.0f;
  EXPECT_EQ(sen::impl::getSerializedSize(vQ, &*qType), 4U);
}

/// @test
/// Throws from writeToStream, readFromStream, and getSerializedSize when the metadata type is a
/// ClassType.
/// @requirements(SEN-1053)
TEST(IOUtils, ClassTypeUnhandled)
{
  sen::ClassSpec cSpec;
  cSpec.name = "TestClass";
  cSpec.qualifiedName = "org.test.TestClass";
  auto cType = sen::ClassType::make(cSpec);

  sen::Var v;
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);

  EXPECT_ANY_THROW(sen::impl::writeToStream(v, out, *cType));

  sen::test::TestReader reader(writer.getBuffer());
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  EXPECT_ANY_THROW(sen::impl::readFromStream(v, in, *cType));

  EXPECT_ANY_THROW(std::ignore = sen::impl::getSerializedSize(v, &*cType));
}

/// @test
/// Throws from readFromStream when the stream carries a variant key that matches no declared
/// alternative.
/// @requirements(SEN-1053)
TEST(IOUtils, VariantStreamBadKey)
{
  sen::VariantSpec vSpec;
  vSpec.name = "V";
  vSpec.qualifiedName = "org.test.V";
  vSpec.fields.emplace_back(1, "", sen::BoolType::get());
  auto vType = sen::VariantType::make(vSpec);

  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  out.writeUInt32(99);
  out.writeBool(true);

  sen::test::TestReader reader(writer.getBuffer());
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  sen::Var v;

  EXPECT_ANY_THROW(sen::impl::readFromStream(v, in, *vType));
}

/// @test
/// Writes a variant Var given in VarMap form with type and value entries, emitting the four-byte
/// key and one-byte bool payload.
/// @requirements(SEN-1053)
TEST(IOUtils, VariantStreamMapWrite)
{
  sen::VariantSpec vSpec;
  vSpec.name = "V";
  vSpec.qualifiedName = "org.test.V";
  vSpec.fields.emplace_back(1, "", sen::BoolType::get());
  auto vType = sen::VariantType::make(vSpec);

  sen::VarMap map;
  map["type"] = 1U;
  map["value"] = true;
  sen::Var v = map;

  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  EXPECT_NO_THROW(sen::impl::writeToStream(v, out, *vType));

  EXPECT_EQ(writer.getBuffer().size(), 5U);
}

/// @test
/// Omits the length prefix when streaming a fixed-size sequence, writing exactly the two payload
/// bytes and reading back both elements.
/// @requirements(SEN-1053)
TEST(IOUtils, SequenceFixedSize)
{
  sen::SequenceSpec sSpec("Seq", "Seq", "", sen::UInt8Type::get(), 2, true);
  auto seqType = sen::SequenceType::make(sSpec);

  sen::VarList lst = {sen::Var(10U), sen::Var(20U)};
  sen::Var v = lst;

  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  sen::impl::writeToStream(v, out, *seqType);

  EXPECT_EQ(writer.getBuffer().size(), 2U);

  sen::test::TestReader reader(writer.getBuffer());
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  sen::Var vRead;
  sen::impl::readFromStream(vRead, in, *seqType);
  EXPECT_EQ(vRead.get<sen::VarList>().size(), 2U);
}

/// @test
/// Reports an error from adaptVariant when every quantity field of a struct and every element of
/// a sequence is out of bounds.
/// @requirements(SEN-1053)
TEST(IOUtils, AdaptVariantMultipleErrors)
{
  sen::QuantitySpec qSpec("BoundQ", "BoundQ", "", sen::Float32Type::get(), std::nullopt, 0.0f, 10.0f);
  auto qType = sen::QuantityType::make(qSpec);

  sen::StructSpec structSpec("MultiErrStruct", "MultiErrStruct", "", {{"f1", "", qType}, {"f2", "", qType}});
  auto sType = sen::StructType::make(structSpec);

  sen::VarMap m;
  m["f1"] = 20.0f;
  m["f2"] = 30.0f;
  sen::Var vStruct = m;

  auto resStruct = sen::impl::adaptVariant(*sType, vStruct);
  EXPECT_TRUE(resStruct.isError());

  sen::SequenceSpec seqSpec("MultiErrSeq", "MultiErrSeq", "", qType);
  auto seqType = sen::SequenceType::make(seqSpec);

  sen::VarList l;
  l.emplace_back(20.0f);
  l.emplace_back(30.0f);
  sen::Var vSeq = l;

  auto resSeq = sen::impl::adaptVariant(*seqType, vSeq);
  EXPECT_TRUE(resSeq.isError());
}

/// @test
/// Writes a Duration Var through writeToStream with the DurationType, leaving a non-empty buffer.
/// @requirements(SEN-1053)
TEST(IOUtils, StreamWriterDuration)
{
  const sen::Duration dur(5000);
  const sen::Var vDur = dur;
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);

  EXPECT_NO_THROW(sen::impl::writeToStream(vDur, out, *sen::DurationType::get()));
  EXPECT_FALSE(writer.getBuffer().empty());
}

/// @test
/// Reports serialized sizes through metadata: one byte for a uint8-backed enum, four for an
/// aliased uint32, and a positive size for a variant holding a KeyedVar.
/// @requirements(SEN-1053)
TEST(IOUtils, SerializedSizeAdvancedTypes)
{
  sen::EnumSpec eSpec("SizeEnum", "SizeEnum", "", {{"A", 1, ""}}, sen::UInt8Type::get());
  auto eType = sen::EnumType::make(eSpec);
  sen::Var vEnum = 1U;
  EXPECT_EQ(sen::impl::getSerializedSize(vEnum, &*eType), 1U);

  auto aType = sen::AliasType::make({"SizeAlias", "SizeAlias", "", sen::UInt32Type::get()});
  sen::Var vAlias = 42U;
  EXPECT_EQ(sen::impl::getSerializedSize(vAlias, &*aType), 4U);

  sen::VariantSpec vSpec;
  vSpec.name = "SizeVariant";
  vSpec.qualifiedName = "SizeVariant";
  vSpec.fields.emplace_back(1, "", sen::BoolType::get());
  auto vType = sen::VariantType::make(vSpec);

  sen::Var kv = sen::KeyedVar(1U, std::make_shared<sen::Var>(true));
  EXPECT_GT(sen::impl::getSerializedSize(kv, &*vType), 0U);
}

/// @test
/// Reports an error from adaptVariant when both elements of a bounded quantity sequence are out
/// of bounds.
/// @requirements(SEN-1053)
TEST(IOUtils, AdaptVariantBoundedSequenceErrors)
{
  std::optional<sen::ConstTypeHandle<sen::RealType>> f64TypeHandleOpt;
  for (const auto& nt: sen::getNativeTypes())
  {
    if (nt->isFloat64Type())
    {
      f64TypeHandleOpt = sen::dynamicTypeHandleCast<const sen::RealType>(nt);
      break;
    }
  }
  ASSERT_TRUE(f64TypeHandleOpt.has_value());

  sen::QuantitySpec qSpec("BoundQ", "BoundQ", "", f64TypeHandleOpt.value(), std::nullopt, 0.0, 10.0);
  auto qType = sen::QuantityType::make(qSpec);

  sen::SequenceSpec seqSpec("MultiErrSeqBounded", "MultiErrSeqBounded", "", qType, 2, true);
  auto seqType = sen::SequenceType::make(seqSpec);

  sen::VarList l;
  l.emplace_back(20.0);
  l.emplace_back(30.0);
  sen::Var vSeq = l;

  auto resSeq = sen::impl::adaptVariant(*seqType, vSeq);
  EXPECT_TRUE(resSeq.isError());
}

/// @test
/// Aborts when adaptVariant is handed a mock NumericType, IntegralType, or RealType outside the
/// handled native set.
/// @requirements(SEN-1053)
TEST(IOUtils, BaseTypeUnhandledPaths_Death)
{
  const MockNumericType mockNumeric;
  const MockIntegralType mockIntegral;
  const MockRealType mockReal;
  sen::Var var = 0U;

  EXPECT_DEATH(std::ignore = sen::impl::adaptVariant(mockNumeric, var), "");
  EXPECT_DEATH(std::ignore = sen::impl::adaptVariant(mockIntegral, var), "");
  EXPECT_DEATH(std::ignore = sen::impl::adaptVariant(mockReal, var), "");
}

/// @test
/// Throws from writeToStream, readFromStream, and getSerializedSize when handed mock base types
/// outside the handled native set.
/// @requirements(SEN-1053)
TEST(IOUtils, BaseTypeUnhandledPaths_Throws)
{
  MockType mockType;
  MockNativeType mockNative;
  MockNumericType mockNumeric;
  MockIntegralType mockIntegral;
  MockRealType mockReal;

  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  sen::Var var;

  EXPECT_ANY_THROW(sen::impl::writeToStream(var, out, mockType));
  EXPECT_ANY_THROW(sen::impl::writeToStream(var, out, mockNative));

  const auto buff = writer.getBuffer();
  sen::test::TestReader reader(buff);
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));

  EXPECT_ANY_THROW(sen::impl::readFromStream(var, in, mockType));
  EXPECT_ANY_THROW(sen::impl::readFromStream(var, in, mockNative));
  EXPECT_ANY_THROW(sen::impl::readFromStream(var, in, mockNumeric));
  EXPECT_ANY_THROW(sen::impl::readFromStream(var, in, mockIntegral));
  EXPECT_ANY_THROW(sen::impl::readFromStream(var, in, mockReal));

  EXPECT_ANY_THROW(std::ignore = sen::impl::getSerializedSize(var, &mockType));
  EXPECT_ANY_THROW(std::ignore = sen::impl::getSerializedSize(var, &mockNative));
  EXPECT_ANY_THROW(std::ignore = sen::impl::getSerializedSize(var, &mockNumeric));
  EXPECT_ANY_THROW(std::ignore = sen::impl::getSerializedSize(var, &mockIntegral));
  EXPECT_ANY_THROW(std::ignore = sen::impl::getSerializedSize(var, &mockReal));
}

/// @test
/// Writes an empty Var through writeToStream for every native type plus DurationType and
/// TimestampType without throwing.
/// @requirements(SEN-1053)
TEST(IOUtils, WriteNativeMonostateAllTypes)
{
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);

  for (const auto& nt: sen::getNativeTypes())
  {
    sen::Var emptyVar;
    EXPECT_NO_THROW(sen::impl::writeToStream(emptyVar, out, *nt));
  }

  sen::Var emptyDur;
  EXPECT_NO_THROW(sen::impl::writeToStream(emptyDur, out, *sen::DurationType::get()));

  sen::Var emptyTs;
  EXPECT_NO_THROW(sen::impl::writeToStream(emptyTs, out, *sen::TimestampType::get()));
}

/// @test
/// Writes only the four-byte length prefix when writeSequence receives an empty vector.
/// @requirements(SEN-1053)
TEST(IOUtils, EmptySequenceWrite)
{
  sen::test::TestWriter writer;
  sen::OutputStream out(writer);

  const std::vector<uint32_t> emptyVec;
  EXPECT_NO_THROW(sen::impl::writeSequence(out, emptyVec));

  EXPECT_EQ(writer.getBuffer().size(), 4U);
}

/// @test
/// Fills a missing optional struct field with monostate during adaptVariant, while a map missing
/// the mandatory field reports an error.
/// @requirements(SEN-1053)
TEST(IOUtils, AdaptVariantOptionalStructFields)
{
  auto optType = sen::OptionalType::make({"MaybeInt", "MaybeInt", "", sen::Int32Type::get()});
  sen::StructSpec spec(
    "OptStruct", "OptStruct", "", {{"mandatory", "", sen::Int32Type::get()}, {"optionalField", "", optType}});
  auto structType = sen::StructType::make(spec);

  sen::VarMap map1;
  map1["mandatory"] = 10;
  sen::Var var1 = map1;
  auto res1 = sen::impl::adaptVariant(*structType, var1);
  EXPECT_TRUE(res1.isOk());
  EXPECT_TRUE(var1.get<sen::VarMap>()["optionalField"].holds<std::monostate>());

  sen::VarMap map2;
  map2["optionalField"] = 10;
  sen::Var var2 = map2;
  auto res2 = sen::impl::adaptVariant(*structType, var2);
  EXPECT_TRUE(res2.isError());
}

/// @test
/// Adapts empty maps and lists against optional types: for optional numerics and strings the Var
/// becomes empty, while for an optional struct or sequence it keeps the map or list shape.
/// @requirements(SEN-1053)
TEST(IOUtils, AdaptVariantOptionalEmpty)
{
  auto optIntType = sen::OptionalType::make({"OptInt", "OptInt", "", sen::Int32Type::get()});
  sen::Var varMapInt = sen::VarMap {};
  EXPECT_TRUE(sen::impl::adaptVariant(*optIntType, varMapInt).isOk());
  EXPECT_TRUE(varMapInt.isEmpty());

  auto optStrType = sen::OptionalType::make({"OptStr", "OptStr", "", sen::StringType::get()});
  sen::Var varListStr = sen::VarList {};
  EXPECT_TRUE(sen::impl::adaptVariant(*optStrType, varListStr).isOk());
  EXPECT_TRUE(varListStr.isEmpty());

  sen::StructSpec emptyStructSpec("EmptyStr", "EmptyStr", "", {});
  auto emptyStructType = sen::StructType::make(emptyStructSpec);
  auto optEmptyStruct = sen::OptionalType::make({"OptStrType", "OptStrType", "", emptyStructType});
  sen::Var varStructMap = sen::VarMap {};
  EXPECT_TRUE(sen::impl::adaptVariant(*optEmptyStruct, varStructMap).isOk());
  EXPECT_TRUE(varStructMap.holds<sen::VarMap>());

  sen::SequenceSpec seqSpec("OptSeq", "OptSeq", "", sen::Float32Type::get());
  auto seqType = sen::SequenceType::make(seqSpec);
  auto optSeq = sen::OptionalType::make({"OptSeqType", "OptSeqType", "", seqType});
  sen::Var varSeqList = sen::VarList {};
  EXPECT_TRUE(sen::impl::adaptVariant(*optSeq, varSeqList).isOk());
  EXPECT_TRUE(varSeqList.holds<sen::VarList>());
}

/// @test
/// Falls back during adaptVariant for non-optional types: an empty map becomes int32 zero or the
/// string "{}", and an empty list becomes bool false.
/// @requirements(SEN-1053)
TEST(IOUtils, AdaptVariantFallback)
{
  sen::Var varMapInt = sen::VarMap {};
  EXPECT_TRUE(sen::impl::adaptVariant(*sen::Int32Type::get(), varMapInt).isOk());
  EXPECT_EQ(varMapInt.getCopyAs<int32_t>(), 0);

  sen::Var varMapStr = sen::VarMap {};
  EXPECT_TRUE(sen::impl::adaptVariant(*sen::StringType::get(), varMapStr).isOk());
  EXPECT_EQ(varMapStr.getCopyAs<std::string>(), "{}");

  sen::Var varListBool = sen::VarList {};
  EXPECT_TRUE(sen::impl::adaptVariant(*sen::BoolType::get(), varListBool).isOk());
  EXPECT_EQ(varListBool.getCopyAs<bool>(), false);
}

/// @test
/// Pads missing elements when streaming a fixed-size struct sequence and truncates elements past maxSize
/// on a bounded sequence.
/// @requirements(SEN-1053)
TEST(IOUtils, SequenceFixedSizePadding)
{
  auto sType = sen::StructType::make({"S", "S", "", {{"x", "", sen::UInt32Type::get()}}});
  auto fixedSeqType = sen::SequenceType::make({"FixedSeq", "FixedSeq", "", sType, 3, true});

  sen::VariantSpec vSpec;
  vSpec.name = "V";
  vSpec.qualifiedName = "org.test.V";
  vSpec.fields.emplace_back(0U, "", sen::UInt32Type::get());
  vSpec.fields.emplace_back(1U, "", fixedSeqType);
  auto vType = sen::VariantType::make(vSpec);

  sen::VarMap map;
  map["type"] = std::string("FixedSeq");
  map["value"] = sen::VarList {};
  sen::Var v = map;

  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  EXPECT_NO_THROW(sen::impl::writeToStream(v, out, *vType));

  sen::test::TestReader reader(writer.getBuffer());
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
  sen::Var vRead;
  sen::impl::readFromStream(vRead, in, *vType);

  const auto& [key, payload] = vRead.get<sen::KeyedVar>();
  EXPECT_EQ(key, 1U);
  const auto& elems = payload->get<sen::VarList>();
  ASSERT_EQ(elems.size(), 3U);
  EXPECT_EQ(elems[0].get<sen::VarMap>().at("x").getCopyAs<uint32_t>(), 0U);
  EXPECT_EQ(elems[2].get<sen::VarMap>().at("x").getCopyAs<uint32_t>(), 0U);

  auto boundedSeqType = sen::SequenceType::make({"BoundedSeq", "BoundedSeq", "", sen::UInt32Type::get(), 2, false});
  sen::test::TestWriter boundedWriter;
  sen::OutputStream boundedOut(boundedWriter);
  sen::Var overfull = sen::VarList {sen::Var(1U), sen::Var(2U), sen::Var(3U)};
  EXPECT_NO_THROW(sen::impl::writeToStream(overfull, boundedOut, *boundedSeqType));

  sen::test::TestReader boundedReader(boundedWriter.getBuffer());
  sen::InputStream boundedIn(sen::makeConstSpan<uint8_t>(boundedReader.getBuffer()));
  sen::Var boundedRead;
  sen::impl::readFromStream(boundedRead, boundedIn, *boundedSeqType);
  EXPECT_EQ(boundedRead.get<sen::VarList>().size(), 2U);
}

/// @test
/// A value of an earlier version of a type is written in the later one. A quantity that has no unit in both is written
/// as it is, and so is a plain number that is optional in one of them. An enumerator goes by its name.
/// @requirements(SEN-1053)
TEST(IOUtils, AValueOfAnotherVersionOfItsTypeIsAdapted)
{
  const auto writeAndRead = [](const sen::Var& value, const sen::Type& type, sen::MaybeConstTypeHandle<> originType)
  {
    sen::test::TestWriter writer;
    sen::OutputStream out(writer);
    sen::impl::writeToStream(value, out, type, std::move(originType));

    sen::test::TestReader reader(writer.getBuffer());
    sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));
    sen::Var read;
    sen::impl::readFromStream(read, in, type);
    return read;
  };
  const auto before = sen::QuantityType::make({"Litres", "pkg.Litres", "", sen::Float64Type::get()});
  const auto after =
    sen::QuantityType::make({"Litres", "pkg.Litres", "", sen::Float64Type::get(), std::nullopt, 10.0, 50.0});
  const auto maybeNumber = sen::OptionalType::make({"MaybeNumber", "pkg.MaybeNumber", "", sen::Float64Type::get()});
  EXPECT_EQ(writeAndRead(sen::Var(20.0), *after, before).getCopyAs<float64_t>(), 20.0);
  EXPECT_EQ(writeAndRead(sen::Var(20.0), *after, maybeNumber).getCopyAs<float64_t>(), 20.0);

  const auto metre = sen::UnitRegistry::get().searchUnitByAbbreviation("m");
  ASSERT_TRUE(metre.has_value());
  const auto metres = sen::QuantityType::make({"Metres", "pkg.Metres", "", sen::Float64Type::get(), metre});
  EXPECT_ANY_THROW(std::ignore = writeAndRead(sen::Var(20.0), *after, metres));

  // on the way to the SI unit and back, 7 feet would become 6
  for (const auto* abbreviation: {"ft", "deg", "kn"})
  {
    const auto unit = sen::UnitRegistry::get().searchUnitByAbbreviation(abbreviation);
    ASSERT_TRUE(unit.has_value());
    const auto wholeBefore = sen::QuantityType::make({"Whole", "pkg.Whole", "", sen::UInt16Type::get(), unit});
    const auto wholeAfter =
      sen::QuantityType::make({"Whole", "pkg.Whole", "", sen::UInt16Type::get(), unit, 0.0, 1000.0});
    for (uint32_t number = 0U; number <= 1000U; ++number)
    {
      EXPECT_EQ(writeAndRead(sen::Var(number), *wholeAfter, wholeBefore).getCopyAs<uint32_t>(), number) << abbreviation;
    }
  }

  // a whole number is rounded after a conversion, not cut
  const auto makeWhole = [](const char* abbreviation)
  {
    const auto unit = sen::UnitRegistry::get().searchUnitByAbbreviation(abbreviation);
    return sen::QuantityType::make({"Whole", "pkg.Whole", "", sen::Int32Type::get(), unit});
  };
  EXPECT_EQ(writeAndRead(sen::Var(401), *makeWhole("mm"), makeWhole("cm")).getCopyAs<int32_t>(), 4010);
  EXPECT_EQ(writeAndRead(sen::Var(290), *makeWhole("cm"), makeWhole("mm")).getCopyAs<int32_t>(), 29);
  EXPECT_EQ(writeAndRead(sen::Var(6), *makeWhole("m"), makeWhole("ft")).getCopyAs<int32_t>(), 2);
  EXPECT_EQ(writeAndRead(sen::Var(-6), *makeWhole("m"), makeWhole("ft")).getCopyAs<int32_t>(), -2);

  const auto gradeBefore = sen::EnumType::make(
    {"Grade", "pkg.Grade", "", {{"diesel", 3U, ""}, {"plain", 4U, ""}, {"super", 5U, ""}}, sen::UInt8Type::get()});
  const auto gradeAfter =
    sen::EnumType::make({"Grade", "pkg.Grade", "", {{"plain", 3U, ""}, {"super", 4U, ""}}, sen::UInt8Type::get()});
  EXPECT_EQ(writeAndRead(sen::Var(4U), *gradeAfter, gradeBefore).getCopyAs<uint32_t>(), 3U);
  EXPECT_EQ(writeAndRead(sen::Var(3U), *sen::StringType::get(), gradeBefore).get<std::string>(), "diesel");
  EXPECT_EQ(writeAndRead(sen::Var(9U), *sen::StringType::get(), gradeBefore).get<std::string>(), "9");
  const sen::Var name = std::string("diesel");
  EXPECT_EQ(writeAndRead(name, *sen::StringType::get(), gradeBefore).get<std::string>(), "diesel");
}

/// @test
/// Writes default values through writeToStream when given an empty Var for inherited structs, enums, ranged quantities,
/// fixed-size sequences, and variants.
/// @requirements(SEN-1053)
TEST(IOUtils, StreamWriterCustomDefaults)
{
  auto baseType = sen::StructType::make({"Base", "Base", "", {{"a", "", sen::Int32Type::get()}}});
  auto childType = sen::StructType::make({"Child", "Child", "", {{"b", "", sen::Int32Type::get()}}, baseType});
  auto enumType = sen::EnumType::make({"E", "E", "", {{"first", 5U, ""}, {"second", 8U, ""}}, sen::Int16Type::get()});
  auto qtyType = sen::QuantityType::make({"Q", "Q", "", sen::Float64Type::get(), std::nullopt, 10.0, 50.0});
  auto fixedArrType = sen::SequenceType::make({"Arr", "Arr", "", qtyType, 2, true});

  sen::VariantSpec vSpec;
  vSpec.name = "V";
  vSpec.qualifiedName = "org.test.V";
  vSpec.fields.emplace_back(2U, "", childType);
  auto vType = sen::VariantType::make(vSpec);

  sen::test::TestWriter writer;
  sen::OutputStream out(writer);
  const sen::Var empty;

  EXPECT_NO_THROW(sen::impl::writeToStream(empty, out, *enumType));
  EXPECT_NO_THROW(sen::impl::writeToStream(sen::Var {std::string()}, out, *enumType));
  EXPECT_NO_THROW(sen::impl::writeToStream(empty, out, *fixedArrType));
  EXPECT_NO_THROW(sen::impl::writeToStream(empty, out, *vType));

  sen::test::TestReader reader(writer.getBuffer());
  sen::InputStream in(sen::makeConstSpan<uint8_t>(reader.getBuffer()));

  sen::Var readEnumEmpty;
  sen::impl::readFromStream(readEnumEmpty, in, *enumType);
  EXPECT_EQ(readEnumEmpty.getCopyAs<int16_t>(), 5);

  sen::Var readEnumWithoutName;
  sen::impl::readFromStream(readEnumWithoutName, in, *enumType);
  EXPECT_EQ(readEnumWithoutName.getCopyAs<int16_t>(), 5);

  sen::Var readArr;
  sen::impl::readFromStream(readArr, in, *fixedArrType);
  const auto& arrList = readArr.get<sen::VarList>();
  ASSERT_EQ(arrList.size(), 2U);
  EXPECT_DOUBLE_EQ(arrList[0].getCopyAs<float64_t>(), 10.0);
  EXPECT_DOUBLE_EQ(arrList[1].getCopyAs<float64_t>(), 10.0);

  sen::Var readVar;
  sen::impl::readFromStream(readVar, in, *vType);
  const auto& [key, payload] = readVar.get<sen::KeyedVar>();
  EXPECT_EQ(key, 2U);
  EXPECT_EQ(payload->get<sen::VarMap>().at("a").getCopyAs<int32_t>(), 0);
  EXPECT_EQ(payload->get<sen::VarMap>().at("b").getCopyAs<int32_t>(), 0);
}

/// @test
/// A value of another kind than its type needs is refused, and nothing of it is written. A default in its place would
/// overwrite what the reader has.
/// @requirements(SEN-1053)
TEST(IOUtils, aValueOfAnotherKindIsNotWritten)
{
  const KindsOfTypes types;
  const sen::Var number = 5U;
  const sen::Var text = std::string("super");
  const sen::Var list = sen::VarList {sen::Var(1U)};
  const sen::Var map = sen::VarMap {{"other", sen::Var(1U)}};
  const auto keyed = [](uint32_t key, const sen::Var& value)
  { return sen::Var(sen::KeyedVar(key, std::make_shared<sen::Var>(value))); };
  const auto named = [](const std::string& type, const sen::Var& value)
  { return sen::Var(sen::VarMap {{"type", sen::Var(type)}, {"value", value}}); };

  const std::vector<std::tuple<std::string, sen::Var, const sen::Type*>> cases {
    {"a number for a structure", number, &*types.tank},
    {"a text for a structure", text, &*types.tank},
    {"a list for a structure", list, &*types.tank},
    {"a number for a list", number, &*types.tanks},
    {"a structure for a list", map, &*types.tanks},
    {"a number for a variant", number, &*types.load},
    {"a structure for a variant", map, &*types.load},
    {"an unknown key of a variant", keyed(7U, number), &*types.load},
    {"an unknown type of a variant", named("pkg.Other", number), &*types.load},
    {"an unknown type number of a variant", sen::Var(sen::VarMap {{"type", sen::Var(7U)}}), &*types.load},
    {"a structure for a number", map, &*sen::UInt32Type::get()},
    {"a list for a number", list, &*sen::Float32Type::get()},
    {"a structure for a yes or no", map, &*sen::BoolType::get()},
    {"a structure for a duration", map, &*sen::DurationType::get()},
    {"a structure for a quantity", map, &*types.litres},
    {"a structure for an enumeration", map, &*types.grade},
    {"an unknown enumerator", sen::Var(std::string("diesel")), &*types.grade},
    {"a text that is no number", text, &*sen::UInt32Type::get()},
    {"a number inside an optional", number, &*types.maybeTank},
    {"a number inside a list", sen::Var(sen::VarList {map, number}), &*types.tanks},
    {"a number inside a variant", keyed(1U, number), &*types.load},
    {"a number inside a structure", sen::Var(sen::VarMap {{"tank", number}}), &*types.truck},
  };
  for (const auto& [what, value, type]: cases)
  {
    sen::test::TestWriter writer;
    sen::OutputStream out(writer);
    EXPECT_ANY_THROW(sen::impl::writeToStream(value, out, *type)) << what;
    EXPECT_TRUE(writer.getBuffer().empty()) << what;
  }
}

/// @test
/// A value that is only cut is still written: a quantity to its limit, and a number to what the type can hold. A field
/// that the value lacks is written as its default.
/// @requirements(SEN-1053)
TEST(IOUtils, aValueThatIsCutIsStillWritten)
{
  const KindsOfTypes types;
  EXPECT_EQ(writeAndRead(sen::Var(80.0), *types.litres).getCopyAs<float64_t>(), 50.0);
  EXPECT_EQ(writeAndRead(sen::Var(1.0), *types.litres).getCopyAs<float64_t>(), 10.0);
  EXPECT_EQ(writeAndRead(sen::Var(300U), *sen::UInt8Type::get()).getCopyAs<uint32_t>(), 255U);

  const auto truck = writeAndRead(sen::Var(sen::VarMap {{"wheels", sen::Var(6U)}}), *types.truck).get<sen::VarMap>();
  EXPECT_EQ(truck.at("wheels").getCopyAs<uint32_t>(), 6U);
  EXPECT_EQ(truck.at("tank").get<sen::VarMap>().at("litres").getCopyAs<uint32_t>(), 0U);
}

/// @test
/// An empty map or list stands for no value, and the default of any type is written.
/// @requirements(SEN-1053)
TEST(IOUtils, anEmptyMapOrListIsWrittenAsTheDefault)
{
  const KindsOfTypes types;
  for (const auto& empty: {sen::Var(sen::VarMap {}), sen::Var(sen::VarList {})})
  {
    EXPECT_EQ(writeAndRead(empty, *types.tank).get<sen::VarMap>().at("litres").getCopyAs<uint32_t>(), 0U);
    EXPECT_TRUE(writeAndRead(empty, *types.tanks).get<sen::VarList>().empty());
    EXPECT_EQ(std::get<0>(writeAndRead(empty, *types.load).get<sen::KeyedVar>()), 0U);
    EXPECT_EQ(writeAndRead(empty, *sen::UInt32Type::get()).getCopyAs<uint32_t>(), 0U);
    EXPECT_FALSE(writeAndRead(empty, *sen::BoolType::get()).getCopyAs<bool>());
  }
}

/// @test
/// Between two versions of an enumeration the name counts and not the number. An enumerator that the reader does not
/// have is refused, as its number can stand for another one there. So is a number that no enumerator here has.
/// @requirements(SEN-1053)
TEST(IOUtils, anEnumeratorThatTheReaderDoesNotHaveIsNotWritten)
{
  const KindsOfTypes types;
  const auto here = sen::EnumType::make(
    {"Grade", "pkg.Grade", "", {{"diesel", 3U, ""}, {"plain", 4U, ""}, {"super", 5U, ""}}, sen::UInt8Type::get()});

  EXPECT_EQ(writeAndRead(sen::Var(4U), *types.grade, here).getCopyAs<uint32_t>(), 3U);
  EXPECT_EQ(writeAndRead(sen::Var(5U), *types.grade, here).getCopyAs<uint32_t>(), 4U);
  EXPECT_ANY_THROW(std::ignore = writeAndRead(sen::Var(3U), *types.grade, here));
  EXPECT_ANY_THROW(std::ignore = writeAndRead(sen::Var(9U), *types.grade, here));
  EXPECT_ANY_THROW(std::ignore = writeAndRead(sen::Var(9U), *types.grade, sen::UInt32Type::get()));

  EXPECT_EQ(writeAndRead(sen::Var(3U), *sen::StringType::get(), here).get<std::string>(), "diesel");
  EXPECT_EQ(writeAndRead(sen::Var(9U), *sen::StringType::get(), here).get<std::string>(), "9");
  EXPECT_EQ(writeAndRead(sen::Var(std::string()), *types.grade, sen::StringType::get()).getCopyAs<uint32_t>(), 3U);
}

/// @test
/// An empty optional is refused where the reader needs a value. It stays empty where it does not, and is an empty text.
/// @requirements(SEN-1053)
TEST(IOUtils, anEmptyOptionalIsNotWrittenAsADefault)
{
  const KindsOfTypes types;
  const auto celsius = sen::UnitRegistry::get().searchUnitByAbbreviation("degC");
  const auto kelvin = sen::UnitRegistry::get().searchUnitByAbbreviation("K");
  const auto warmth = sen::QuantityType::make({"Warmth", "pkg.Warmth", "", sen::Float64Type::get(), celsius});
  const auto maybeWarmth = sen::OptionalType::make({"MaybeWarmth", "pkg.MaybeWarmth", "", warmth});
  const auto aliased = sen::AliasType::make({"Perhaps", "pkg.Perhaps", "", maybeWarmth});
  const auto inKelvin = sen::QuantityType::make({"Warmth", "pkg.Warmth", "", sen::Float64Type::get(), kelvin});
  const auto maybeInKelvin = sen::OptionalType::make({"MaybeWarmth", "pkg.MaybeWarmth", "", inKelvin});

  const std::vector<std::pair<const sen::Type*, sen::ConstTypeHandle<>>> cases {
    {&*inKelvin, maybeWarmth}, {&*inKelvin, aliased}, {&*types.tank, types.maybeTank}};
  for (const auto& [there, here]: cases)
  {
    sen::test::TestWriter writer;
    sen::OutputStream out(writer);
    EXPECT_ANY_THROW(sen::impl::writeToStream(sen::Var(), out, *there, here));
    EXPECT_TRUE(writer.getBuffer().empty());
  }

  EXPECT_TRUE(writeAndRead(sen::Var(), *maybeInKelvin, maybeWarmth).isEmpty());
  EXPECT_TRUE(writeAndRead(sen::Var(), *maybeInKelvin, aliased).isEmpty());
  EXPECT_EQ(writeAndRead(sen::Var(), *sen::StringType::get(), types.maybeTank).get<std::string>(), "");
  EXPECT_DOUBLE_EQ(writeAndRead(sen::Var(20.0), *inKelvin, maybeWarmth).getCopyAs<float64_t>(), 293.15);
}

/// @test
/// A number that is optional here is written as the quantity that the reader has.
/// @requirements(SEN-1053)
TEST(IOUtils, anOptionalNumberIsWrittenAsAQuantity)
{
  const KindsOfTypes types;
  const auto maybeNumber = sen::OptionalType::make({"MaybeNumber", "pkg.MaybeNumber", "", sen::Float64Type::get()});
  EXPECT_EQ(writeAndRead(sen::Var(20.0), *types.litres, maybeNumber).getCopyAs<float64_t>(), 20.0);
}
