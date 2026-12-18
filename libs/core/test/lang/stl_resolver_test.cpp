// === stl_resolver_test.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/lang/stl_parser.h"
#include "sen/core/lang/stl_resolver.h"
#include "sen/core/lang/stl_scanner.h"
#include "sen/core/lang/stl_statement.h"
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/strong_alias_type.h"

// google test
#include <gtest/gtest.h>

// std
#include <filesystem>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{

class AStlResolver: public ::testing::Test
{
protected:
  auto createResolver(const std::string& stlFile) -> sen::lang::StlResolver
  {
    parseStlStatements(stlFile);
    return {stlStatements_, resolverContext_, globalContext_};
  }

  auto createResolver(const std::string& stlFile, sen::lang::ResolverContext resolverContext) -> sen::lang::StlResolver
  {
    resolverContext_ = std::move(resolverContext);
    parseStlStatements(stlFile);
    return {stlStatements_, resolverContext_, globalContext_};
  }

  auto createResolver(const std::string& stlFile,
                      sen::lang::ResolverContext resolverContext,
                      sen::lang::TypeSetContext globalContext) -> sen::lang::StlResolver
  {
    resolverContext_ = std::move(resolverContext);
    globalContext_ = std::move(globalContext);
    parseStlStatements(stlFile);
    return {stlStatements_, resolverContext_, globalContext_};
  }

  auto resolve(const std::string& stlFile) -> const sen::lang::TypeSet*
  {
    auto stlResolver {createResolver(stlFile, sen::lang::ResolverContext {}, sen::lang::TypeSetContext {})};
    return stlResolver.resolve({});
  }

  auto resolve(const std::filesystem::path& stlFile) -> const sen::lang::TypeSet*
  {
    return sen::lang::readTypesFile(
      stlFile, {"bin"}, globalContext_, {}, std::filesystem::current_path().string() + "/bin");
  }

private:
  void parseStlStatements(const std::string& program)
  {
    sen::lang::StlScanner scanner {program};
    const auto tokens {scanner.scanTokens()};
    EXPECT_FALSE(tokens.empty());

    sen::lang::StlParser parser {tokens};
    EXPECT_NO_THROW(stlStatements_ = parser.parse());
  }

private:
  std::vector<sen::lang::StlStatement> stlStatements_;
  sen::lang::ResolverContext resolverContext_;
  sen::lang::TypeSetContext globalContext_;
};

/// @test
/// A file declaring a sequence, an enumeration, a struct, an optional, a variant, a quantity, an
/// alias and a class resolves to those types in declaration order.
TEST_F(AStlResolver, CorrectlyResolvesAValidComplexStlFile)
{
  // arrange
  std::filesystem::path stlFileWithComplexDeclarations {"lang/stl/stl_resolver_test/complex_stl_file.stl"};

  // act + assert
  const sen::lang::TypeSet* typeSet {};
  ASSERT_NO_THROW(typeSet = resolve(stlFileWithComplexDeclarations));
  ASSERT_NE(typeSet, nullptr);
  ASSERT_EQ(typeSet->types.size(), 12);
  ASSERT_TRUE(typeSet->types[0]->isSequenceType());
  ASSERT_TRUE(typeSet->types[1]->isSequenceType());
  ASSERT_TRUE(typeSet->types[2]->isSequenceType());
  ASSERT_TRUE(typeSet->types[3]->isEnumType());
  ASSERT_TRUE(typeSet->types[4]->isStructType());
  ASSERT_TRUE(typeSet->types[5]->isOptionalType());
  ASSERT_TRUE(typeSet->types[6]->isVariantType());
  ASSERT_TRUE(typeSet->types[7]->isQuantityType());
  ASSERT_TRUE(typeSet->types[8]->isQuantityType());
  ASSERT_TRUE(typeSet->types[9]->isAliasType());
  ASSERT_TRUE(typeSet->types[10]->isClassType());
  ASSERT_TRUE(typeSet->types[11]->isClassType());
}

