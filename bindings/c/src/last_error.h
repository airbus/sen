// === last_error.h ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_LAST_ERROR_H
#define SEN_C_LAST_ERROR_H

#include "sen/c/sen.h"

// std
#include <exception>
#include <string_view>
#include <utility>

namespace sen::c::impl
{

/// Stores the message on this thread.
void setLastError(std::string_view text);

/// Stores the message on this thread and returns the status, so a failing entry is one statement.
inline sen_status fail(sen_status status, std::string_view text)
{
  setLastError(text);
  return status;
}

/// Clears this thread's message, which every successful entry does so a stale message cannot be read
/// as belonging to the call that just succeeded.
void clearLastError();

/// Runs an entry's body and returns its status. An exception the body lets out returns SEN_E_INTERNAL with its text,
/// or a fixed text for one that is not a std::exception: every entry goes through here, so none lets one out (sen.h).
template <typename Body>
[[nodiscard]] sen_status guard(Body&& body)
{
  try
  {
    return std::forward<Body>(body)();
  }
  catch (const std::exception& err)
  {
    return fail(SEN_E_INTERNAL, err.what());
  }
  catch (...)
  {
    return fail(SEN_E_INTERNAL, "an exception of an unknown type");
  }
}

}  // namespace sen::c::impl

#endif  // SEN_C_LAST_ERROR_H
