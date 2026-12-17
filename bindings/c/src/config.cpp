// === config.cpp ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// implementation
#include "counts.h"
#include "handles.h"
#include "last_error.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/meta/var.h"
#include "sen/kernel/bootloader.h"
#include "sen/kernel/component_api.h"

// spdlog
#include <spdlog/logger.h>  // IWYU pragma: keep

// std
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

namespace
{

using sen::c::impl::ComponentRecord;
using sen::c::impl::ConfigRecord;
using sen::c::impl::fail;
using sen::c::impl::guard;

/// The rate of a component that names no period, and its period computed as Sen's loader computes it for a build
/// entry without freqHz. Sen keeps both inside the loader, so these are copies, and a test holds them together.
constexpr float defaultFreqHz = 30.0F;
constexpr auto defaultPeriodNs = sen::Duration::fromHertz(defaultFreqHz).getNanoseconds();

/// Says what Sen's loader says of such a build entry, and names the component. Through Sen's getOrCreateLogger,
/// which reaches the unnamed logger the loader writes to; this library's own spdlog calls may see another registry.
void warnOfDefaultRate(const char* component)
{
  sen::kernel::KernelApi::getOrCreateLogger("")->warn(
    "component frequency not set. Defaulting to {} Hz (component '{}')", defaultFreqHz, component);
}

[[nodiscard]] sen_status takeConfig(std::unique_ptr<sen::kernel::Bootloader> loader, sen_config* out)
{
  auto record = std::make_unique<ConfigRecord>(loader->getConfig());
  *out = sen::c::impl::toHandle(record.release());
  sen::c::impl::clearLastError();
  return SEN_OK;
}

}  // namespace

extern "C"
{

sen_status sen_config_take_from_yaml_file(const char* path, sen_config* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (path == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "path and out are required");
      }
      *out = nullptr;

      return takeConfig(sen::kernel::Bootloader::fromYamlFile(std::filesystem::path(path), false), out);
    });
}

sen_status sen_config_take_from_yaml_string(const char* yaml, sen_config* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (yaml == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "yaml and out are required");
      }
      *out = nullptr;

      return takeConfig(sen::kernel::Bootloader::fromYamlString(std::string(yaml), false), out);
    });
}

sen_status sen_config_add_component(sen_config config,
                                    const sen_component_desc* desc,
                                    const sen_component_hooks* hooks,
                                    sen_component* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (config == nullptr || desc == nullptr || hooks == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "config, desc, hooks and out are required");
      }
      *out = nullptr;

      if (desc->size != sizeof(sen_component_desc) || hooks->size != sizeof(sen_component_hooks))
      {
        return fail(SEN_E_INVALID_ARGUMENT,
                    "desc.size and hooks.size must be this library's sizeof(sen_component_desc) and "
                    "sizeof(sen_component_hooks)");
      }

      if (desc->name == nullptr || *desc->name == '\0')
      {
        return fail(SEN_E_REFUSED, "a component needs a name: it is how the kernel and its peers know it");
      }

      if (desc->group == 0U)
      {
        return fail(SEN_E_REFUSED, "group 0 is refused: the kernel brings groups up from 1 and never reaches it");
      }

      if (desc->cycle_ns < 0)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "cycle_ns is the loop's period and cannot be negative");
      }

      auto* record = sen::c::impl::toConfigRecord(config);

      for (const auto& existing: record->components)
      {
        if (existing->name() == desc->name)
        {
          return fail(SEN_E_INVALID_ARGUMENT, "a component of that name is already in this configuration");
        }
      }

      sen::VarMap params;
      if (desc->params_yaml != nullptr && *desc->params_yaml != '\0')
      {
        params = sen::kernel::getConfigAsVarFromYaml(std::string(desc->params_yaml), std::filesystem::path {}, false);
      }

      // A component that names no period turns at Sen's default rate.
      sen_component_desc paced = *desc;
      if (paced.cycle_ns == 0)
      {
        paced.cycle_ns = defaultPeriodNs;
        warnOfDefaultRate(paced.name);
      }

      auto component = std::make_shared<ComponentRecord>(paced, *hooks, std::move(params));
      try
      {
        record->components.push_back(component);
        sen::c::impl::rememberForBinding(component);
      }
      catch (...)
      {
        // The configuration lets the component's record go and the binding keeps its user (see disownUser).
        if (!record->components.empty() && record->components.back() == component)
        {
          record->components.pop_back();
        }
        component->disownUser();
        throw;
      }
      *out = component->handle();

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_config_set_kernel_hooks(sen_config config, const sen_kernel_hooks* hooks)
{
  return guard(
    [&]() -> sen_status
    {
      if (config == nullptr || hooks == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "config and hooks are required");
      }

      if (hooks->size != sizeof(sen_kernel_hooks))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "hooks.size is not this library's sizeof(sen_kernel_hooks)");
      }

      auto* record = sen::c::impl::toConfigRecord(config);
      if (record->kernelHooksSet)
      {
        return fail(SEN_E_STATE, "the kernel hooks have already been set on this configuration");
      }

      record->kernelHooks = *hooks;
      record->kernelHooksSet = true;
      sen::c::impl::holdUser(hooks->user_free);
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_config_release(sen_config config)
{
  return guard(
    [&]() -> sen_status
    {
      if (config == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "config is required");
      }

      // The component handles this configuration made outlive it: each one is the binding's until it releases it, so a
      // configuration can be abandoned without leaking a record.
      const std::unique_ptr<ConfigRecord> taken(sen::c::impl::toConfigRecord(config));
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