/// @test
/// A property named as checked in the type settings resolves with its checked flag set.
TEST_F(AStlResolver, CorrectlyResolvesPropertiesDecoratedAsChecked)
{
  // arrange
  const std::string stlFileWithCheckedProperty {R"(
package test.classes;

class ClassUnderTest
{
  var checkedProperty : u32;
}

)"};
  const sen::lang::TypeSettings typeSettings {
    {{"test.classes.ClassUnderTest", sen::lang::ClassAnnotations {{"checkedProperty"}, {}}}}};
  auto stlResolver {createResolver(stlFileWithCheckedProperty)};

  // act
  const sen::lang::TypeSet* typeSet {};
  ASSERT_NO_THROW(typeSet = stlResolver.resolve(typeSettings));

  // assert (there must be one class type with a property decorated as checked)
  ASSERT_NE(typeSet, nullptr);
  ASSERT_EQ(typeSet->types.size(), 1);
  ASSERT_TRUE(typeSet->types.front()->isClassType());
  const auto property {typeSet->types.front()->asClassType()->searchPropertyByName("checkedProperty")};
  ASSERT_NE(property, nullptr);
  ASSERT_TRUE(property->getCheckedSet());
}

/// @test
/// A method named as deferred in the type settings resolves with its deferred flag set.
TEST_F(AStlResolver, CorrectlyResolvesMethodsDecoratedAsDeferred)
{
  // arrange
  const std::string stlFileWithDeferredMethod {R"(
package test.classes;

class ClassUnderTest
{
  fn deferredMethod() [bestEffort];
}

)"};
  const sen::lang::TypeSettings typeSettings {
    {{"test.classes.ClassUnderTest", sen::lang::ClassAnnotations {{}, {"deferredMethod"}}}}};
  auto stlResolver {createResolver(stlFileWithDeferredMethod)};

  // act
  const sen::lang::TypeSet* typeSet {};
  ASSERT_NO_THROW(typeSet = stlResolver.resolve(typeSettings));

  // assert (there must be one class type with a method decorated as deferred)
  ASSERT_NE(typeSet, nullptr);
  ASSERT_EQ(typeSet->types.size(), 1);
  ASSERT_TRUE(typeSet->types.front()->isClassType());
  const auto method {typeSet->types.front()->asClassType()->searchMethodByName("deferredMethod")};
  ASSERT_NE(method, nullptr);
  ASSERT_TRUE(method->getDeferred());
}

/// @test
/// Resolving a model records every file it read, transitive imports included.
TEST_F(AStlResolver, RecordsEveryFileItReadsIncludingTheImportedOnes)
{
  // arrange
  const std::filesystem::path leaf {"lang/stl/stl_resolver_test/importing_leaf.stl"};

  // act (own context, so the record is this call's alone)
  sen::lang::TypeSetContext context;
  const sen::lang::TypeSet* typeSet {};
  ASSERT_NO_THROW(
    typeSet = sen::lang::readTypesFile(leaf, {"bin"}, context, {}, std::filesystem::current_path().string() + "/bin"));
  ASSERT_NE(typeSet, nullptr);

  // assert -- by file name, because the recorded paths are absolute and machine-specific
  std::set<std::string> names;
  for (const auto& path: context.readFiles())
  {
    names.insert(path.filename().string());
  }
  const std::set<std::string> expected {"imported_base.stl", "importing_leaf.stl"};
  EXPECT_EQ(names, expected);
}

/// @test
/// A type imported from another file resolves to the type that file declares.
TEST_F(AStlResolver, CorrectlyResolvesTypesIncludedFromOtherStlFiles)
{
  // arrange
  const std::string stlFileWithTypeDefinition {R"(
package test.first_package;

struct TestStruct
{
  flags : u32,
  color : u32,
  text  : string
}

)"};
  const std::string anotherStlFileUsingTheTypeDefinitionFromAnotherFile {R"(
import "test.stl"

package test.another_package;

struct AnotherTestStruct
{
  flags : u32,
  color : u32,
  text  : string,
  type  : test.first_package.TestStruct
}

)"};

  // act
  // we first need to resolve the .stl file that is going to be included to populate the global context of resolution
  const sen::lang::ResolverContext localResolverContext {"test.stl", "test.stl", {}};
  auto stlResolverFirstFile {createResolver(stlFileWithTypeDefinition, localResolverContext)};
  ASSERT_NO_THROW([[maybe_unused]] auto typeSet = stlResolverFirstFile.resolve({}));
  // afterward we resolve the .stl that includes the first one
  auto stlResolverSecondFile {createResolver(anotherStlFileUsingTheTypeDefinitionFromAnotherFile)};
  const sen::lang::TypeSet* typeSet {};
  ASSERT_NO_THROW(typeSet = stlResolverSecondFile.resolve({}));

  // assert
  ASSERT_NE(typeSet, nullptr);
  ASSERT_EQ(typeSet->types.size(), 1);
  ASSERT_TRUE(typeSet->types.front()->isStructType());
  const auto fieldData {typeSet->types.front()->asStructType()->getFieldFromName("type")};
  ASSERT_NE(fieldData, nullptr);
  ASSERT_EQ(fieldData->name, "type");
}

