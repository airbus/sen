// === script_functions.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "script_functions.h"

// pybind11
#include <pybind11/pytypes.h>

// std
#include <memory>
#include <utility>
#include <vector>

namespace sen::components::py
{

ScriptFunctions::Handle ScriptFunctions::keep(pybind11::object function)
{
  if (hasScriptEnded_)
  {
    return {};
  }
  return *functions_.insert(std::make_shared<pybind11::object>(std::move(function))).first;
}

void ScriptFunctions::release(const Handle& handle)
{
  // held until the end of this call: the end of the function can run a part of the script that comes back here
  if (const auto function = handle.lock(); function != nullptr)
  {
    functions_.erase(function);
  }
}

void ScriptFunctions::releaseAll()
{
  hasScriptEnded_ = true;

  // out of reach before the first one ends, so that the end of one does not call another
  std::vector<pybind11::object> ending;
  ending.reserve(functions_.size());
  for (const auto& function: functions_)
  {
    ending.push_back(std::move(*function));
  }
  functions_.clear();
}

pybind11::object ScriptFunctions::get(const Handle& handle)
{
  const auto function = handle.lock();
  return function != nullptr ? *function : pybind11::object {};
}

}  // namespace sen::components::py
