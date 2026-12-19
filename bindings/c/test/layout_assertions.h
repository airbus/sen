// === layout_assertions.h =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_TEST_LAYOUT_ASSERTIONS_H
#define SEN_C_TEST_LAYOUT_ASSERTIONS_H

// Every ABI struct's size and offsets, in one list asserted at compile time by each compiler that builds the suite, in
// C and in C++, and compared at run time with what sen_abi_layout answers.

#include "sen/c/sen.h"

#include <stddef.h>

// A macro, not a template: the header compiles as C too.
// NOLINTBEGIN(cppcoreguidelines-macro-usage)
#if defined(__cplusplus)
#  define SEN_C_LAYOUT_ASSERT(cond, msg) static_assert(cond, msg)
#else
#  define SEN_C_LAYOUT_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif
// NOLINTEND(cppcoreguidelines-macro-usage)

// The word size the whole surface is laid out and asserted for. sen_abi_declare refuses a 32-bit host; this
// assertion is the compile-time half of that refusal.
SEN_C_LAYOUT_ASSERT(sizeof(void*) == 8, "the C surface is laid out for 64-bit hosts only");

// Status and the surface enums are four bytes, so a binding declares them as a 32-bit integer whatever size this
// compiler would give an enum.
SEN_C_LAYOUT_ASSERT(sizeof(sen_status) == 4, "sen_status must be four bytes");
SEN_C_LAYOUT_ASSERT(sizeof(sen_abi_struct) == 4, "sen_abi_struct must be four bytes");
SEN_C_LAYOUT_ASSERT(sizeof(sen_bool) == 1, "sen_bool must be one byte");

