// === owned_fixture.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "owned_fixture.h"

// the C++ owner of a Drone, whose hook limit the binding's applies
#include "drone_impl.h"

// test support
#include "publishing_support.h"

// the C library
#include "sen/c/sen.h"

// sen
#include "sen/core/meta/class_type.h"

// std
#include <cstddef>
#include <cstdint>
#include <thread>
#include <tuple>

namespace sen::bindings::publishing
{

extern "C"
{

static sen_bool acceptsSpeed(void* user, sen_object self, uint32_t property, const uint8_t* value, size_t len)
{
  auto& binding = recordOf<Binding>(user);
  binding.onHookThread();
  ++binding.checks;
  if (binding.whenAccepting)
  {
    binding.whenAccepting(self);
  }
  if (property != propertyId(drone(), "cruiseSpeed") || len != sizeof(double))
  {
    return 0U;
  }
  return decode<double>(value, len) <= airfield::DroneImpl::hookLimit ? 1U : 0U;
}

static void onRegistered(void* user, sen_object self)
{
  auto& binding = recordOf<Binding>(user);
  binding.onHookThread();
  ++binding.registered;
  if (binding.whenRegistered)
  {
    binding.whenRegistered(self);
  }
}

static void onUpdate(void* user, sen_object self)
{
  auto& binding = recordOf<Binding>(user);
  binding.onHookThread();
  ++binding.updates;
  if (binding.whenUpdated)
  {
    binding.whenUpdated(self);
  }
}

static void onPreDrain(void* user, sen_object self)
{
  auto& binding = recordOf<Binding>(user);
  binding.onHookThread();
  if (binding.whenPreDrained)
  {
    binding.whenPreDrained(self);
  }
}

static void onPreCommit(void* user, sen_object self)
{
  auto& binding = recordOf<Binding>(user);
  binding.onHookThread();
  if (binding.whenPreCommitted)
  {
    binding.whenPreCommitted(self);
  }
}

static void onUnregistered(void* user, sen_object self)
{
  auto& binding = recordOf<Binding>(user);
  binding.onHookThread();
  ++binding.unregistered;
  if (binding.whenUnregistered)
  {
    binding.whenUnregistered(self);
  }
}

static void onRefused(void* user, sen_object self, int32_t reason, const char* detail)
{
  std::ignore = detail;
  auto& binding = recordOf<Binding>(user);
  binding.onHookThread();
  binding.refusalReason = reason;
  ++binding.refusals;
  if (binding.whenRefused)
  {
    binding.whenRefused(self);
  }
}

static void freeBinding(void* user)
{
  auto& binding = recordOf<Binding>(user);
  binding.onHookThread();
  ++binding.freed;
}

static sen_status onOwnerCycle(void* user, sen_component component)
{
  auto* owner = static_cast<Owner*>(user);
  owner->tasks.runAll(component);
  if (!owner->cycled)
  {
    // Once, before up: the test reads the runner after up, so the write is ordered before every read.
    owner->cycled = true;
    owner->runner = std::this_thread::get_id();
    owner->up.set_value();
  }
  return SEN_OK;
}

}  // extern "C"

Table tableFor(const sen::ClassType& type, Binding& binding, bool withDrainAndCommit)
{
  Table result = tableWithBodies(type, binding);
  result.table.user_free = &freeBinding;
  result.table.accepts = &acceptsSpeed;
  result.table.registered = &onRegistered;
  result.table.update = &onUpdate;
  result.table.unregistered = &onUnregistered;
  result.table.on_publication_refused = &onRefused;
  if (withDrainAndCommit)
  {
    result.table.pre_drain = &onPreDrain;
    result.table.pre_commit = &onPreCommit;
  }
  return result;
}

sen_component_hooks ownerHooks(Owner& owner)
{
  sen_component_hooks hooks {};
  hooks.size = static_cast<uint32_t>(sizeof(sen_component_hooks));
  hooks.user = &owner;
  hooks.cycle = &onOwnerCycle;
  return hooks;
}

}  // namespace sen::bindings::publishing
