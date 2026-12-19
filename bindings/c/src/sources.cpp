// === sources.cpp =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// implementation
#include "handles.h"
#include "held_handles.h"
#include "last_error.h"
#include "sources.h"

// sen
#include "sen/core/io/util.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component_api.h"

// generated
#include "stl/sen/kernel/basic_types.stl.h"

// std
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{

using sen::c::impl::fail;
using sen::c::impl::guard;

}  // namespace

extern "C"
{

sen_status sen_host_source_take(sen_host host, const char* address, sen_source* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (host == nullptr || address == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "host, address and out are required");
      }
      *out = nullptr;

      sen::c::impl::ObjectOwner* owner = sen::c::impl::toOwner(host);
      if (owner == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "that handle is not a host");
      }
      if (const sen_status checked = owner->checkRunnerEntry(); checked != SEN_OK)
      {
        return checked;
      }
      if (const sen_status made = owner->checkMaker(); made != SEN_OK)
      {
        return made;
      }
      sen::kernel::KernelApi* api = owner->kernelApi();
      if (api == nullptr)
      {
        return fail(SEN_E_STATE, "the host has no running kernel to take a source from");
      }

      // Read as Sen reads an address, a session and a bus around one '.': the shape tells a malformed address from a
      // failure, whatever Sen's message says.
      const std::string text(address);
      const std::vector<std::string> parts = sen::impl::split(text, '.');
      if (parts.size() != 2U)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "invalid bus address '" + text + "': a session and a bus joined by a '.'");
      }

      std::shared_ptr<sen::ObjectSource> source = api->getSource(sen::kernel::BusAddress {parts[0], parts[1]});
      if (source == nullptr)
      {
        return fail(SEN_E_INTERNAL, "the kernel gave no source for that address");
      }
      *out = owner->heldHandles()
               .addSource(std::make_unique<sen::c::impl::SourceRecord>(std::move(source), *owner))
               .handle();

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_source_release(sen_source source)
{
  return guard(
    [&]() -> sen_status
    {
      if (source == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "source is required");
      }

      auto* record = sen::c::impl::toSourceRecord(source);
      if (const sen_status checked = record->owner().checkRunnerEntry(); checked != SEN_OK)
      {
        return checked;
      }
      if (record->isReleased())
      {
        return fail(SEN_E_STATE, "the source has already been released");
      }
      if (record->owner().heldHandles().publishesOn(record))
      {
        return fail(SEN_E_STATE, "objects of this host are published on the source; remove them first");
      }

      record->release();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
