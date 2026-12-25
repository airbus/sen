// === generators_test.cpp =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "every_kind_model.h"

// sen
#include "sen/core/base/checked_conversions.h"
#include "sen/core/base/numbers.h"
#include "sen/core/lang/stl_resolver.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/gen/cpp.h"
#include "sen/gen/html.h"
#include "sen/gen/json.h"
#include "sen/gen/mkdocs.h"
#include "sen/gen/plantuml.h"
#include "sen/gen/python.h"
#include "sen/gen/typescript.h"

// 3rd party
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

// std
#include <array>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace
{

using sen::gen::test::everyKindStl;
using sen::gen::test::ResolvedModel;

// What each generator says about the model, flattened so one assertion can ask whether a name
// reached the output. For html that is the model file alone: its other four files are the
// application, and searching ~60KB of prose and stylesheet alongside the data made assertions
// that could not fail — "radius" appears 19 times in the stylesheet and "measure" inside a
// comment.
[[nodiscard]] std::string renderedBy(std::string_view generator, const ResolvedModel& model)
{
  if (generator == "html")
  {
    const auto files = sen::gen::HtmlGenerator {}.generate(model.context(), "t");
    const auto modelFile = files.find("model.js");
    if (modelFile != files.end())
    {
      return modelFile->second;
    }
    ADD_FAILURE() << "the html generator emitted no model.js";
    return {};
  }
  if (generator == "json")
  {
    return sen::gen::JsonGenerator {}.generatePackage(model.context());
  }
  if (generator == "mkdocs")
  {
    return sen::gen::MkDocsGenerator {}.generate(model.context(), "t");
  }
  if (generator == "uml")
  {
    return sen::gen::PlantUMLGenerator {}.generate(
      model.context(), sen::gen::PlantUMLGenerationMode::all, sen::gen::PlantUMLEnumMode::all);
  }
  if (generator == "python")
  {
    return sen::gen::PythonGenerator {}.generateModule(model.set());
  }
  if (generator == "typescript")
  {
    std::string all;
    for (const auto& [path, contents]: sen::gen::TypeScriptGenerator {}.generate(model.context()))
    {
      all += contents;
    }
    return all;
  }
  if (generator == "cpp")
  {
    std::string all;
    for (const auto& [path, contents]: sen::gen::CppGenerator {}.generate(model.set()))
    {
      all += contents;
    }
    return all;
  }
  ADD_FAILURE() << "no generator named " << generator;
  return {};
}

constexpr std::array<std::string_view, 7> generators {"html", "json", "mkdocs", "uml", "python", "typescript", "cpp"};

// The data types. Every generator renders all of these, whatever else it does or does not do,
// and they are what the shared type storage produces. A regression there lands in all seven at
// once, which is why this is asserted across all seven rather than in any one of them.
constexpr std::array<std::string_view, 9>
  dataTypes {"Metres", "Colour", "Point", "Circle", "Figure", "Track", "Triple", "MaybeColour", "Distance"};

class EveryGenerator: public ::testing::TestWithParam<std::string_view>
{
};

/// @test
/// Every generator produces non-empty output for a model holding one of every kind of type.
TEST_P(EveryGenerator, rendersSomething)
{
  const ResolvedModel model {everyKindStl};

  EXPECT_FALSE(renderedBy(GetParam(), model).empty());
}

/// @test
/// Every generator names every data type the model declares.
TEST_P(EveryGenerator, namesEveryDataTypeTheModelDeclares)
{
  const ResolvedModel model {everyKindStl};
  const auto output = renderedBy(GetParam(), model);

  for (const auto& name: dataTypes)
  {
    EXPECT_NE(output.find(name), std::string::npos) << GetParam() << " does not name " << name;
  }
}

// A type reaching the output says nothing about its contents. Blanking the field name in the
// shared type storage left every name-only assertion green while all seven emitted nameless
// fields.
/// @test
/// Every generator names the fields of a structure, not only the structure itself.
TEST_P(EveryGenerator, namesTheFieldsOfAStructure)
{
  const ResolvedModel model {everyKindStl};
  const auto output = renderedBy(GetParam(), model);

  for (const auto& field: {"centre", "radius"})
  {
    EXPECT_NE(output.find(field), std::string::npos) << GetParam() << " does not name field " << field;
  }
}

/// @test
/// Every generator names each enumerator, not only the enumeration itself.
TEST_P(EveryGenerator, listsTheValuesOfAnEnumeration)
{
  const ResolvedModel model {everyKindStl};
  const auto output = renderedBy(GetParam(), model);

  for (const auto& value: {"red", "green", "blue"})
  {
    EXPECT_NE(output.find(value), std::string::npos) << GetParam() << " does not name enumerator " << value;
  }
}

INSTANTIATE_TEST_SUITE_P(Generators,
                         EveryGenerator,
                         ::testing::ValuesIn(generators),
                         [](const auto& info) { return std::string {info.param}; });

// What a generator does with a class is its own decision, so each is stated rather than
// assumed. TypeScript renders only a notification interface per event, and Python renders the
// fields without the methods; both are deliberate.
/// @test
/// The html, json, mkdocs, uml, cpp and python generators render a class and its parent.
TEST(GeneratorsAndClasses, renderTheClassHierarchyWhereThatIsTheirJob)
{
  const ResolvedModel model {everyKindStl};

  for (const auto* generator: {"html", "json", "mkdocs", "uml", "cpp", "python"})
  {
    const auto output = renderedBy(generator, model);
    EXPECT_NE(output.find("Base"), std::string::npos) << generator << " drops the base class";
    EXPECT_NE(output.find("Derived"), std::string::npos) << generator << " drops the derived class";

    for (const auto* property: {"one", "shape", "trail", "tint", "span", "fixed"})
    {
      EXPECT_NE(output.find(property), std::string::npos) << generator << " does not name property " << property;
    }
  }
}

/// @test
/// The html, json, mkdocs and uml generators render a class method and a class event.
TEST(GeneratorsAndClasses, renderMethodsAndEventsWhereThatIsTheirJob)
{
  const ResolvedModel model {everyKindStl};

  for (const auto* generator: {"html", "json", "mkdocs", "uml"})
  {
    const auto output = renderedBy(generator, model);
    EXPECT_NE(output.find("measure"), std::string::npos) << generator << " drops the method";
    EXPECT_NE(output.find("moved"), std::string::npos) << generator << " drops the event";
  }
}

// TypeScript emits an interface per event and nothing else from a class.
/// @test
/// The typescript generator renders an event as a notification interface.
TEST(GeneratorsAndClasses, typeScriptRendersAnEventAsANotification)
{
  const ResolvedModel model {everyKindStl};
  const auto output = renderedBy("typescript", model);

  EXPECT_NE(output.find("MovedNotification"), std::string::npos);
}

constexpr auto strongTypesStl = R"(package strong.ids;

enum Colour : u8 { red, green }

strong_type<u32> UserId;
strong_type<u32> OrderId;
strong_type<string> Name;
strong_type<Colour> Paint;

variant AnyId { UserId, OrderId }

alias UserAlias UserId;
alias UserAlias2 UserAlias;
variant AnyUser { UserAlias2, Name }

class Shop
{
  var owner : UserId [static];
  fn find(order : OrderId) -> UserId [const];
}
)";