/// @test
/// A class cannot be the type of a property.
TEST_F(AStlResolver, ThrowsIfClassIsUsedAsPropertyTypes)
{
  // arrange
  const std::string stlFileWithClassAsPropertyType {R"(
package test.classes;

class SomeClass {}
class ClassUnderTest
{
  var invalidProperty : SomeClass;
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsPropertyType)});
}

/// @test
/// A class cannot be the return type of a method.
TEST_F(AStlResolver, ThrowsIfClassIsUsedAsFunctionReturnType)
{
  // arrange
  const std::string stlFileWithClassAsFunctionReturnType {R"(
package test.classes;

class SomeClass {}
class ClassUnderTest
{
  fn invalidFunction() -> SomeClass;
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsFunctionReturnType)});
}

/// @test
/// A class cannot be the type of a method argument.
TEST_F(AStlResolver, ThrowsIfClassIsUsedAsFunctionArgument)
{
  // arrange
  const std::string stlFileWithClassAsFunctionArgument {R"(
package test.classes;

class SomeClass {}
class ClassUnderTest
{
  fn invalidFunction(arg: SomeClass) -> bool;
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsFunctionArgument)});
}

/// @test
/// A class cannot be the type of an event argument.
TEST_F(AStlResolver, ThrowsIfClassIsUsedAsEventArgument)
{
  // arrange
  const std::string stlFileWithClassAsEventArgument {R"(
package test.classes;

class SomeClass {}
class ClassUnderTest
{
  event invalidEvent(arg: SomeClass);
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsEventArgument)});
}

/// @test
/// A class cannot be the type of a struct field.
TEST_F(AStlResolver, ThrowsIfClassIsUsedAsStructField)
{
  // arrange
  const std::string stlFileWithClassAsStructField {R"(
package test.classes;

class SomeClass {}
struct StructUnderTest
{
  x : SomeClass,
  y : u32
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsStructField)});
}

/// @test
/// A class cannot be an alternative of a variant.
TEST_F(AStlResolver, ThrowsIfClassIsUsedAsVariantType)
{
  // arrange
  const std::string stlFileWithClassAsVariantType {R"(
package test.classes;

class SomeClass {}
variant VariantUnderTest
{
  u32,
  SomeClass
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsVariantType)});
}

/// @test
/// A class cannot be the element type of a sequence or an array.
TEST_F(AStlResolver, ThrowsIfClassIsUsedAsTypeOfSequenceOrArray)
{
  // arrange
  const std::string stlFileWithClassAsTypeOfUnboundedSequence {R"(
package test.classes;

class TestClass {}
sequence<TestClass> SequenceUnderTest;
)"};
  const std::string stlFileWithClassAsTypeOfBoundedSequence {R"(
package test.classes;

class TestClass {}
sequence<TestClass, 12> BoundedSequenceUnderTest;
)"};
  const std::string stlFileWithClassAsTypeOfArray {R"(
package test.classes;

class TestClass {}
array<TestClass, 12> ArrayUnderTest;
)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsTypeOfUnboundedSequence)});
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsTypeOfBoundedSequence)});
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsTypeOfArray)});
}

/// @test
/// A class cannot be the type of an optional.
TEST_F(AStlResolver, ThrowsIfClassIsUsedAsTypeOfOptional)
{
  // arrange
  const std::string stlFileWithClassAsTypeOfOptional {R"(
package test.classes;

class TestClass {}
optional<TestClass> OptionalUnderTest;
)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsTypeOfOptional)});
}

/// @test
/// A class cannot be the underlying type of a quantity.
TEST_F(AStlResolver, ThrowsIfClassIsUsedAsTypeOfQuantity)
{
  // arrange
  const std::string stlFileWithClassAsTypeOfQuantity {R"(
package test.classes;

class TestClass {}
quantity<TestClass, deg> QuantityUnderTest;
)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassAsTypeOfQuantity)});
}

