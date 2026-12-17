// === types.cpp =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// implementation
#include "bounded_writer.h"
#include "handles.h"
#include "last_error.h"
#include "objects.h"

// sen
#include "sen/core/base/hash32.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/custom_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_registry.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/type_specs_utils.h"

// generated
#include "stl/sen/kernel/type_specs.stl.h"

// std
#include <cstddef>
#include <cstdint>
#include <string>

namespace
{

using sen::c::impl::BoundedWriter;
using sen::c::impl::fail;
using sen::c::impl::guard;

/// Sen's own spec through Sen's own generated writer: the pair that writes a recording's type table, so
/// one decoder serves a live kernel and a recording alike.
[[nodiscard]] sen_status writeDescription(const sen::CustomType& type, uint8_t* out, size_t cap, size_t* needed)
{
  BoundedWriter writer(out, cap);
  sen::OutputStream stream(writer);
  sen::SerializationTraits<sen::kernel::CustomTypeSpec>::write(stream, sen::kernel::makeCustomTypeSpec(&type));

  *needed = writer.needed();
  if (writer.overflowed())
  {
    return fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for this type's description");
  }

  sen::c::impl::clearLastError();
  return SEN_OK;
}

}  // namespace

extern "C"
{

sen_status sen_member_id(sen_member_kind kind, const char* name, uint32_t* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (name == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "name and out are required");
      }
      if (*name == '\0')
      {
        return fail(SEN_E_INVALID_ARGUMENT, "a member name cannot be empty");
      }

      // Sen's own seeds and Sen's own hash, by the call its Property, Method, Event and ClassType make.
      const std::string text(name);
      switch (kind)
      {
        case SEN_MEMBER_PROPERTY:
          *out = sen::hashCombine(sen::propertyHashSeed, text);
          break;
        case SEN_MEMBER_METHOD:
          *out = sen::hashCombine(sen::methodHashSeed, text);
          break;
        case SEN_MEMBER_EVENT:
          *out = sen::hashCombine(sen::eventHashSeed, text);
          break;
        case SEN_MEMBER_CLASS:
          *out = sen::hashCombine(sen::hashSeed, text);
          break;
        default:
          return fail(SEN_E_INVALID_ARGUMENT, "kind must name a property, a method, an event or a class");
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_host_type_describe(sen_host host, const char* qualified_name, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      if (host == nullptr || qualified_name == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "host, qualified_name, out and needed are required");
      }
      *needed = 0U;

      sen::c::impl::ObjectOwner* owner = sen::c::impl::toOwner(host);
      if (owner == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "that handle is not a host");
      }
      if (const sen_status checked = owner->checkRunnerEntry(); checked != SEN_OK)
      {
        return checked;
      }
      sen::kernel::KernelApi* api = owner->kernelApi();
      if (api == nullptr)
      {
        return fail(SEN_E_STATE, "the host has no running kernel whose registry to read");
      }

      const auto found = api->getTypes().get(std::string(qualified_name));
      const sen::CustomType* custom = found.has_value() ? (*found)->asCustomType() : nullptr;
      if (custom == nullptr)
      {
        return fail(SEN_E_NOT_FOUND, "the kernel's registry holds no type of that qualified name");
      }
      return writeDescription(*custom, out, cap, needed);
    });
}

sen_status sen_object_class_describe(sen_object obj, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      if (obj == nullptr || out == nullptr || needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "obj, out and needed are required");
      }
      *needed = 0U;

      auto* record = sen::c::impl::toObjectRecord(obj);
      if (const sen_status checked = record->checkRunnerEntry(); checked != SEN_OK)
      {
        return checked;
      }

      return writeDescription(*record->object().getClass(), out, cap, needed);
    });
}

}  // extern "C"