/// @test
/// The cpp generator makes each strong_type a SEN_STRONG_TYPE with its traits and hash, passes it
/// by reference as it does an alias, and keeps two strong u32 alternatives apart.
TEST(GeneratorsAndStrongTypes, cppEmitsDistinctTypes)
{
  const ResolvedModel model {strongTypesStl};
  const auto output = renderedBy("cpp", model);

  for (const auto* expected: {"SEN_STRONG_TYPE(UserId, u32)",
                              "SEN_STRONG_TYPE(Name, std::string)",
                              "SEN_STRONG_TYPE(Paint, ::strong::ids::Colour)",
                              "SEN_IMPL_GEN_STRONG_TYPE_TRAITS(::strong::ids::UserId, false)",
                              "SEN_STRONG_TYPE_HASHABLE(::strong::ids::UserId)",
                              "::sen::StrongTypeType::make(",
                              "using AnyId = std::variant<UserId, OrderId>;",
                              "const ::strong::ids::UserId& getOwner() const",
                              "findImpl(const ::strong::ids::OrderId& order) const"})
  {
    EXPECT_NE(output.find(expected), std::string::npos) << "missing: " << expected;
  }

  // a plain alias also accepts the aliased type's name; two strong u32 alternatives must not
  EXPECT_EQ(output.find(R"("UserId", "u32")"), std::string::npos);
}

/// @test
/// The JSON schema generator, which every package build runs, describes each strong type.
TEST(GeneratorsAndStrongTypes, jsonSchemaDescribesStrongTypes)
{
  const ResolvedModel model {strongTypesStl};
  const auto output = renderedBy("json", model);

  for (const auto* expected:
       {R"("$id": "strong.ids.UserId")", R"("$id": "strong.ids.Name")", R"("$id": "strong.ids.Paint")"})
  {
    EXPECT_NE(output.find(expected), std::string::npos) << "missing: " << expected;
  }
}

