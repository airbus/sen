// === component.cpp ===================================================================================================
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

// sen
#include "sen/core/base/span.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/type_traits.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/source_info.h"

// generated
#include "stl/sen/kernel/basic_types.stl.h"

// std
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace
{

using sen::c::impl::fail;
using sen::c::impl::guard;
using sen::c::impl::ObjectOwner;

/// The check every host read starts with: the arguments, that the handle is a host, the host's own check, and for a
/// read from the cycle the RunApi, which a pipeline's object holds from its first update on.
[[nodiscard]] sen_status enterHost(sen_host host, const void* out, bool fromTheCycle, ObjectOwner** owner)
{
  if (host == nullptr || out == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "host and the out parameter are required");
  }
  *owner = sen::c::impl::toOwner(host);
  if (*owner == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "that handle is not a host");
  }
  if (const sen_status checked = (*owner)->checkRunnerEntry(); checked != SEN_OK)
  {
    return checked;
  }
  if (fromTheCycle && (*owner)->runApi() == nullptr)
  {
    return fail(SEN_E_STATE, "Sen gives this to a pipeline's object in its update hook, not before its first update");
  }
  if ((*owner)->kernelApi() == nullptr)
  {
    return fail(SEN_E_STATE, "the host is not running");
  }
  return SEN_OK;
}

/// For an entry that answers one NUL-terminated string: the size is reported whether or not the buffer holds it, and
/// a short buffer is told before anything is written.
[[nodiscard]] sen_status writeString(const std::string& value, char* out, size_t cap, size_t* needed, const char* what)
{
  if (needed == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "needed is required");
  }

  *needed = value.size() + 1U;
  if (cap < *needed)
  {
    return fail(SEN_E_BUFFER_TOO_SMALL, what);
  }

  std::memcpy(out, value.c_str(), value.size() + 1U);
  sen::c::impl::clearLastError();
  return SEN_OK;
}

/// A NUL-separated list with one more NUL ending it, so an empty list is a single NUL byte.
[[nodiscard]] sen_status writeNameList(const std::vector<std::string>& names,
                                       char* out,
                                       size_t cap,
                                       size_t* needed,
                                       const char* what)
{
  if (needed == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "needed is required");
  }

  size_t total = 1U;  // the NUL that ends the list, which an empty list is all of
  for (const auto& name: names)
  {
    total += name.size() + 1U;
  }
  *needed = total;

  if (cap < total)
  {
    return fail(SEN_E_BUFFER_TOO_SMALL, what);
  }

  size_t at = 0U;
  for (const auto& name: names)
  {
    std::memcpy(out + at, name.c_str(), name.size() + 1U);
    at += name.size() + 1U;
  }
  out[at] = '\0';

  sen::c::impl::clearLastError();
  return SEN_OK;
}

/// A sequence of Sen structs as Sen writes them: a uint32 count, then each value through the writer the
/// generator emits for its type, so nothing here restates a Sen type's layout.
template <typename T>
[[nodiscard]] sen_status writeRecords(const sen::Span<const T>& records,
                                      uint8_t* out,
                                      size_t cap,
                                      size_t* needed,
                                      const char* what)
{
  if (needed == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "needed is required");
  }

  sen::c::impl::BoundedWriter writer(out, cap);
  sen::OutputStream stream(writer);
  stream.writeUInt32(static_cast<uint32_t>(records.size()));
  for (const auto& record: records)
  {
    sen::SerializationTraits<T>::write(stream, record);
  }

  *needed = writer.needed();
  if (writer.overflowed())
  {
    return fail(SEN_E_BUFFER_TOO_SMALL, what);
  }

  sen::c::impl::clearLastError();
  return SEN_OK;
}

}  // namespace

extern "C"
{

sen_status sen_component_report_failure(sen_component component, const char* what)
{
  return guard(
    [&]() -> sen_status
    {
      if (component == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "component is required");
      }

      sen::c::impl::toComponentRecord(component)->recordFailure(what);
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_component_release(sen_component component)
{
  return guard(
    [&]() -> sen_status
    {
      if (component == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "component is required");
      }

      if (!sen::c::impl::forgetForBinding(sen::c::impl::toComponentRecord(component)))
      {
        return fail(SEN_E_STATE, "the configuration or the kernel that owns this component is still alive");
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_host_time(sen_host host, sen_timestamp_ns* out)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, true, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }

      *out = owner->runApi()->getTime().sinceEpoch().getNanoseconds();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_host_start_time(sen_host host, sen_timestamp_ns* out)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, true, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }

      *out = owner->runApi()->getStartTime().sinceEpoch().getNanoseconds();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_host_target_cycle(sen_host host, sen_duration_ns* out, sen_bool* present)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, true, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }
      if (present == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "present is required");
      }

      const auto cycle = owner->cycleTime();
      *present = cycle.has_value() ? 1U : 0U;
      *out = cycle.has_value() ? cycle->getNanoseconds() : 0;
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_host_stop_requested(sen_host host, sen_bool* out)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, true, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }

      *out = owner->runApi()->stopRequested().load() ? 1U : 0U;
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_host_is_virtual_time(sen_host host, sen_bool* out)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, false, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }

      // The run mode the configuration named when the kernel was built, which is settled before any
      // component runs and cannot change under it.
      const auto* record = owner->kernelRecord();
      *out = record != nullptr && record->isVirtualTime() ? 1U : 0U;
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_host_sessions(sen_host host, char* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, false, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }
      if (needed == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "needed is required");
      }

      return writeNameList(owner->kernelApi()->getSessionsDiscoverer().getDetectedSources(),
                           out,
                           cap,
                           needed,
                           "the buffer is too short for the detected sessions");
    });
}

sen_status sen_host_configured_buses(sen_host host, char* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, false, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }

      // "session.bus" is the spelling the source entry takes back, so an address read here can be handed
      // straight to it.
      std::vector<std::string> addresses;
      for (const auto& address: owner->kernelApi()->getConfiguredBusAddresses())
      {
        addresses.push_back(address.sessionName + "." + address.busName);
      }

      return writeNameList(addresses, out, cap, needed, "the buffer is too short for the configured buses");
    });
}

sen_status sen_host_app_name(sen_host host, char* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, false, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }

      return writeString(
        owner->kernelApi()->getAppName(), out, cap, needed, "the buffer is too short for the application name");
    });
}

sen_status sen_host_config_file_path(sen_host host, char* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, false, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }

      return writeString(owner->kernelApi()->getConfigFilePath().string(),
                         out,
                         cap,
                         needed,
                         "the buffer is too short for the configuration file's path");
    });
}

sen_status sen_host_imported_packages(sen_host host, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, true, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }

      return writeRecords(
        owner->runApi()->getImportedPackages(), out, cap, needed, "the buffer is too short for the imported packages");
    });
}

sen_status sen_host_loaded_components(sen_host host, uint8_t* out, size_t cap, size_t* needed)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, true, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }

      return writeRecords(
        owner->runApi()->getLoadedComponents(), out, cap, needed, "the buffer is too short for the loaded components");
    });
}

sen_status sen_host_transport_version(sen_host host, uint32_t* out, sen_bool* present)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectOwner* owner = nullptr;
      const sen_status checked = enterHost(host, out, true, &owner);
      if (checked != SEN_OK)
      {
        return checked;
      }
      if (present == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "present is required");
      }

      const std::optional<uint32_t> version = owner->runApi()->getTransportProtocolVersion();
      *present = version.has_value() ? 1U : 0U;
      *out = version.value_or(0U);

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