// Every ABI struct in the order of its sen_abi_struct kind: its size, then every field's offset in declaration
// order, as sen.h fixes them and sen_abi_layout reports them. One list read twice: the assertions below, by each
// compiler that builds the suite, in C and in C++; and abi_test.cpp, which asks sen_abi_layout for every kind.
// NOLINTBEGIN(cppcoreguidelines-macro-usage)
#define SEN_C_ABI_LAYOUTS(STRUCT, FIELD)                                                                               \
  STRUCT(SEN_ABI_STRUCT_COMPONENT_DESC, sen_component_desc, 40)                                                        \
  FIELD(sen_component_desc, size, 0)                                                                                   \
  FIELD(sen_component_desc, group, 4)                                                                                  \
  FIELD(sen_component_desc, name, 8)                                                                                   \
  FIELD(sen_component_desc, params_yaml, 16)                                                                           \
  FIELD(sen_component_desc, cycle_ns, 24)                                                                              \
  FIELD(sen_component_desc, real_time_only, 32)                                                                        \
  FIELD(sen_component_desc, reserved, 33)                                                                              \
  FIELD(sen_component_desc, reserved1, 36)                                                                             \
  STRUCT(SEN_ABI_STRUCT_COMPONENT_HOOKS, sen_component_hooks, 88)                                                      \
  FIELD(sen_component_hooks, size, 0)                                                                                  \
  FIELD(sen_component_hooks, reserved0, 4)                                                                             \
  FIELD(sen_component_hooks, user, 8)                                                                                  \
  FIELD(sen_component_hooks, user_free, 16)                                                                            \
  FIELD(sen_component_hooks, preload, 24)                                                                              \
  FIELD(sen_component_hooks, load, 32)                                                                                 \
  FIELD(sen_component_hooks, init, 40)                                                                                 \
  FIELD(sen_component_hooks, run_starting, 48)                                                                         \
  FIELD(sen_component_hooks, cycle, 56)                                                                                \
  FIELD(sen_component_hooks, run_ended, 64)                                                                            \
  FIELD(sen_component_hooks, unload, 72)                                                                               \
  FIELD(sen_component_hooks, post_unload_cleanup, 80)                                                                  \
  STRUCT(SEN_ABI_STRUCT_KERNEL_HOOKS, sen_kernel_hooks, 40)                                                            \
  FIELD(sen_kernel_hooks, size, 0)                                                                                     \
  FIELD(sen_kernel_hooks, reserved0, 4)                                                                                \
  FIELD(sen_kernel_hooks, user, 8)                                                                                     \
  FIELD(sen_kernel_hooks, user_free, 16)                                                                               \
  FIELD(sen_kernel_hooks, thread_starting, 24)                                                                         \
  FIELD(sen_kernel_hooks, thread_ending, 32)                                                                           \
  STRUCT(SEN_ABI_STRUCT_STORE_VIEW, sen_store_view, 104)                                                               \
  FIELD(sen_store_view, size, 0)                                                                                       \
  FIELD(sen_store_view, reserved0, 4)                                                                                  \
  FIELD(sen_store_view, generation, 8)                                                                                 \
  FIELD(sen_store_view, cycle, 16)                                                                                     \
  FIELD(sen_store_view, set_count, 24)                                                                                 \
  FIELD(sen_store_view, set_size, 28)                                                                                  \
  FIELD(sen_store_view, sets, 32)                                                                                      \
  FIELD(sen_store_view, added_count, 40)                                                                               \
  FIELD(sen_store_view, removed_count, 44)                                                                             \
  FIELD(sen_store_view, slot_size, 48)                                                                                 \
  FIELD(sen_store_view, reserved1, 52)                                                                                 \
  FIELD(sen_store_view, added, 56)                                                                                     \
  FIELD(sen_store_view, removed, 64)                                                                                   \
  FIELD(sen_store_view, mapped_bytes, 72)                                                                              \
  FIELD(sen_store_view, changed_count, 80)                                                                             \
  FIELD(sen_store_view, change_size, 84)                                                                               \
  FIELD(sen_store_view, changed, 88)                                                                                   \
  FIELD(sen_store_view, masks, 96)                                                                                     \
  STRUCT(SEN_ABI_STRUCT_STORE_SET, sen_store_set, 88)                                                                  \
  FIELD(sen_store_set, size, 0)                                                                                        \
  FIELD(sen_store_set, class_id, 4)                                                                                    \
  FIELD(sen_store_set, column_count, 8)                                                                                \
  FIELD(sen_store_set, column_size, 12)                                                                                \
  FIELD(sen_store_set, columns, 16)                                                                                    \
  FIELD(sen_store_set, count, 24)                                                                                      \
  FIELD(sen_store_set, capacity, 28)                                                                                   \
  FIELD(sen_store_set, ids, 32)                                                                                        \
  FIELD(sen_store_set, commit_times, 40)                                                                               \
  FIELD(sen_store_set, indices, 48)                                                                                    \
  FIELD(sen_store_set, positions, 56)                                                                                  \
  FIELD(sen_store_set, generations, 64)                                                                                \
  FIELD(sen_store_set, area, 72)                                                                                       \
  FIELD(sen_store_set, area_bytes, 80)                                                                                 \
  STRUCT(SEN_ABI_STRUCT_STORE_COLUMN, sen_store_column, 24)                                                            \
  FIELD(sen_store_column, size, 0)                                                                                     \
  FIELD(sen_store_column, property_id, 4)                                                                              \
  FIELD(sen_store_column, layout, 8)                                                                                   \
  FIELD(sen_store_column, stride, 12)                                                                                  \
  FIELD(sen_store_column, cells, 16)                                                                                   \
  STRUCT(SEN_ABI_STRUCT_STORE_SLOT, sen_store_slot, 24)                                                                \
  FIELD(sen_store_slot, size, 0)                                                                                       \
  FIELD(sen_store_slot, set, 4)                                                                                        \
  FIELD(sen_store_slot, index, 8)                                                                                      \
  FIELD(sen_store_slot, generation, 12)                                                                                \
  FIELD(sen_store_slot, id, 16)                                                                                        \
  FIELD(sen_store_slot, reserved0, 20)                                                                                 \
  STRUCT(SEN_ABI_STRUCT_DEADLINE, sen_deadline, 16)                                                                    \
  FIELD(sen_deadline, size, 0)                                                                                         \
  FIELD(sen_deadline, reserved0, 4)                                                                                    \
  FIELD(sen_deadline, timeout_ns, 8)                                                                                   \
  STRUCT(SEN_ABI_STRUCT_COUNTS, sen_counts, 80)                                                                        \
  FIELD(sen_counts, size, 0)                                                                                           \
  FIELD(sen_counts, reserved0, 4)                                                                                      \
  FIELD(sen_counts, held_users, 8)                                                                                     \
  FIELD(sen_counts, owned_objects, 16)                                                                                 \
  FIELD(sen_counts, subscriptions, 24)                                                                                 \
  FIELD(sen_counts, registrations, 32)                                                                                 \
  FIELD(sen_counts, pending_calls, 40)                                                                                 \
  FIELD(sen_counts, mapped_bytes, 48)                                                                                  \
  FIELD(sen_counts, detached_handles, 56)                                                                              \
  FIELD(sen_counts, held_answers, 64)                                                                                  \
  FIELD(sen_counts, by_name_uses, 72)                                                                                  \
  STRUCT(SEN_ABI_STRUCT_DR_THRESHOLD, sen_dr_threshold, 24)                                                            \
  FIELD(sen_dr_threshold, size, 0)                                                                                     \
  FIELD(sen_dr_threshold, reserved0, 4)                                                                                \
  FIELD(sen_dr_threshold, distance_m, 8)                                                                               \
  FIELD(sen_dr_threshold, orientation_rad, 16)                                                                         \
  FIELD(sen_dr_threshold, reference_system, 20)                                                                        \
  STRUCT(SEN_ABI_STRUCT_DR_CONFIG, sen_dr_config, 64)                                                                  \
  FIELD(sen_dr_config, size, 0)                                                                                        \
  FIELD(sen_dr_config, reserved0, 4)                                                                                   \
  FIELD(sen_dr_config, max_distance_m, 8)                                                                              \
  FIELD(sen_dr_config, max_delta_ns, 16)                                                                               \
  FIELD(sen_dr_config, smoothing_interval_ns, 24)                                                                      \
  FIELD(sen_dr_config, position_convergence_ns, 32)                                                                    \
  FIELD(sen_dr_config, position_damping, 40)                                                                           \
  FIELD(sen_dr_config, orientation_convergence_ns, 48)                                                                 \
  FIELD(sen_dr_config, orientation_damping, 56)                                                                        \
  STRUCT(SEN_ABI_STRUCT_STORE_CHANGE, sen_store_change, 16)                                                            \
  FIELD(sen_store_change, size, 0)                                                                                     \
  FIELD(sen_store_change, set, 4)                                                                                      \
  FIELD(sen_store_change, position, 8)                                                                                 \
  FIELD(sen_store_change, masks_at, 12)                                                                                \
  STRUCT(SEN_ABI_STRUCT_IMPL_TABLE, sen_impl_table, 104)                                                               \
  FIELD(sen_impl_table, size, 0)                                                                                       \
  FIELD(sen_impl_table, reserved0, 4)                                                                                  \
  FIELD(sen_impl_table, user, 8)                                                                                       \
  FIELD(sen_impl_table, user_free, 16)                                                                                 \
  FIELD(sen_impl_table, accepts, 24)                                                                                   \
  FIELD(sen_impl_table, on_publication_refused, 32)                                                                    \
  FIELD(sen_impl_table, registered, 40)                                                                                \
  FIELD(sen_impl_table, update, 48)                                                                                    \
  FIELD(sen_impl_table, unregistered, 56)                                                                              \
  FIELD(sen_impl_table, pre_drain, 64)                                                                                 \
  FIELD(sen_impl_table, pre_commit, 72)                                                                                \
  FIELD(sen_impl_table, methods, 80)                                                                                   \
  FIELD(sen_impl_table, method_count, 88)                                                                              \
  FIELD(sen_impl_table, released, 96)                                                                                  \
  STRUCT(SEN_ABI_STRUCT_RECORDING_SUMMARY, sen_recording_summary, 48)                                                  \
  FIELD(sen_recording_summary, size, 0)                                                                                \
  FIELD(sen_recording_summary, reserved0, 4)                                                                           \
  FIELD(sen_recording_summary, first_time, 8)                                                                          \
  FIELD(sen_recording_summary, last_time, 16)                                                                          \
  FIELD(sen_recording_summary, keyframe_count, 24)                                                                     \
  FIELD(sen_recording_summary, object_count, 28)                                                                       \
  FIELD(sen_recording_summary, type_count, 32)                                                                         \
  FIELD(sen_recording_summary, annotation_count, 36)                                                                   \
  FIELD(sen_recording_summary, indexed_object_count, 40)                                                               \
  FIELD(sen_recording_summary, reserved1, 44)                                                                          \
  STRUCT(SEN_ABI_STRUCT_RECORDING_ENTRY, sen_recording_entry, 32)                                                      \
  FIELD(sen_recording_entry, size, 0)                                                                                  \
  FIELD(sen_recording_entry, kind, 4)                                                                                  \
  FIELD(sen_recording_entry, time, 8)                                                                                  \
  FIELD(sen_recording_entry, object_id, 16)                                                                            \
  FIELD(sen_recording_entry, member_id, 20)                                                                            \
  FIELD(sen_recording_entry, detail_size, 24)