/// @test
/// The python generator makes each strong_type a NewType of the type it wraps, and a variant matches a
/// strong alternative by that wrapped type.
TEST(GeneratorsAndStrongTypes, pythonMakesNewTypes)
{
  const ResolvedModel model {strongTypesStl};
  const auto output = renderedBy("python", model);

  for (const auto* expected: {R"(UserId = NewType("UserId", int))",
                              R"(Name = NewType("Name", str))",
                              R"(Paint = NewType("Paint", Colour))",
                              "isinstance(val, UserId.__supertype__)",
                              "isinstance(val, UserAlias2.__supertype__)",
                              "owner: UserId"})
  {
    EXPECT_NE(output.find(expected), std::string::npos) << "missing: " << expected;
  }
}

/// @test
/// The typescript generator makes each strong_type a type branded with its qualified name, which
/// keeps it apart from other strong types over the same type, and a variant names its alternative.
TEST(GeneratorsAndStrongTypes, typescriptBrandsStrongTypes)
{
  const ResolvedModel model {strongTypesStl};
  const auto output = renderedBy("typescript", model);

  for (const auto* expected: {R"(export type UserId = number & { readonly __brand: "strong.ids.UserId" };)",
                              R"(export type Name = string & { readonly __brand: "strong.ids.Name" };)",
                              R"(export type Paint = Colour & { readonly __brand: "strong.ids.Paint" };)",
                              R"(| { type: "strong.ids.OrderId"; value: OrderId })"})
  {
    EXPECT_NE(output.find(expected), std::string::npos) << "missing: " << expected;
  }
}

/// @test
/// The plantuml generator does not depict a strong type, as it does not depict an alias, and names it
/// where it is used.
TEST(GeneratorsAndStrongTypes, plantumlNamesStrongTypes)
{
  const ResolvedModel model {strongTypesStl};
  const auto output = renderedBy("uml", model);

  EXPECT_NE(output.find("class AnyId << (V,orchid) Variant >>"), std::string::npos);
  EXPECT_NE(output.find("    UserId\n    OrderId\n"), std::string::npos);
  EXPECT_EQ(output.find("class UserId"), std::string::npos);
}

/// @test
/// The mkdocs generator documents each strong type in its own section, linked to the type it wraps,
/// and lists it in the type map.
TEST(GeneratorsAndStrongTypes, mkdocsDocumentsStrongTypes)
{
  const ResolvedModel model {strongTypesStl};
  const auto output = renderedBy("mkdocs", model);

  for (const auto* expected: {"=== \"Strong Types\"",
                              "### Strong Types",
                              "### strong.ids.UserId\n",
                              "Wrapped Type: [u32](#u32)",
                              "Wrapped Type: [strong.ids.Colour](#strongidscolour)"})
  {
    EXPECT_NE(output.find(expected), std::string::npos) << "missing: " << expected;
  }
}

constexpr auto quantityBoundsStl = R"(package quantities.bounds;
quantity<f32> Factor [min: 0.1, max: 10.0];
quantity<f32, m> OnlyMinFloat [min: 0.1];
quantity<f32, m> OnlyMaxFloat [max: 10.0];
quantity<f64, m> PreciseMeters [min: 0.1, max: 10.0];
quantity<u8> ByteRange [min: 0, max: 200];
quantity<u16, m> Meters [min: 0, max: 1000];
quantity<u32> CountRange [min: 0, max: 3000000000];
quantity<u64> HugeUnsigned [min: 0, max: 5000000000];
quantity<i16> ShortRange [min: 10, max: 100];
quantity<i32> MediumRange [min: 10, max: 100000];
quantity<i64> HugeSigned [min: 10, max: 5000000000];
)";

/// @test
/// The cpp generator emits quantity bounds as literals matching the underlying numeric type in SEN_RANGED_QUANTITY and
/// SEN_IMPL_GEN_QUANTITY_TRAITS.
TEST(GeneratorsAndQuantities, cppEmitsTypedLiteralsForQuantityBounds)
{
  const ResolvedModel model {quantityBoundsStl};
  const auto output = renderedBy("cpp", model);

  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(Factor, f32, 0.1f, 10.0f)"), std::string::npos);
  EXPECT_NE(output.find("SEN_IMPL_GEN_QUANTITY_TRAITS(::quantities::bounds::Factor, 10.0f, 0.1f, false)"),
            std::string::npos);

  EXPECT_NE(output.find("SEN_NON_RANGED_QUANTITY(OnlyMinFloat, f32)"), std::string::npos);
  EXPECT_NE(
    output.find(
      "SEN_IMPL_GEN_QUANTITY_TRAITS(::quantities::bounds::OnlyMinFloat, std::numeric_limits<ValueType>::max(), 0.1f, "
      "false)"),
    std::string::npos);

  EXPECT_NE(output.find("SEN_NON_RANGED_QUANTITY(OnlyMaxFloat, f32)"), std::string::npos);
  EXPECT_NE(output.find("SEN_IMPL_GEN_QUANTITY_TRAITS(::quantities::bounds::OnlyMaxFloat, 10.0f, "
                        "std::numeric_limits<ValueType>::lowest(), false)"),
            std::string::npos);

  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(PreciseMeters, f64, 0.1, 10.0)"), std::string::npos);
  EXPECT_NE(output.find("SEN_IMPL_GEN_QUANTITY_TRAITS(::quantities::bounds::PreciseMeters, 10.0, 0.1, false)"),
            std::string::npos);

  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(ByteRange, u8, 0U, 200U)"), std::string::npos);
  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(Meters, u16, 0U, 1000U)"), std::string::npos);
  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(CountRange, u32, 0U, 3000000000U)"), std::string::npos);
  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(HugeUnsigned, u64, 0ULL, 5000000000ULL)"), std::string::npos);
  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(ShortRange, i16, 10, 100)"), std::string::npos);
  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(MediumRange, i32, 10, 100000)"), std::string::npos);
  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(HugeSigned, i64, 10LL, 5000000000LL)"), std::string::npos);
}