/// @test
/// A type declared before any package statement is rejected.
TEST_F(AStlResolver, ThrowsIfNoPackageNameIsSpecifiedBeforeTheFirstTypeDeclaration)
{
  // arrange
  const std::string stlFileWithTypeDeclarationBeforePackageName {R"(
struct TestStruct;
package test.package_declarations;
)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithTypeDeclarationBeforePackageName)});
}

/// @test
/// A second package statement in one file is rejected.
TEST_F(AStlResolver, ThrowsIfPackageNameIsRedeclared)
{
  // arrange
  const std::string stlFileWithPackageNameRedeclaration {R"(
package test.package_declarations;
package sen.package_redeclaration;
)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithPackageNameRedeclaration)});
}

/// @test
/// A struct extending a name that is not declared is rejected.
TEST_F(AStlResolver, ThrowsIfParentStructIsNotDefined)
{
  // arrange
  const std::string stlFileWithUndefinedParentStruct {R"(
package test.structs;

struct StructUnderTest : UndefinedParentStruct;
)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithUndefinedParentStruct)});
}

/// @test
/// A struct extending a type that is not a struct is rejected.
TEST_F(AStlResolver, ThrowsIfParentStructIsNotAStructType)
{
  // arrange
  const std::string stlFileWithNonStructTypeAsParentStruct {R"(
package test.structs;

variant TestVariant
{
  u8,
  string,
  Duration
}

struct StructUnderTest : TestVariant;
)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithNonStructTypeAsParentStruct)});
}

/// @test
/// An enumeration whose storage type is not declared is rejected.
TEST_F(AStlResolver, ThrowsIfTheStorageTypeOfAnEnumerationIsAnUnknownType)
{
  // arrange
  const std::string stlFileWithInvalidEnumeration {R"(
package test.enums;

enum EnumUnderTest: UnknownStorageType
{
  value1,
  value2,
  value3,
  value4,
  value5
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidEnumeration)});
}

/// @test
/// An enumeration whose storage type is not numeric is rejected.
TEST_F(AStlResolver, ThrowsIfTheStorageTypeOfAnEnumerationIsNotNumeric)
{
  // arrange
  const std::string stlFileWithInvalidEnumeration {R"(
package test.enums;

struct TestStruct;

enum EnumUnderTest: TestStruct
{
  value1,
  value2,
  value3,
  value4,
  value5
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidEnumeration)});
}

/// @test
/// A quantity whose underlying type is not declared is rejected.
TEST_F(AStlResolver, ThrowsIfTheUnderlyingTypeOfAQuantityIsUnknown)
{
  // arrange
  const std::string stlFileWithInvalidQuantity {R"(
package test.quantities;

quantity<UnknownType, deg> QuantityUnderTest;
)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidQuantity)});
}

/// @test
/// A quantity whose underlying type is not numeric is rejected.
TEST_F(AStlResolver, ThrowsIfTheUnderlyingTypeOfAQuantityIsNotNumeric)
{
  // arrange
  const std::string stlFileWithInvalidQuantity {R"(
package test.quantities;

quantity<string, deg> QuantityUnderTest;
)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidQuantity)});
}

/// @test
/// A strong_type resolves to a StrongAliasType wrapping the declared type, for every basic type it
/// may wrap: numbers of every width, bool, string, an enum, and a plain alias of those. A plain
/// alias of a strong type stays a plain alias.
TEST_F(AStlResolver, CorrectlyResolvesStrongTypes)
{
  // arrange
  const std::vector<std::string> wrapped {
    "u8", "i16", "u16", "i32", "u32", "i64", "u64", "f32", "f64", "bool", "string", "Colour", "Small"};

  std::string stlFile = "package test.strong;\nenum Colour : u8 { red, green }\nalias Small u8;\n";
  for (std::size_t i = 0U; i < wrapped.size(); ++i)
  {
    stlFile += "strong_type<" + wrapped[i] + "> Strong" + std::to_string(i) + ";\n";
  }
  stlFile += "alias StrongAlias Strong0;\n";

  // act
  const auto* typeSet {resolve(stlFile)};

  // assert
  ASSERT_NE(typeSet, nullptr);
  ASSERT_EQ(typeSet->types.size(), wrapped.size() + 3U);

  for (std::size_t i = 0U; i < wrapped.size(); ++i)
  {
    const auto* strong = typeSet->types[i + 2U]->asStrongAliasType();
    ASSERT_NE(strong, nullptr) << wrapped[i];
    EXPECT_FALSE(strong->isAliasType()) << wrapped[i];
    EXPECT_EQ(strong->getQualifiedName(), "test.strong.Strong" + std::to_string(i));
    EXPECT_EQ(strong->getWrappedType()->getName(), wrapped[i]);
  }

  const auto* alias = typeSet->types.back()->asAliasType();
  ASSERT_NE(alias, nullptr);
  EXPECT_TRUE(alias->getAliasedType()->isStrongAliasType());
}

