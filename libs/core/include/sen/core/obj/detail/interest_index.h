// === interest_index.h ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_CORE_OBJ_DETAIL_INTEREST_INDEX_H
#define SEN_CORE_OBJ_DETAIL_INTEREST_INDEX_H

// sen
#include "sen/core/obj/interest.h"

// std
#include <unordered_map>

namespace sen::impl
{

/// Finds the element that serves an interest without comparing the text of every query.
/// The id of an interest is a hash of its text, so two texts can share one: the texts of the
/// elements with the same id are compared as well. Does not own the elements and takes no lock.
/// T has to provide getInterest().
template <typename T>
class InterestIndex
{
public:
  void add(T& element) { elements_.emplace(element.getInterest().getId(), &element); }

  void remove(const T& element)
  {
    const auto [first, last] = elements_.equal_range(element.getInterest().getId());
    for (auto itr = first; itr != last; ++itr)
    {
      if (itr->second == &element)
      {
        elements_.erase(itr);
        return;
      }
    }
  }

  void clear() noexcept { elements_.clear(); }

  /// The element with the same query text, or nullptr if there is none.
  [[nodiscard]] T* find(const Interest& interest) const
  {
    const auto [first, last] = elements_.equal_range(interest.getId());
    for (auto itr = first; itr != last; ++itr)
    {
      if (itr->second->getInterest() == interest)
      {
        return itr->second;
      }
    }
    return nullptr;
  }

private:
  std::unordered_multimap<InterestId, T*> elements_;
};

}  // namespace sen::impl

#endif  // SEN_CORE_OBJ_DETAIL_INTEREST_INDEX_H