/// @test
/// The cpp generator handles negative bounds and numeric type extremes without emitting out of range integer or
/// floating point literals.
TEST(GeneratorsAndQuantities, cppEmitsNegativeAndExtremeQuantityBounds)
{
  using sen::std_util::checkedConversion;
  using sen::std_util::ignoredLossyConversion;

  sen::lang::TypeSet set;
  set.fileName = "quantities.stl";
  set.package = {"quantities", "extremes"};

  set.types.emplace_back(sen::QuantityType::make(
    {"NegFloat", "quantities.extremes.NegFloat", "", sen::Float32Type::get(), std::nullopt, -15.25, -0.5}));
  set.types.emplace_back(sen::QuantityType::make({"FullFloat32",
                                                  "quantities.extremes.FullFloat32",
                                                  "",
                                                  sen::Float32Type::get(),
                                                  std::nullopt,
                                                  checkedConversion<f64>(std::numeric_limits<f32>::lowest()),
                                                  checkedConversion<f64>(std::numeric_limits<f32>::max())}));
  set.types.emplace_back(sen::QuantityType::make({"FullInt32",
                                                  "quantities.extremes.FullInt32",
                                                  "",
                                                  sen::Int32Type::get(),
                                                  std::nullopt,
                                                  checkedConversion<f64>(std::numeric_limits<i32>::lowest()),
                                                  -100.0}));
  set.types.emplace_back(sen::QuantityType::make({"FullInt64",
                                                  "quantities.extremes.FullInt64",
                                                  "",
                                                  sen::Int64Type::get(),
                                                  std::nullopt,
                                                  checkedConversion<f64>(std::numeric_limits<i64>::lowest()),
                                                  ignoredLossyConversion<f64>(std::numeric_limits<i64>::max())}));
  set.types.emplace_back(sen::QuantityType::make({"FullUInt64",
                                                  "quantities.extremes.FullUInt64",
                                                  "",
                                                  sen::UInt64Type::get(),
                                                  std::nullopt,
                                                  0.0,
                                                  ignoredLossyConversion<f64>(std::numeric_limits<u64>::max())}));

  std::string output;
  for (const auto& [path, contents]: sen::gen::CppGenerator {}.generate(set))
  {
    output += contents;
  }

  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(NegFloat, f32, -15.25f, -0.5f)"), std::string::npos);
  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(FullFloat32, f32, std::numeric_limits<f32>::lowest(), "
                        "std::numeric_limits<f32>::max())"),
            std::string::npos);
  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(FullInt32, i32, std::numeric_limits<i32>::lowest(), -100)"),
            std::string::npos);
  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(FullInt64, i64, std::numeric_limits<i64>::lowest(), "
                        "std::numeric_limits<i64>::max())"),
            std::string::npos);
  EXPECT_NE(output.find("SEN_RANGED_QUANTITY(FullUInt64, u64, 0ULL, std::numeric_limits<u64>::max())"),
            std::string::npos);
}

/// @test
/// The JSON generator keeps plain numeric minimum and maximum values unaffected by C++ suffixes.
TEST(GeneratorsAndQuantities, jsonSchemaKeepsPlainNumericBounds)
{
  const ResolvedModel model {quantityBoundsStl};
  const auto parsed = nlohmann::json::parse(renderedBy("json", model));
  const auto& defs = parsed.at("$defs");

  EXPECT_DOUBLE_EQ(defs.at("quantities.bounds.Factor").at("minimum").get<double>(), 0.1);
  EXPECT_DOUBLE_EQ(defs.at("quantities.bounds.Factor").at("maximum").get<double>(), 10.0);
  EXPECT_DOUBLE_EQ(defs.at("quantities.bounds.Meters").at("minimum").get<double>(), 0.0);
  EXPECT_DOUBLE_EQ(defs.at("quantities.bounds.Meters").at("maximum").get<double>(), 1000.0);
}

}  // namespace