/// @test
/// A strong_type may only wrap a number, an enum, a bool or a string: a struct, a sequence, a
/// quantity, another strong_type and an undeclared type are all rejected.
TEST_F(AStlResolver, ThrowsIfAStrongTypeWrapsAnUnsupportedType)
{
  const std::vector<std::string> wrapped {"Point", "Numbers", "Meters", "UserId", "UnknownType"};

  for (const auto& name: wrapped)
  {
    // arrange
    const std::string stlFile = R"(
package test.strong;

struct Point { x : f32 }
sequence<u32> Numbers;
quantity<f32, m> Meters;
strong_type<u32> UserId;

strong_type<)" + name + R"(> Wrapper;
)";

    // act + assert
    EXPECT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFile)}) << name;
  }
}

/// @test
/// A property carrying the same transport attribute twice is rejected.
TEST_F(AStlResolver, ThrowsIfClassPropertyTransportAttributeValueIsRepeated)
{
  // arrange
  const std::string stlFileWithRepeatedConfirmed {R"(
package test.classes;

class ClassUnderTest
{
  var property : string [writable, confirmed, confirmed];
}

)"};
  const std::string stlFileWithRepeatedBestEffort {R"(
package test.classes;

class ClassUnderTest
{
  var property : u8 [writable, bestEffort, bestEffort];
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithRepeatedConfirmed)});
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithRepeatedBestEffort)});
}

/// @test
/// A property carrying an attribute that does not exist is rejected.
TEST_F(AStlResolver, ThrowsIfClassPropertyAttributeIsInvalid)
{
  // arrange
  const std::string stlFileWithInvalidSingleWordAttribute {R"(
package test.classes;

class ClassUnderTest
{
  var property : u32 [invalidAttribute, bestEffort];
}

)"};
  const std::string stlFileWithInvalidMultiWordAttribute {R"(
package test.classes;

class ClassUnderTest
{
  var property : u32 [invalidTag: invalid, confirmed];
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidSingleWordAttribute)});
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidMultiWordAttribute)});
}

/// @test
/// A property name that is not lowerCamelCase is rejected.
TEST_F(AStlResolver, ThrowsIfClassPropertyNameDoesNotComplyWithLowerCamelCase)
{
  // arrange
  const std::string stlFileWithInvalidClassPropertyName {R"(
package test.classes;

class TestClass
{
  var Invalid_Member_Name : string [writable, confirmed];
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidClassPropertyName)});
}

/// @test
/// The checked attribute written in the declaration is accepted and sets the property's checked
/// flag. The warning the name mentions is not asserted.
TEST_F(AStlResolver, EmittsAWarningIfClassPropertyIsDecoratedWithCheckedAttribute)
{
  // arrange
  const std::string stlFileWithAClassPropertyMarkedAsChecked {R"(
package test.classes;

class ClassUnderTest
{
  var checkedProperty : string [writable, checked, confirmed];
}

)"};

  // act + assert
  auto stlResolver {createResolver(stlFileWithAClassPropertyMarkedAsChecked)};
  const sen::lang::TypeSet* typeSet {};
  ASSERT_NO_THROW(typeSet = stlResolver.resolve({}));
  ASSERT_NE(typeSet, nullptr);
  ASSERT_EQ(typeSet->types.size(), 1);
  ASSERT_TRUE(typeSet->types.front()->isClassType());
  const auto property {typeSet->types.front()->asClassType()->searchPropertyByName("checkedProperty")};
  ASSERT_NE(property, nullptr);
  ASSERT_TRUE(property->getCheckedSet());
}

