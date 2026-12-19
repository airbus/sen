// === abi.cpp =========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// implementation
#include "last_error.h"

// std
#include <cstddef>
#include <cstdint>
#include <iterator>

namespace
{

// A 32-bit host is refused: size_t appears in this surface's signatures and the structs are laid out and asserted
// for 64-bit pointers.
constexpr bool hostIsSixtyFourBit = sizeof(void*) == 8U && sizeof(size_t) == 8U;

// Each layout is the struct's size followed by every field offset in declaration order. A binding compares these
// with its own declarations and reports a mismatch itself.
constexpr uint32_t componentDescLayout[] = {
  static_cast<uint32_t>(sizeof(sen_component_desc)),
  static_cast<uint32_t>(offsetof(sen_component_desc, size)),
  static_cast<uint32_t>(offsetof(sen_component_desc, group)),
  static_cast<uint32_t>(offsetof(sen_component_desc, name)),
  static_cast<uint32_t>(offsetof(sen_component_desc, params_yaml)),
  static_cast<uint32_t>(offsetof(sen_component_desc, cycle_ns)),
  static_cast<uint32_t>(offsetof(sen_component_desc, real_time_only)),
  static_cast<uint32_t>(offsetof(sen_component_desc, reserved)),
  static_cast<uint32_t>(offsetof(sen_component_desc, reserved1)),
};

constexpr uint32_t componentHooksLayout[] = {
  static_cast<uint32_t>(sizeof(sen_component_hooks)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, size)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, reserved0)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, user)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, user_free)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, preload)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, load)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, init)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, run_starting)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, cycle)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, run_ended)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, unload)),
  static_cast<uint32_t>(offsetof(sen_component_hooks, post_unload_cleanup)),
};

constexpr uint32_t kernelHooksLayout[] = {
  static_cast<uint32_t>(sizeof(sen_kernel_hooks)),
  static_cast<uint32_t>(offsetof(sen_kernel_hooks, size)),
  static_cast<uint32_t>(offsetof(sen_kernel_hooks, reserved0)),
  static_cast<uint32_t>(offsetof(sen_kernel_hooks, user)),
  static_cast<uint32_t>(offsetof(sen_kernel_hooks, user_free)),
  static_cast<uint32_t>(offsetof(sen_kernel_hooks, thread_starting)),
  static_cast<uint32_t>(offsetof(sen_kernel_hooks, thread_ending)),
};

constexpr uint32_t storeViewLayout[] = {
  static_cast<uint32_t>(sizeof(sen_store_view)),
  static_cast<uint32_t>(offsetof(sen_store_view, size)),
  static_cast<uint32_t>(offsetof(sen_store_view, reserved0)),
  static_cast<uint32_t>(offsetof(sen_store_view, generation)),
  static_cast<uint32_t>(offsetof(sen_store_view, cycle)),
  static_cast<uint32_t>(offsetof(sen_store_view, set_count)),
  static_cast<uint32_t>(offsetof(sen_store_view, set_size)),
  static_cast<uint32_t>(offsetof(sen_store_view, sets)),
  static_cast<uint32_t>(offsetof(sen_store_view, added_count)),
  static_cast<uint32_t>(offsetof(sen_store_view, removed_count)),
  static_cast<uint32_t>(offsetof(sen_store_view, slot_size)),
  static_cast<uint32_t>(offsetof(sen_store_view, reserved1)),
  static_cast<uint32_t>(offsetof(sen_store_view, added)),
  static_cast<uint32_t>(offsetof(sen_store_view, removed)),
  static_cast<uint32_t>(offsetof(sen_store_view, mapped_bytes)),
  static_cast<uint32_t>(offsetof(sen_store_view, changed_count)),
  static_cast<uint32_t>(offsetof(sen_store_view, change_size)),
  static_cast<uint32_t>(offsetof(sen_store_view, changed)),
  static_cast<uint32_t>(offsetof(sen_store_view, masks)),
};

