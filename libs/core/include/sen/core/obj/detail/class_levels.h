// === class_levels.h ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_CORE_OBJ_DETAIL_CLASS_LEVELS_H
#define SEN_CORE_OBJ_DETAIL_CLASS_LEVELS_H

// std
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace sen::impl
{

/// A set of the generated classes that an object is made of, one bit for each step of the inheritance.
using ClassLevels = std::uint32_t;

constexpr ClassLevels allClassLevels = ~ClassLevels {0U};

/// The bit of a class. All the classes from the 31st step on share the last one.
[[nodiscard]] constexpr ClassLevels getClassLevelBit(std::size_t level) noexcept
{
  return ClassLevels {1U} << std::min<std::size_t>(level, 31U);
}

}  // namespace sen::impl

#endif  // SEN_CORE_OBJ_DETAIL_CLASS_LEVELS_H
