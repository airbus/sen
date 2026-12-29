// === object_list_wrapper.h ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_COMPONENTS_PY_SRC_OBJECT_LIST_WRAPPER_H
#define SEN_COMPONENTS_PY_SRC_OBJECT_LIST_WRAPPER_H

// component
#include "object_wrapper.h"
#include "script_functions.h"

// pybind
#include <pybind11/pytypes.h>

// sen
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_list.h"
#include "sen/core/obj/object_source.h"

// std
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

namespace sen::components::py
{

class RunApi;

/// Wraps an object list to offer it to the Python world
class ObjectListWrapper
{
  SEN_NOCOPY_NOMOVE(ObjectListWrapper)

public:
  ObjectListWrapper(std::shared_ptr<ObjectSource> source,
                    std::shared_ptr<ObjectProvider> provider,
                    std::string providerName,
                    RunApi* api);
  ~ObjectListWrapper();

public:
  static void definePythonApi(pybind11::module_& self);
  bool waitUntilEmpty(std::chrono::nanoseconds timeout);
  bool waitUntilNotEmpty(std::chrono::nanoseconds timeout);
  bool waitUntilSizeIs(uint32_t count, std::chrono::nanoseconds timeout);

private:
  using WrapperList = std::vector<std::shared_ptr<ObjectWrapper>>;  // a script may keep an entry

  /// What the script sees of the query. A notice keeps it until its end, because the script may let go of the query
  /// inside the function that the notice calls.
  struct Contents
  {
    WrapperList wrappers;
    std::deque<std::shared_ptr<Object>> coming;   // added, and the script has not been told yet
    std::deque<std::shared_ptr<Object>> leaving;  // removed, and the script has not been told yet
    ScriptFunctions::Handle onAddedCallback;
    ScriptFunctions::Handle onRemovedCallback;
  };

private:
  void replaceCallback(ScriptFunctions::Handle& callback, const pybind11::object& replacement);
  static void tellLeaving(Contents& contents);
  static void callBack(const std::shared_ptr<ObjectWrapper>& wrapper, pybind11::object func);

private:
  ObjectList<Object> list_;
  std::shared_ptr<ObjectSource> source_;
  std::shared_ptr<ObjectProvider> provider_;
  std::string providerName_;
  RunApi* api_;
  std::shared_ptr<ScriptFunctions> functions_;
  std::shared_ptr<Contents> contents_ = std::make_shared<Contents>();
};

}  // namespace sen::components::py

#endif  // SEN_COMPONENTS_PY_SRC_OBJECT_LIST_WRAPPER_H
