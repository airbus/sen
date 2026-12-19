// === kernel.cpp ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/sen.h"

// implementation
#include "exports.h"
#include "handles.h"
#include "last_error.h"

// std
#include <cstdint>
#include <memory>

namespace
{

using sen::c::impl::ConfigRecord;
using sen::c::impl::fail;
using sen::c::impl::guard;
using sen::c::impl::KernelRecord;

}  // namespace

extern "C"
{

sen_status sen_kernel_take_new(SEN_GIVEN sen_config config, sen_kernel* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (config == nullptr || out == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "config and out are required");
      }
      *out = nullptr;

      // The configuration is gone from here on, whatever happens next, so every path below ends with it
      // released and the caller must not release it itself.
      const std::unique_ptr<ConfigRecord> taken(sen::c::impl::toConfigRecord(config));

      std::unique_ptr<KernelRecord> record;
      record = std::make_unique<KernelRecord>(*taken);

      if (!sen::c::impl::takeKernelSlot(record.get()))
      {
        // Freeing the kernel's record here hands its components back to the binding, which still holds their handles
        // and must be able to release them. They forget the kernel's record first, as at the release.
        sen::c::impl::forgetKernelRecord(*record);
        record.reset();
        return fail(SEN_E_STATE, "a kernel is already alive in this process; release it before taking another");
      }

      *out = record.release()->handle();
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_kernel_start(sen_kernel kernel)
{
  return guard(
    [&]() -> sen_status
    {
      if (kernel == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "kernel is required");
      }
      if (sen::c::impl::onARunnerThread())
      {
        return fail(SEN_E_WRONG_THREAD, "a component's runner cannot start the kernel it runs in");
      }

      const sen_status status = sen::c::impl::toRecord(kernel)->start();
      if (status == SEN_OK)
      {
        sen::c::impl::clearLastError();
      }
      return status;
    });
}

sen_status sen_kernel_request_stop(sen_kernel kernel, int32_t exit_code)
{
  return guard(
    [&]() -> sen_status
    {
      if (kernel == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "kernel is required");
      }

      auto* record = sen::c::impl::toRecord(kernel);
      if (!record->isRunning())
      {
        return fail(SEN_E_STATE, "the kernel is not running");
      }

      record->requestStop(exit_code);
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_kernel_join(sen_kernel kernel, int32_t* exit_code_out)
{
  return guard(
    [&]() -> sen_status
    {
      if (kernel == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "kernel is required");
      }
      if (sen::c::impl::onARunnerThread())
      {
        return fail(SEN_E_WRONG_THREAD, "a component's runner cannot wait for the kernel it runs in");
      }
      if (sen::c::impl::onTheKernelsOwnThread())
      {
        // The join waits for this thread to end, so from a start-up or unload hook it would wait for ever.
        return fail(SEN_E_WRONG_THREAD, "the kernel's own thread cannot wait for the kernel it runs");
      }

      const sen_status status = sen::c::impl::toRecord(kernel)->join(exit_code_out);
      if (status == SEN_OK)
      {
        sen::c::impl::clearLastError();
      }
      return status;
    });
}

sen_status sen_kernel_release(sen_kernel kernel)
{
  return guard(
    [&]() -> sen_status
    {
      if (kernel == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "kernel is required");
      }
      if (sen::c::impl::onARunnerThread())
      {
        return fail(SEN_E_WRONG_THREAD, "a component's runner cannot release the kernel it runs in");
      }
      // Checked before the state, so a hook on the kernel's own thread is told the reason: it can never have joined the
      // kernel.
      if (sen::c::impl::onTheKernelsOwnThread())
      {
        return fail(SEN_E_WRONG_THREAD, "the kernel's own thread cannot release the kernel it runs");
      }

      auto* record = sen::c::impl::toRecord(kernel);
      if (const char* refusal = record->releaseRefusal(); refusal != nullptr)
      {
        return fail(SEN_E_STATE, refusal);
      }

      // The slot goes on every path out of here, a failed start included, so the next kernel in this
      // process can be taken. Each component handle stays the binding's until it releases it.
      sen::c::impl::clearKernelSlot(record);
      sen::c::impl::forgetKernelRecord(*record);
      const std::unique_ptr<KernelRecord> taken(record);
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