constexpr uint32_t storeSetLayout[] = {
  static_cast<uint32_t>(sizeof(sen_store_set)),
  static_cast<uint32_t>(offsetof(sen_store_set, size)),
  static_cast<uint32_t>(offsetof(sen_store_set, class_id)),
  static_cast<uint32_t>(offsetof(sen_store_set, column_count)),
  static_cast<uint32_t>(offsetof(sen_store_set, column_size)),
  static_cast<uint32_t>(offsetof(sen_store_set, columns)),
  static_cast<uint32_t>(offsetof(sen_store_set, count)),
  static_cast<uint32_t>(offsetof(sen_store_set, capacity)),
  static_cast<uint32_t>(offsetof(sen_store_set, ids)),
  static_cast<uint32_t>(offsetof(sen_store_set, commit_times)),
  static_cast<uint32_t>(offsetof(sen_store_set, indices)),
  static_cast<uint32_t>(offsetof(sen_store_set, positions)),
  static_cast<uint32_t>(offsetof(sen_store_set, generations)),
  static_cast<uint32_t>(offsetof(sen_store_set, area)),
  static_cast<uint32_t>(offsetof(sen_store_set, area_bytes)),
};

constexpr uint32_t storeColumnLayout[] = {
  static_cast<uint32_t>(sizeof(sen_store_column)),
  static_cast<uint32_t>(offsetof(sen_store_column, size)),
  static_cast<uint32_t>(offsetof(sen_store_column, property_id)),
  static_cast<uint32_t>(offsetof(sen_store_column, layout)),
  static_cast<uint32_t>(offsetof(sen_store_column, stride)),
  static_cast<uint32_t>(offsetof(sen_store_column, cells)),
};

constexpr uint32_t storeSlotLayout[] = {
  static_cast<uint32_t>(sizeof(sen_store_slot)),
  static_cast<uint32_t>(offsetof(sen_store_slot, size)),
  static_cast<uint32_t>(offsetof(sen_store_slot, set)),
  static_cast<uint32_t>(offsetof(sen_store_slot, index)),
  static_cast<uint32_t>(offsetof(sen_store_slot, generation)),
  static_cast<uint32_t>(offsetof(sen_store_slot, id)),
  static_cast<uint32_t>(offsetof(sen_store_slot, reserved0)),
};

constexpr uint32_t deadlineLayout[] = {
  static_cast<uint32_t>(sizeof(sen_deadline)),
  static_cast<uint32_t>(offsetof(sen_deadline, size)),
  static_cast<uint32_t>(offsetof(sen_deadline, reserved0)),
  static_cast<uint32_t>(offsetof(sen_deadline, timeout_ns)),
};

constexpr uint32_t countsLayout[] = {
  static_cast<uint32_t>(sizeof(sen_counts)),
  static_cast<uint32_t>(offsetof(sen_counts, size)),
  static_cast<uint32_t>(offsetof(sen_counts, reserved0)),
  static_cast<uint32_t>(offsetof(sen_counts, held_users)),
  static_cast<uint32_t>(offsetof(sen_counts, owned_objects)),
  static_cast<uint32_t>(offsetof(sen_counts, subscriptions)),
  static_cast<uint32_t>(offsetof(sen_counts, registrations)),
  static_cast<uint32_t>(offsetof(sen_counts, pending_calls)),
  static_cast<uint32_t>(offsetof(sen_counts, mapped_bytes)),
  static_cast<uint32_t>(offsetof(sen_counts, detached_handles)),
  static_cast<uint32_t>(offsetof(sen_counts, held_answers)),
  static_cast<uint32_t>(offsetof(sen_counts, by_name_uses)),
};

constexpr uint32_t drThresholdLayout[] = {
  static_cast<uint32_t>(sizeof(sen_dr_threshold)),
  static_cast<uint32_t>(offsetof(sen_dr_threshold, size)),
  static_cast<uint32_t>(offsetof(sen_dr_threshold, reserved0)),
  static_cast<uint32_t>(offsetof(sen_dr_threshold, distance_m)),
  static_cast<uint32_t>(offsetof(sen_dr_threshold, orientation_rad)),
  static_cast<uint32_t>(offsetof(sen_dr_threshold, reference_system)),
};

