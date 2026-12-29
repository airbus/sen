// === quantity_visitor_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "quantity_visitor.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/numbers.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/quantity_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"

// imgui
#include "imgui.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace
{

/// Draws the field of a quantity in a window of its own, without a screen, and types into it.
class FieldOnAWindow
{
public:
  SEN_NOCOPY_NOMOVE(FieldOnAWindow)

  explicit FieldOnAWindow(const sen::QuantityType& type)
  {
    QuantityVisitor visitor(type);
    type.getElementType()->accept(visitor);
    field_ = visitor.getResult();

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(800.0F, 600.0F);
    io.IniFilename = nullptr;
    io.Fonts->Build();
    io.ClipboardUserData = &shown_;
    io.SetClipboardTextFn = [](void* shown, const char* text) { *static_cast<std::string*>(shown) = text; };
  }

  ~FieldOnAWindow() { ImGui::DestroyContext(); }

  /// Replaces what stands in the field by a text and leaves the field with a click beside it.
  void type(sen::Var& value, const char* text)
  {
    draw(value);
    const auto side = ImGui::GetFrameHeight();
    click(value, ImVec2(begin_.x + side / 2.0F, begin_.y + side / 2.0F));
    ImGui::GetIO().AddInputCharactersUTF8(text);
    draw(value);
    click(value, ImVec2(begin_.x + side / 2.0F, begin_.y + side * 3.0F));
  }

  /// The text of the field, buttons included.
  [[nodiscard]] std::string show(sen::Var& value)
  {
    draw(value);
    return shown_;
  }

private:
  void click(sen::Var& value, const ImVec2& position)
  {
    ImGui::GetIO().AddMousePosEvent(position.x, position.y);
    draw(value);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    draw(value);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    draw(value);
  }

  void draw(sen::Var& value)
  {
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(400.0F, 200.0F));
    ImGui::Begin("window");
    ImGui::LogToClipboard();
    field_(value, "", nullptr);
    begin_ = ImGui::GetItemRectMin();
    ImGui::LogFinish();
    ImGui::End();
    ImGui::Render();
  }

private:
  EditablePrinterFunc field_;
  ImVec2 begin_;
  std::string shown_;
};

[[nodiscard]] sen::TypeHandle<sen::QuantityType> makeQuantity(sen::ConstTypeHandle<sen::NumericType> elementType,
                                                              std::optional<float64_t> minimum = std::nullopt)
{
  return sen::QuantityType::make({"Distance", "test.Distance", "", std::move(elementType), std::nullopt, minimum});
}

/// The text of the field of a quantity with this value.
template <typename T>
[[nodiscard]] std::string shown(sen::ConstTypeHandle<sen::NumericType> elementType, T number)
{
  const auto type = makeQuantity(std::move(elementType));
  FieldOnAWindow field(*type);
  sen::Var value = number;
  return field.show(value);
}

/// What five becomes when a user types a text into the field of a quantity.
template <typename T>
[[nodiscard]] T typedOverFive(sen::ConstTypeHandle<sen::NumericType> elementType,
                              const char* text,
                              std::optional<float64_t> minimum = std::nullopt)
{
  const auto type = makeQuantity(std::move(elementType), minimum);
  FieldOnAWindow field(*type);
  sen::Var value = T {5};
  field.type(value, text);
  return value.get<T>();
}

/// @test
/// A quantity of 64-bit floating point without a minimum takes zero and values below it.
TEST(QuantityVisitor, AFloat64WithoutAMinimumTakesZeroAndLess)
{
  EXPECT_DOUBLE_EQ(typedOverFive<float64_t>(sen::Float64Type::get(), "-5"), -5.0);
  EXPECT_DOUBLE_EQ(typedOverFive<float64_t>(sen::Float64Type::get(), "0"), 0.0);
}

/// @test
/// A quantity of 32-bit floating point without a minimum takes zero and values below it.
TEST(QuantityVisitor, AFloat32WithoutAMinimumTakesZeroAndLess)
{
  EXPECT_FLOAT_EQ(typedOverFive<float32_t>(sen::Float32Type::get(), "-5"), -5.0F);
  EXPECT_FLOAT_EQ(typedOverFive<float32_t>(sen::Float32Type::get(), "0"), 0.0F);
}

/// @test
/// A quantity of signed whole numbers without a minimum takes values below zero.
TEST(QuantityVisitor, ASignedNumberWithoutAMinimumTakesLessThanZero)
{
  EXPECT_EQ(typedOverFive<int32_t>(sen::Int32Type::get(), "-5"), -5);
}

/// @test
/// A quantity of unsigned whole numbers without a minimum takes zero.
TEST(QuantityVisitor, AnUnsignedNumberWithoutAMinimumTakesZero)
{
  EXPECT_EQ(typedOverFive<uint32_t>(sen::UInt32Type::get(), "0"), 0U);
}

/// @test
/// A value below the minimum of a quantity becomes the minimum.
TEST(QuantityVisitor, AValueBelowTheMinimumBecomesTheMinimum)
{
  EXPECT_DOUBLE_EQ(typedOverFive<float64_t>(sen::Float64Type::get(), "-5", -2.0), -2.0);
}

/// @test
/// The field of a signed number of 64 bits shows and takes more than 32 bits hold.
TEST(QuantityVisitor, ASignedNumberOf64BitsIsShownAndTakenWhole)
{
  const auto text = shown<int64_t>(sen::Int64Type::get(), -9'000'000'000);

  EXPECT_NE(text.find("-9000000000"), std::string::npos) << text;
  EXPECT_EQ(typedOverFive<int64_t>(sen::Int64Type::get(), "-8000000000"), -8'000'000'000);
}

/// @test
/// The field of an unsigned number of 64 bits shows and takes more than 32 bits hold.
TEST(QuantityVisitor, AnUnsignedNumberOf64BitsIsShownAndTakenWhole)
{
  const auto text = shown<uint64_t>(sen::UInt64Type::get(), 9'000'000'000U);

  EXPECT_NE(text.find("9000000000"), std::string::npos) << text;
  EXPECT_EQ(typedOverFive<uint64_t>(sen::UInt64Type::get(), "8000000000"), 8'000'000'000U);
}

}  // namespace
