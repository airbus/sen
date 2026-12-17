// === posix_api.cpp ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "./posix_api.h"

// system
#if defined(__APPLE__)
#  include "mach/mach.h"
#  include "mach/thread_act.h"
#  include "mach/thread_policy.h"

#  include <sys/resource.h>
#endif

// posix
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>

// std
#include <cstddef>

namespace sen::kernel
{
// The following class contains one-liners (single statements) that just wrap calls
// to the OS, with no other logic. As such, they do not require coverage: we are
// not testing the operating system.

// LCOV_EXCL_START

void* NativePosixAPI::dlopen(const char* file, int mode) noexcept { return ::dlopen(file, mode); }

int NativePosixAPI::dlclose(void* handle) noexcept { return ::dlclose(handle); }

void* NativePosixAPI::dlsym(void* handle, const char* name) noexcept { return ::dlsym(handle, name); }

// NOLINTNEXTLINE(misc-include-cleaner): pthread.h is included; the check cannot map the type
int NativePosixAPI::pthread_attr_destroy(pthread_attr_t* attr) noexcept { return ::pthread_attr_destroy(attr); }

int NativePosixAPI::pthread_attr_init(pthread_attr_t* attr) noexcept { return ::pthread_attr_init(attr); }

// NOLINTNEXTLINE(misc-include-cleaner): pthread.h is included; the check cannot map the type
int NativePosixAPI::pthread_create(pthread_t* pthread,
                                   const pthread_attr_t* attr,
                                   void* (*startRoutine)(void*),  // NOSONAR
                                   void* arg) noexcept
{
  return ::pthread_create(pthread, attr, startRoutine, arg);
}

int NativePosixAPI::pthread_attr_getschedpolicy(const pthread_attr_t* attr, int* policy) noexcept
{
  return ::pthread_attr_getschedpolicy(attr, policy);
}

int NativePosixAPI::sched_get_priority_max(int algorithm) noexcept { return ::sched_get_priority_max(algorithm); }

int NativePosixAPI::sched_get_priority_min(int algorithm) noexcept { return ::sched_get_priority_min(algorithm); }

int NativePosixAPI::pthread_attr_setstacksize(pthread_attr_t* attr, std::size_t stackSize) noexcept
{
  return ::pthread_attr_setstacksize(attr, stackSize);
}

// NOLINTNEXTLINE(misc-include-cleaner): pthread.h and sched.h are included; the check cannot map the type
int NativePosixAPI::pthread_attr_setschedparam(pthread_attr_t* attr, const sched_param* param) noexcept
{
  return ::pthread_attr_setschedparam(attr, param);
}

int NativePosixAPI::pthread_attr_setinheritsched(pthread_attr_t* attr, int inherit) noexcept
{
  return ::pthread_attr_setinheritsched(attr, inherit);
}

int NativePosixAPI::pthread_attr_setschedpolicy(pthread_attr_t* attr, int policy) noexcept
{
  return ::pthread_attr_setschedpolicy(attr, policy);
}

int NativePosixAPI::pthread_join(pthread_t thread, void** returnVal) noexcept
{
  return ::pthread_join(thread, returnVal);
}

pthread_t NativePosixAPI::pthread_self() noexcept { return ::pthread_self(); }

int NativePosixAPI::pthread_cancel(pthread_t thread) noexcept { return ::pthread_cancel(thread); }

int NativePosixAPI::pthread_setcanceltype(int type, int* old_type) noexcept  // NOLINT
{
  return ::pthread_setcanceltype(type, old_type);
}

int NativePosixAPI::pthread_setaffinity_np(pthread_t thread, std::size_t cpuSetSize, const cpu_set_t* cpuSet) noexcept
{
#ifdef __APPLE__
  unsigned int core = 0;
  for (core = 0; core < 8 * cpuSetSize; core++)
  {
    if (CPU_ISSET(core, cpuSet) != 0)
    {
      break;
    }
  }

  thread_affinity_policy_data_t policy = {static_cast<int>(core)};
  auto machThread = pthread_mach_thread_np(thread);

  // The result, not zero: Apple silicon does not implement affinity, and discarding this reported
  // every pinning on it as applied.
  return thread_policy_set(machThread, THREAD_AFFINITY_POLICY, (thread_policy_t)&policy, 1);
#else
  return ::pthread_setaffinity_np(thread, cpuSetSize, cpuSet);
#endif
}

int NativePosixAPI::pthread_setname_np(pthread_t thread, const char* name) noexcept
{
#ifdef __APPLE__
  std::ignore = thread;
  return ::pthread_setname_np(name);
#else
  return ::pthread_setname_np(thread, name);
#endif
}

int NativePosixAPI::pthread_detach(pthread_t thread) noexcept { return ::pthread_detach(thread); }

// LCOV_EXCL_STOP
}  // namespace sen::kernel