constexpr uint32_t drConfigLayout[] = {
  static_cast<uint32_t>(sizeof(sen_dr_config)),
  static_cast<uint32_t>(offsetof(sen_dr_config, size)),
  static_cast<uint32_t>(offsetof(sen_dr_config, reserved0)),
  static_cast<uint32_t>(offsetof(sen_dr_config, max_distance_m)),
  static_cast<uint32_t>(offsetof(sen_dr_config, max_delta_ns)),
  static_cast<uint32_t>(offsetof(sen_dr_config, smoothing_interval_ns)),
  static_cast<uint32_t>(offsetof(sen_dr_config, position_convergence_ns)),
  static_cast<uint32_t>(offsetof(sen_dr_config, position_damping)),
  static_cast<uint32_t>(offsetof(sen_dr_config, orientation_convergence_ns)),
  static_cast<uint32_t>(offsetof(sen_dr_config, orientation_damping)),
};

constexpr uint32_t storeChangeLayout[] = {
  static_cast<uint32_t>(sizeof(sen_store_change)),
  static_cast<uint32_t>(offsetof(sen_store_change, size)),
  static_cast<uint32_t>(offsetof(sen_store_change, set)),
  static_cast<uint32_t>(offsetof(sen_store_change, position)),
  static_cast<uint32_t>(offsetof(sen_store_change, masks_at)),
};

constexpr uint32_t implTableLayout[] = {
  static_cast<uint32_t>(sizeof(sen_impl_table)),
  static_cast<uint32_t>(offsetof(sen_impl_table, size)),
  static_cast<uint32_t>(offsetof(sen_impl_table, reserved0)),
  static_cast<uint32_t>(offsetof(sen_impl_table, user)),
  static_cast<uint32_t>(offsetof(sen_impl_table, user_free)),
  static_cast<uint32_t>(offsetof(sen_impl_table, accepts)),
  static_cast<uint32_t>(offsetof(sen_impl_table, on_publication_refused)),
  static_cast<uint32_t>(offsetof(sen_impl_table, registered)),
  static_cast<uint32_t>(offsetof(sen_impl_table, update)),
  static_cast<uint32_t>(offsetof(sen_impl_table, unregistered)),
  static_cast<uint32_t>(offsetof(sen_impl_table, pre_drain)),
  static_cast<uint32_t>(offsetof(sen_impl_table, pre_commit)),
  static_cast<uint32_t>(offsetof(sen_impl_table, methods)),
  static_cast<uint32_t>(offsetof(sen_impl_table, method_count)),
  static_cast<uint32_t>(offsetof(sen_impl_table, released)),
};

constexpr uint32_t recordingSummaryLayout[] = {
  static_cast<uint32_t>(sizeof(sen_recording_summary)),
  static_cast<uint32_t>(offsetof(sen_recording_summary, size)),
  static_cast<uint32_t>(offsetof(sen_recording_summary, reserved0)),
  static_cast<uint32_t>(offsetof(sen_recording_summary, first_time)),
  static_cast<uint32_t>(offsetof(sen_recording_summary, last_time)),
  static_cast<uint32_t>(offsetof(sen_recording_summary, keyframe_count)),
  static_cast<uint32_t>(offsetof(sen_recording_summary, object_count)),
  static_cast<uint32_t>(offsetof(sen_recording_summary, type_count)),
  static_cast<uint32_t>(offsetof(sen_recording_summary, annotation_count)),
  static_cast<uint32_t>(offsetof(sen_recording_summary, indexed_object_count)),
  static_cast<uint32_t>(offsetof(sen_recording_summary, reserved1)),
};

