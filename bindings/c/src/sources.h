// === sources.h =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_SOURCES_H
#define SEN_C_SOURCES_H

#include "sen/c/sen.h"

// implementation
#include "handles.h"

// sen
#include "sen/core/obj/object_source.h"

// std
#include <memory>
#include <utility>

namespace sen::c::impl
{

/// What a source handle names: this library's reference to Sen's source and the host whose runner may use it.
/// sen_source_release or the host's release drops the reference; the record lives on with the host, so a late handle
/// answers DETACHED.
class SourceRecord final
{
  SEN_NOCOPY_NOMOVE(SourceRecord)

public:
  SourceRecord(std::shared_ptr<sen::ObjectSource> source, ObjectOwner& owner) noexcept
    : source_(std::move(source)), owner_(&owner)
  {
  }
  ~SourceRecord() = default;

public:
  [[nodiscard]] sen_source handle() noexcept
  {
    return reinterpret_cast<sen_source>(this);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
  }

  [[nodiscard]] const std::shared_ptr<sen::ObjectSource>& source() const noexcept { return source_; }
  [[nodiscard]] ObjectOwner& owner() const noexcept { return *owner_; }
  [[nodiscard]] bool isReleased() const noexcept { return source_ == nullptr; }
  void release() noexcept { source_.reset(); }

private:
  std::shared_ptr<sen::ObjectSource> source_;
  ObjectOwner* owner_;
};

[[nodiscard]] inline SourceRecord* toSourceRecord(sen_source handle) noexcept
{
  return reinterpret_cast<SourceRecord*>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

}  // namespace sen::c::impl

#endif  // SEN_C_SOURCES_H
