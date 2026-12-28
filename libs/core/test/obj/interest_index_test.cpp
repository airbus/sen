// === interest_index_test.cpp =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/meta/type_registry.h"
#include "sen/core/obj/detail/interest_index.h"
#include "sen/core/obj/interest.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{

std::shared_ptr<sen::Interest> makeInterest(const std::string& name)
{
  return sen::Interest::make("SELECT * FROM session.bus WHERE prop1 = \"" + name + "\"", sen::CustomTypeRegistry());
}

/// Counts how often its interest is looked at.
class Element
{
public:
  explicit Element(std::shared_ptr<sen::Interest> interest): interest_(std::move(interest)) {}

  [[nodiscard]] const sen::Interest& getInterest() const noexcept
  {
    ++looks;
    return *interest_;
  }

  static inline std::size_t looks = 0U;  // NOLINT(misc-non-private-member-variables-in-classes)

private:
  std::shared_ptr<sen::Interest> interest_;
};

/// Two names whose queries have the same id.
constexpr auto* firstOfSharedId = "aspjwwk";
constexpr auto* secondOfSharedId = "rnrsgud";

}  // namespace

/// @test
/// Compares no text for a query that is not there, and one for a query that is, whatever the number
/// of queries.
/// @requirements(SEN-363)
TEST(InterestIndex, FindDoesNotLookAtOtherQueries)
{
  constexpr std::size_t count = 1000U;

  std::vector<std::unique_ptr<Element>> elements;
  sen::impl::InterestIndex<Element> index;
  for (std::size_t i = 0U; i < count; ++i)
  {
    elements.push_back(std::make_unique<Element>(makeInterest(std::to_string(i))));
    index.add(*elements.back());
  }

  Element::looks = 0U;
  EXPECT_EQ(index.find(*makeInterest("absent")), nullptr);
  EXPECT_EQ(Element::looks, 0U);

  EXPECT_EQ(index.find(*makeInterest("500")), elements[500U].get());
  EXPECT_EQ(Element::looks, 1U);
}

/// @test
/// Tells apart two queries with different texts and the same id, also after one of them is removed.
/// @requirements(SEN-363)
TEST(InterestIndex, TwoQueriesWithTheSameId)
{
  const auto firstInterest = makeInterest(firstOfSharedId);
  const auto secondInterest = makeInterest(secondOfSharedId);
  ASSERT_EQ(firstInterest->getId(), secondInterest->getId());

  Element first(firstInterest);
  Element second(secondInterest);
  sen::impl::InterestIndex<Element> index;

  index.add(first);
  EXPECT_EQ(index.find(*firstInterest), &first);
  EXPECT_EQ(index.find(*secondInterest), nullptr);

  index.add(second);
  EXPECT_EQ(index.find(*firstInterest), &first);
  EXPECT_EQ(index.find(*secondInterest), &second);

  index.remove(first);
  EXPECT_EQ(index.find(*firstInterest), nullptr);
  EXPECT_EQ(index.find(*secondInterest), &second);

  index.clear();
  EXPECT_EQ(index.find(*secondInterest), nullptr);
}
