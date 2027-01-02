// === announced_object_ids.h ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_KERNEL_SRC_BUS_ANNOUNCED_OBJECT_IDS_H
#define SEN_LIBS_KERNEL_SRC_BUS_ANNOUNCED_OBJECT_IDS_H

// sen
#include "sen/core/obj/object.h"

// std
#include <bitset>
#include <cstddef>

namespace sen::kernel::impl
{

/// Remembers which object ids a remote participant has announced, in a fixed amount of memory.
///
/// Ids that share their lowest bits share a mark, so an id that was never announced can be reported as announced. An
/// announced id is always reported. Marks are never taken back, because a proxy can outlive the removal of its object
/// and still receives updates. So the more ids a participant announces over time, the fewer are ruled out.
/// It has no lock of its own: the caller guards both functions.
class AnnouncedObjectIds
{
public:
  void add(ObjectId id) noexcept { marks_[indexOf(id)] = true; }

  /// False only if the id was never added.
  [[nodiscard]] bool mayContain(ObjectId id) const noexcept { return marks_[indexOf(id)]; }

private:
  static constexpr std::size_t markCount = 65536U;

  // Object ids are random, so their lowest bits spread evenly.
  [[nodiscard]] static std::size_t indexOf(ObjectId id) noexcept { return id.get() % markCount; }

private:
  std::bitset<markCount> marks_;
};

}  // namespace sen::kernel::impl

#endif  // SEN_LIBS_KERNEL_SRC_BUS_ANNOUNCED_OBJECT_IDS_H
