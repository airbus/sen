// === strong_type_type_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/meta/alias_type.h"
#include "sen/core/meta/enum_type.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/strong_type_type.h"
#include "sen/core/meta/time_types.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_visitor.h"

// google test
#include <gtest/gtest.h>

// std
#include <exception>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

using sen::ConstTypeHandle;
using sen::StrongTypeType;

namespace
{

[[nodiscard]] ConstTypeHandle<> colour()
{
  static const auto type =
    sen::EnumType::make({"Colour", "ns.Colour", "", {{"red", 0, ""}, {"green", 1, ""}}, sen::UInt8Type::get()});
  return type;
}

[[nodiscard]] sen::TypeHandle<StrongTypeType> strongOf(const ConstTypeHandle<>& wrapped)
{
  return StrongTypeType::make({"Id", "ns.Id", "an id", wrapped});
}

}  // namespace

/// @test
/// A strong type wraps every basic type, numbers of every width, bool, string and an enum, also
/// behind a plain alias, and is its own kind of custom type rather than an alias.
/// @requirements(SEN-351)
TEST(StrongTypeType, makeBasic)
{
  const std::vector<ConstTypeHandle<>> basic {sen::UInt8Type::get(),
                                              sen::Int16Type::get(),
                                              sen::UInt16Type::get(),
                                              sen::Int32Type::get(),
                                              sen::UInt32Type::get(),
                                              sen::Int64Type::get(),
                                              sen::UInt64Type::get(),
                                              sen::Float32Type::get(),
                                              sen::Float64Type::get(),
                                              sen::BoolType::get(),
                                              sen::StringType::get(),
                                              colour(),
                                              sen::AliasType::make({"Text", "ns.Text", "", sen::StringType::get()})};

  for (const auto& wrapped: basic)
  {
    const auto strong = strongOf(wrapped);
    EXPECT_TRUE(strong->isStrongTypeType()) << wrapped->getName();
    EXPECT_TRUE(strong->isCustomType()) << wrapped->getName();
    EXPECT_FALSE(strong->isAliasType()) << wrapped->getName();
    EXPECT_EQ(*strong->getWrappedType(), *wrapped);
    EXPECT_EQ(strong->getName(), "Id");
    EXPECT_EQ(strong->getQualifiedName(), "ns.Id");
    EXPECT_EQ(strong->getDescription(), "an id");
  }
}

/// @test
/// A strong type refuses to wrap anything but a basic type: void, time types, another strong
/// type or a plain alias of one, and refuses an empty name.
/// @requirements(SEN-351)
TEST(StrongTypeType, makeInvalid)
{
  const auto strong = strongOf(sen::UInt32Type::get());
  for (const auto& wrapped: std::vector<ConstTypeHandle<>> {sen::VoidType::get(),
                                                            sen::TimestampType::get(),
                                                            sen::DurationType::get(),
                                                            strong,
                                                            sen::AliasType::make({"A", "ns.A", "", strong})})
  {
    EXPECT_THROW(std::ignore = strongOf(wrapped), std::exception) << wrapped->getName();
  }

  EXPECT_THROW(std::ignore = StrongTypeType::make({"", "ns.Id", "", sen::UInt32Type::get()}), std::exception);
}

/// @test
/// Two strong types are equal when their data is, and never equal to the plain alias with the
/// same data, though they share its hash: that is what other participants rebuild it as.
/// @requirements(SEN-351)
TEST(StrongTypeType, comparison)
{
  EXPECT_EQ(*strongOf(sen::UInt32Type::get()), *strongOf(sen::UInt32Type::get()));
  EXPECT_NE(*strongOf(sen::UInt32Type::get()), *strongOf(sen::UInt16Type::get()));
  EXPECT_NE(*strongOf(sen::UInt32Type::get()),
            *StrongTypeType::make({"Id", "ns.Other", "an id", sen::UInt32Type::get()}));

  const auto strong = strongOf(sen::UInt32Type::get());
  const auto plain = sen::AliasType::make({"Id", "ns.Id", "an id", sen::UInt32Type::get()});
  EXPECT_NE(*strong, *plain);
  EXPECT_NE(*plain, *strong);
  EXPECT_EQ(strong->getHash(), plain->getHash());
}

/// @test
/// A strong type and a plain alias are told apart everywhere in the meta type system: a strong type
/// is not a subtype of AliasType, each answers only to its own type query and cast, and a visitor
/// reaches each through its own apply.
/// @requirements(SEN-351)
TEST(StrongTypeType, isNotAPlainAlias)
{
  static_assert(!std::is_base_of_v<sen::AliasType, StrongTypeType>);
  static_assert(!std::is_base_of_v<StrongTypeType, sen::AliasType>);

  const auto strong = strongOf(sen::UInt32Type::get());
  const auto plain = sen::AliasType::make({"Id", "ns.Id", "an id", sen::UInt32Type::get()});

  EXPECT_TRUE(strong->isStrongTypeType());
  EXPECT_FALSE(strong->isAliasType());
  EXPECT_EQ(strong->asAliasType(), nullptr);
  EXPECT_EQ(dynamic_cast<const sen::AliasType*>(strong.type()), nullptr);

  EXPECT_TRUE(plain->isAliasType());
  EXPECT_FALSE(plain->isStrongTypeType());
  EXPECT_EQ(plain->asStrongTypeType(), nullptr);
  EXPECT_EQ(dynamic_cast<const StrongTypeType*>(plain.type()), nullptr);

  struct KindOf final: sen::TypeVisitor
  {
    std::string kind;
    void apply(const sen::AliasType& /*type*/) override { kind = "alias"; }
    void apply(const StrongTypeType& /*type*/) override { kind = "strong"; }
  };

  KindOf strongKind;
  strong->accept(strongKind);
  EXPECT_EQ(strongKind.kind, "strong");

  KindOf plainKind;
  plain->accept(plainKind);
  EXPECT_EQ(plainKind.kind, "alias");
}