constexpr uint32_t recordingEntryLayout[] = {
  static_cast<uint32_t>(sizeof(sen_recording_entry)),
  static_cast<uint32_t>(offsetof(sen_recording_entry, size)),
  static_cast<uint32_t>(offsetof(sen_recording_entry, kind)),
  static_cast<uint32_t>(offsetof(sen_recording_entry, time)),
  static_cast<uint32_t>(offsetof(sen_recording_entry, object_id)),
  static_cast<uint32_t>(offsetof(sen_recording_entry, member_id)),
  static_cast<uint32_t>(offsetof(sen_recording_entry, detail_size)),
};

struct LayoutEntry
{
  sen_abi_struct kind;
  const uint32_t* values;
  size_t count;
};

constexpr LayoutEntry layouts[] = {
  {SEN_ABI_STRUCT_COMPONENT_DESC, componentDescLayout, std::size(componentDescLayout)},
  {SEN_ABI_STRUCT_COMPONENT_HOOKS, componentHooksLayout, std::size(componentHooksLayout)},
  {SEN_ABI_STRUCT_KERNEL_HOOKS, kernelHooksLayout, std::size(kernelHooksLayout)},
  {SEN_ABI_STRUCT_STORE_VIEW, storeViewLayout, std::size(storeViewLayout)},
  {SEN_ABI_STRUCT_STORE_SET, storeSetLayout, std::size(storeSetLayout)},
  {SEN_ABI_STRUCT_STORE_COLUMN, storeColumnLayout, std::size(storeColumnLayout)},
  {SEN_ABI_STRUCT_STORE_SLOT, storeSlotLayout, std::size(storeSlotLayout)},
  {SEN_ABI_STRUCT_DEADLINE, deadlineLayout, std::size(deadlineLayout)},
  {SEN_ABI_STRUCT_COUNTS, countsLayout, std::size(countsLayout)},
  {SEN_ABI_STRUCT_DR_THRESHOLD, drThresholdLayout, std::size(drThresholdLayout)},
  {SEN_ABI_STRUCT_DR_CONFIG, drConfigLayout, std::size(drConfigLayout)},
  {SEN_ABI_STRUCT_STORE_CHANGE, storeChangeLayout, std::size(storeChangeLayout)},
  {SEN_ABI_STRUCT_IMPL_TABLE, implTableLayout, std::size(implTableLayout)},
  {SEN_ABI_STRUCT_RECORDING_SUMMARY, recordingSummaryLayout, std::size(recordingSummaryLayout)},
  {SEN_ABI_STRUCT_RECORDING_ENTRY, recordingEntryLayout, std::size(recordingEntryLayout)},
};

[[nodiscard]] const LayoutEntry* findLayout(sen_abi_struct kind)
{
  for (const auto& entry: layouts)
  {
    if (entry.kind == kind)
    {
      return &entry;
    }
  }
  return nullptr;
}

}  // namespace

extern "C"
{

uint32_t sen_abi_version(void) { return SEN_ABI_VERSION; }

sen_status sen_abi_declare(uint32_t built_against)
{
  return sen::c::impl::guard(
    [&]() -> sen_status
    {
      if constexpr (!hostIsSixtyFourBit)
      {
        return sen::c::impl::fail(SEN_E_UNSUPPORTED, "this library is built for 64-bit hosts only");
      }

      if (built_against != SEN_ABI_VERSION)
      {
        return sen::c::impl::fail(SEN_E_UNSUPPORTED, "the caller was built against a different ABI version");
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_abi_layout(sen_abi_struct kind, uint32_t* out, size_t cap, size_t* needed)
{
  return sen::c::impl::guard(
    [&]() -> sen_status
    {
      if (out == nullptr || needed == nullptr)
      {
        return sen::c::impl::fail(SEN_E_INVALID_ARGUMENT, "out and needed are required");
      }

      *needed = 0U;

      const LayoutEntry* entry = findLayout(kind);
      if (entry == nullptr)
      {
        return sen::c::impl::fail(SEN_E_NOT_FOUND, "this library has no ABI struct of that kind");
      }

      *needed = entry->count;
      if (cap < entry->count)
      {
        return sen::c::impl::fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for this struct's layout");
      }

      for (size_t at = 0U; at < entry->count; ++at)
      {
        out[at] = entry->values[at];  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