/// @test
/// The deferred attribute written in the declaration is accepted and sets the method's deferred
/// flag. The warning the name mentions is not asserted.
TEST_F(AStlResolver, EmittsAWarningIfClassMethodIsDecoratedWithDeferredAttribute)
{
  // arrange
  const std::string stlFileWithClassMethodMarkedAsDeferredInStlFile {R"(
package test.classes;

class ClassUnderTest
{
  fn deferredMethod() -> u64 [deferred, confirmed];
}

)"};

  // act + assert
  auto stlResolver {createResolver(stlFileWithClassMethodMarkedAsDeferredInStlFile)};
  const sen::lang::TypeSet* typeSet {};
  ASSERT_NO_THROW(typeSet = stlResolver.resolve({}));
  ASSERT_NE(typeSet, nullptr);
  ASSERT_EQ(typeSet->types.size(), 1);
  ASSERT_TRUE(typeSet->types.front()->isClassType());
  const auto method {typeSet->types.front()->asClassType()->searchMethodByName("deferredMethod")};
  ASSERT_NE(method, nullptr);
  ASSERT_TRUE(method->getDeferred());
}

/// @test
/// A class cannot extend a parent type that is not declared.
TEST_F(AStlResolver, ThrowsIfClassTypeTriesToExtendParentInterface)
{
  // arrange
  const std::string stlFileWithClassThatTriesToExtendParentInterface {R"(
package test.classes;

interface TestInterface
{
  fn someMethod(lhs: i32, rhs: i32) -> i32;
}

class ClassUnderTest : extends SomeInterface
{
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassThatTriesToExtendParentInterface)});
}

/// @test
/// A class cannot be used as a parent interface.
TEST_F(AStlResolver, ThrowsIfClassTypeIsUsedAsParentInterface)
{
  // arrange
  const std::string stlFileWithClassTypeUsedAsInterface {R"(
package test.classes;

class TestClass
{
  fn someMethod(lhs: i32, rhs: i32) -> i32;
}

class ClassUnderTest : implements TestClass
{
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithClassTypeUsedAsInterface)});
}

/// @test
/// A value type cannot be used as a parent interface.
TEST_F(AStlResolver, ThrowsIfValueTypeIsUsedAsParentInterface)
{
  // arrange
  const std::string stlFileWithValueTypeAsInterface {R"(
package test.classes;

struct SomeStruct;

class ClassUnderTest : implements SomeStruct
{
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithValueTypeAsInterface)});
}

/// @test
/// A method carrying an attribute that does not exist is rejected.
TEST_F(AStlResolver, ThrowsIfClassMethodAttributeIsInvalid)
{
  // arrange
  const std::string stlFileWithInvalidSingleWordAttribute {R"(
package test.classes;

class ClassUnderTest
{
  fn methodWithInvalidAttribute() -> string [invalidAttribute, confirmed];
}

)"};
  const std::string stlFileWithInvalidMultiWordAttribute {R"(
package test.classes;

class ClassUnderTest
{
  fn methodWithInvalidAttribute() -> i32 [tag: invalidTag, bestEffort];
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidSingleWordAttribute)});
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidMultiWordAttribute)});
}

/// @test
/// An event carrying an invalid transport attribute is rejected.
TEST_F(AStlResolver, ThrowsIfClassEventTransportPropertyIsInvalid)
{
  // arrange
  const std::string stlFileWithInvalidSingleWordAttribute {R"(
package test.classes;

class ClassUnderTest
{
  event eventWithInvalidAttribute() [invalidAttribute];
}

)"};
  const std::string stlFileWithInvalidMultiWordAttribute {R"(
package test.classes;

class ClassUnderTest
{
  event eventWithInvalidAttribute() [tag: invalidTag];
}

)"};

  // act + assert
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidSingleWordAttribute)});
  ASSERT_ANY_THROW([[maybe_unused]] const auto typeSet {resolve(stlFileWithInvalidMultiWordAttribute)});
}

