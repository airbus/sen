// === script_functions.h ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_COMPONENTS_PY_SRC_SCRIPT_FUNCTIONS_H
#define SEN_COMPONENTS_PY_SRC_SCRIPT_FUNCTIONS_H

// sen
#include "sen/core/base/compiler_macros.h"

// pybind11
#include <pybind11/pytypes.h>

// std
#include <memory>
#include <unordered_set>

namespace sen::components::py
{

/// Keeps the functions that a script gives to Sen, and lets go of them when the script has ended. A function keeps the
/// variables of its script, and Python does not look in here when it searches for variables that nobody uses any more.
/// Only the thread of the component may use it.
class ScriptFunctions final
{
public:
  SEN_NOCOPY_NOMOVE(ScriptFunctions)

public:
  /// Names a function that is kept. It does not touch Python, so it may end on any thread and after the script.
  using Handle = std::weak_ptr<pybind11::object>;

public:
  ScriptFunctions() = default;
  ~ScriptFunctions() = default;

public:
  /// Keeps a function until it is released.
  [[nodiscard]] Handle keep(pybind11::object function);

  /// Lets go of a function that will not be called again.
  void release(const Handle& handle);

  /// Lets go of all the functions, and keeps none from now on.
  void releaseAll();

  /// The function, or a null object if it was released.
  [[nodiscard]] static pybind11::object get(const Handle& handle);

private:
  std::unordered_set<std::shared_ptr<pybind11::object>> functions_;
  bool hasScriptEnded_ = false;
};

}  // namespace sen::components::py

#endif  // SEN_COMPONENTS_PY_SRC_SCRIPT_FUNCTIONS_H
