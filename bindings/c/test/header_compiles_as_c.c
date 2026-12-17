// === header_compiles_as_c.c ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The public header is a C header in a library a C++ compiler builds. This file is compiled as C: it includes the
// header and uses enough of it that the include is not dropped, so the suite fails to build if a C compiler
// cannot read the header.

#include "layout_assertions.h"  // IWYU pragma: keep (its static_asserts are what it is for)
#include "sen/c/sen.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

uint32_t senCTestHeaderCompilesAsC(void);

static sen_status senCTestHook(void* user, sen_component component)
{
  (void)user;
  (void)component;
  return SEN_OK;
}

uint32_t senCTestHeaderCompilesAsC(void)
{
  sen_status status = SEN_OK;
  sen_bool truth = 1U;
  sen_abi_struct kind = SEN_ABI_STRUCT_COMPONENT_DESC;
  sen_pass pass = SEN_PASS_DONE;

  sen_component_desc desc;
  sen_component_hooks hooks;
  sen_kernel_hooks kernelHooks;
  sen_dr_config drConfig;
  sen_dr_threshold drThreshold;
  sen_config config = NULL;
  sen_kernel kernel = NULL;
  sen_timestamp_ns when = 0;
  sen_duration_ns period = 0;

  memset(&desc, 0, sizeof desc);
  memset(&hooks, 0, sizeof hooks);
  memset(&kernelHooks, 0, sizeof kernelHooks);
  memset(&drConfig, 0, sizeof drConfig);
  memset(&drThreshold, 0, sizeof drThreshold);
  drConfig.size = (uint32_t)sizeof drConfig;
  drThreshold.size = (uint32_t)sizeof drThreshold;
  drThreshold.reference_system = SEN_DR_WORLD;

  desc.size = (uint32_t)sizeof desc;
  desc.name = "in C";
  desc.group = 2U;
  desc.cycle_ns = 1000000;
  hooks.size = (uint32_t)sizeof hooks;
  hooks.cycle = &senCTestHook;
  kernelHooks.size = (uint32_t)sizeof kernelHooks;
  kernelHooks.thread_starting = &senCTestHook;

  (void)config;
  (void)kernel;

  return (uint32_t)status + (uint32_t)truth + (uint32_t)kind + (uint32_t)pass + SEN_ABI_VERSION + desc.size +
         hooks.size + kernelHooks.size + (uint32_t)when + (uint32_t)period + drConfig.size + drThreshold.size +
         SEN_DR_SITUATION_BYTES;
}