#define SEN_C_ASSERT_SIZE(kind, type, bytes)                                                                           \
  SEN_C_LAYOUT_ASSERT(sizeof(type) == (bytes), #type " must be " #bytes " bytes");
#define SEN_C_ASSERT_OFFSET(type, field, at)                                                                           \
  SEN_C_LAYOUT_ASSERT(offsetof(type, field) == (at), #type "." #field " must be at " #at);
SEN_C_ABI_LAYOUTS(SEN_C_ASSERT_SIZE, SEN_C_ASSERT_OFFSET)
#undef SEN_C_ASSERT_SIZE
#undef SEN_C_ASSERT_OFFSET
// NOLINTEND(cppcoreguidelines-macro-usage)

// The surface enums a caller declares as a 32-bit integer.
SEN_C_LAYOUT_ASSERT(sizeof(sen_pass) == 4, "sen_pass must be four bytes");
SEN_C_LAYOUT_ASSERT(sizeof(sen_member_kind) == 4, "sen_member_kind must be four bytes");
SEN_C_LAYOUT_ASSERT(sizeof(sen_cell_layout) == 4, "sen_cell_layout must be four bytes");
SEN_C_LAYOUT_ASSERT(sizeof(sen_call_outcome) == 4, "sen_call_outcome must be four bytes");
SEN_C_LAYOUT_ASSERT(sizeof(sen_dr_algorithm) == 4, "sen_dr_algorithm must be four bytes");
SEN_C_LAYOUT_ASSERT(sizeof(sen_dr_reference_system) == 4, "sen_dr_reference_system must be four bytes");
SEN_C_LAYOUT_ASSERT(sizeof(sen_refusal_reason) == 4, "sen_refusal_reason must be four bytes");
SEN_C_LAYOUT_ASSERT(sizeof(sen_value_kind) == 4, "sen_value_kind must be four bytes");
SEN_C_LAYOUT_ASSERT(sizeof(sen_recording_entry_kind) == 4, "sen_recording_entry_kind must be four bytes");

#endif  // SEN_C_TEST_LAYOUT_ASSERTIONS_H
