// === call_errors.h ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_CORE_TEST_SUPPORT_CALL_ERRORS_H
#define SEN_LIBS_CORE_TEST_SUPPORT_CALL_ERRORS_H

// sen
#include "sen/core/obj/callback.h"

// std
#include <exception>
#include <optional>

namespace sen::test
{

/// The typed reason a failed call carries, or nothing for any other exception.
[[nodiscard]] inline std::optional<MethodCallErrorReason> reasonOf(const std::exception_ptr& error)
{
  try
  {
    std::rethrow_exception(error);
  }
  catch (const MethodCallError& err)
  {
    return err.getReason();
  }
  catch (...)
  {
    return std::nullopt;
  }
}

}  // namespace sen::test

#endif  // SEN_LIBS_CORE_TEST_SUPPORT_CALL_ERRORS_H