/// @test
/// An unbounded writable property must use the confirmed transport mode.
TEST_F(AStlResolver, ThrowsIfUnboundedDynamicPropertySpecifiesNonConfirmedTransportMode)
{
  // arrange
  const std::string stlFileWithUnboundedDynamicPropertyWithNonConfirmedTransportMode {R"(
package test.classes;

class ClassUnderTest
{
  var property : string [writable, bestEffort];
}

)"};
  const std::string stlFileWithUnboundedDynamicPropertyWithNoTransportMode {R"(
package test.classes;

class ClassUnderTest
{
  var property : string [writable];
}

)"};

  // act + assert
  ASSERT_ANY_THROW(
    [[maybe_unused]] const auto typeSet {resolve(stlFileWithUnboundedDynamicPropertyWithNonConfirmedTransportMode)});
  ASSERT_ANY_THROW(
    [[maybe_unused]] const auto typeSet {resolve(stlFileWithUnboundedDynamicPropertyWithNoTransportMode)});
}

/// @test
/// A type declared twice in one package is rejected.
TEST_F(AStlResolver, ThrowsIfCustomTypeDeclarationIsRepeated)
{
  // arrange
  const std::string stlFileWithRepeatedStructDeclaration {R"(
package test.structs;

struct StructUnderTest;
struct StructUnderTest;
)"};
  const std::string stlFileWithRepeatedEnumerationDeclaration {R"(
package test.enums;

enum EnumUnderTest: u8
{
  value
}

enum EnumUnderTest: u8
{
  value
}

)"};
  const std::string stlFileWithRepeatedOptionalDeclaration {R"(
package test.optionals;

optional<string> OptionalUnderTest;
optional<string> OptionalUnderTest;
)"};
  const std::string stlFileWithRepeatedClassDeclaration {R"(
package test.classes;

class ClassUnderTest
{
}

class ClassUnderTest
{
}

)"};
  const std::string stlFileWithRepeatedVariantDeclaration {R"(
package test.variants;

variant VariantUnderTest
{
  u8,
  string
}

variant VariantUnderTest
{
  u8,
  string
}

)"};
  const std::string stlFileWithRepeatedSequenceDeclaration {R"(
package test.sequences;

sequence<f32> UnboundedSequenceUnderTest;
sequence<f32> UnboundedSequenceUnderTest;
)"};
  const std::string stlFileWithRepeatedArrayDeclaration {R"(
package test.arrays;

array<f32, 50> ArrayUnderTest;
array<f32, 50> ArrayUnderTest;
)"};
  const std::string stlFileWithRepeatedQuantityDeclaration {R"(
package test.quantities;

quantity<f32, m_per_s> QuantityUnderTest;
quantity<f32, m_per_s> QuantityUnderTest;
)"};
  const std::string stlFileWithRepeatedAliasDeclaration {R"(
package test.aliases;

alias AliasUnderTest string;
alias AliasUnderTest string;
)"};
  const std::string stlFileWithRepeatedInterfaceDeclaration {R"(
package test.interfaces;

interface InterfaceUnderTest
{
}

interface InterfaceUnderTest
{
}

)"};

  // act + assert
  ASSERT_ANY_THROW(resolve(stlFileWithRepeatedStructDeclaration));
  ASSERT_ANY_THROW(resolve(stlFileWithRepeatedEnumerationDeclaration));
  ASSERT_ANY_THROW(resolve(stlFileWithRepeatedOptionalDeclaration));
  ASSERT_ANY_THROW(resolve(stlFileWithRepeatedClassDeclaration));
  ASSERT_ANY_THROW(resolve(stlFileWithRepeatedVariantDeclaration));
  ASSERT_ANY_THROW(resolve(stlFileWithRepeatedSequenceDeclaration));
  ASSERT_ANY_THROW(resolve(stlFileWithRepeatedArrayDeclaration));
  ASSERT_ANY_THROW(resolve(stlFileWithRepeatedQuantityDeclaration));
  ASSERT_ANY_THROW(resolve(stlFileWithRepeatedAliasDeclaration));
  ASSERT_ANY_THROW(resolve(stlFileWithRepeatedInterfaceDeclaration));
}

/// @test
/// A variant listing the same type twice is rejected.
TEST_F(AStlResolver, ThrowsIfAVariantHoldsTheSameTypeMoreThanOnce)
{
  // arrange
  const std::string stlFileWithInvalidVariantDeclaration {R"(
package test.variants;

struct TestStruct;

variant VariantUnderTest
{
  u8,
  string,
  TestStruct,
  TestStruct
}

)"};

  // act + assert
  ASSERT_ANY_THROW(resolve(stlFileWithInvalidVariantDeclaration));
}

}  // namespace
