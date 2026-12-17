// === last_error.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "last_error.h"

#include "sen/c/sen.h"

// std
#include <exception>
#include <string>
#include <string_view>

namespace
{

// Per thread, because two threads calling this library must not overwrite each other's message. Function-local
// so that a thread which never fails never allocates one.
std::string& message()
{
  static thread_local std::string value;
  return value;
}

}  // namespace

namespace sen::c::impl
{

void setLastError(std::string_view text) { message().assign(text); }

void clearLastError() { message().clear(); }

}  // namespace sen::c::impl

extern "C"
{

const char* sen_last_error(void)
{
  try
  {
    return message().c_str();
  }
  catch (const std::exception&)
  {
    return "";
  }
  catch (...)
  {
    return "";
  }
}

void sen_set_last_error(const char* text)
{
  try
  {
    message().assign(text == nullptr ? "" : text);
  }
  catch (const std::exception&)
  {
    // the message stays what it was: a failure to store a failure has nowhere to go
  }
  catch (...)
  {
    // as above
  }
}

}  // extern "C"
